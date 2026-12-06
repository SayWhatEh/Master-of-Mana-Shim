// See ShimXlate.h.
//   Proxied families (3b.3b; Plot, Unit): stand-in <-> core object, O(1) both ways (ShimCoreAbi.h).
//   Other families (3b.3a): identity mapping + provenance check.
//
// Anything unexpected is logged to <Assets>\shim_audit.log (at most 5 lines per site), counted, and
// passed through unchanged:
//   UNKNOWN    identity family: a pointer coming back from the exe that was never handed to it
//   NOPROXY    proxied family: a core object without a stand-in (created before attach, or a copy)
//   CORE       proxied family: the exe passed a genuine core object (its stand-in links back to it).
//              Expected through one route the shim can't see: the vanilla inline CyPlot::getPlot() reads
//              the wrapper's core pointer. Accepted (the core keeps the vtable and X/Y where the exe
//              reads them), counted, and logged once per site as information.
//   NOTPROXY   proxied family: the exe passed something that is neither a stand-in nor a core object
//   STALE      proxied family: a stand-in whose core object no longer points back at it
//   DEAD       proxied family: the stand-in of a destroyed object came back from the exe (passed on as
//              NULL), or the exe called its vtable. Stand-ins are never freed (32 bytes each), so a
//              late use by the exe reaches this code instead of freed memory.
//   VCALL      the exe called an unexpected virtual function on a stand-in (destructor)
//   ENTITY     a unit's stand-in and core object disagreed on the entity pointer when the stand-in came
//              back from the exe; the stand-in's copy (written by the exe) was copied to the core
// Passing through keeps the game running where it can: in this build (core still VC7.1, same layout)
// a core CvPlot pointer is still readable by the exe. Once the core's layout diverges it won't be.
#include <windows.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <set>
#include <vector>
#include "ShimXlate.h"

// Site names, generated alongside the code that uses them.
extern "C" const char* const g_xlateSitesFwd[];
extern "C" const int g_xlateSitesFwdCount;
extern "C" const char* const g_xlateSitesIface[];
extern "C" const int g_xlateSitesIfaceCount;

static const char* const s_famNames[SHIMFAM_COUNT] = {
	"Area", "City", "Deal", "Game", "Globals", "Group", "Map", "Player", "Plot", "PlotGroup", "Team", "Unit"
};

static std::set<void*>* s_known[SHIMFAM_COUNT];   // identity families: pointers handed to the exe
static int s_proxyOff[SHIMFAM_COUNT];             // proxied families: offset of the stand-in pointer; else -1
static char s_szLog[MAX_PATH * 2] = { 0 };
static unsigned long s_toExe[SHIMFAM_COUNT];
static unsigned long s_toCore[SHIMFAM_COUNT];
static unsigned long s_unknown[SHIMFAM_COUNT];
static unsigned long s_proxyMade[SHIMFAM_COUNT];
static unsigned long s_proxyFreed[SHIMFAM_COUNT];
static unsigned long s_vcalls = 0;
static int s_entOff[SHIMFAM_COUNT];               // offset of m_pEntity in the core object; else -1
static int s_entBase[SHIMFAM_COUNT];              // offset of the CvDLLEntity base in the core object
static void (__cdecl* s_pfnEntitySetup)(int, void*) = NULL;
static unsigned long s_entityHeals[SHIMFAM_COUNT];
static unsigned long s_coreBack[SHIMFAM_COUNT];   // genuine core objects coming back (CORE)
static unsigned char* s_coreSeen[2] = { 0, 0 };     // per-site: CORE already logged
static unsigned short* s_unknownPerSite[2] = { 0, 0 };   // per-site counters, to cap the log

static const char* siteName(int site)
{
	int t = site >> 16, i = site & 0xffff;
	if (t == 0 && i < g_xlateSitesFwdCount) return g_xlateSitesFwd[i];
	if (t == 1 && i < g_xlateSitesIfaceCount) return g_xlateSitesIface[i];
	return "?";
}

static void logLine(const char* szLine)
{
	if (s_szLog[0] == 0) return;
	FILE* f = fopen(s_szLog, "a");
	if (f != NULL)
	{
		fprintf(f, "%s\n", szLine);
		fclose(f);
	}
}

static void report(const char* szKind, int family, void* p, int site)
{
	++s_unknown[family];
	int t = site >> 16, i = site & 0xffff;
	unsigned short* pc = (t == 0 || t == 1) ? &s_unknownPerSite[t][i] : NULL;
	if (pc == NULL || *pc < 5)
	{
		char sz[512];
		_snprintf(sz, sizeof(sz), "%s %s %p at %s", szKind, s_famNames[family], p, siteName(site));
		sz[sizeof(sz) - 1] = 0;
		logLine(sz);
	}
	if (pc != NULL && *pc < 0xffff) ++*pc;
}

// ---- stand-ins ----

// Unexpected virtual call on a stand-in: vtable slot 0, the destructor. The core owns these objects; the
// exe should never destroy one. Log and do nothing. __thiscall(unsigned flags): ecx = this, one stack
// argument popped by the callee; __fastcall with an unused edx has the same shape.
static void* __fastcall proxySlot0(void* self, int /*edx*/, unsigned /*flags*/)
{
	if (s_vcalls++ < 20)
	{
		char sz[128];
		_snprintf(sz, sizeof(sz), "VCALL %p slot 0 (destructor) ignored", self);
		sz[sizeof(sz) - 1] = 0;
		logLine(sz);
	}
	return self;
}

static void healEntity(int family, void* pProxy, void* pCore, int site);

// Unit slot 1: CvDLLEntity::setup(), __thiscall with no arguments. Forward to the core object.
static void __fastcall unitSlot1(void* self, int /*edx*/)
{
	ShimUnitProxy* px = (ShimUnitProxy*)self;
	if (px->pCore == NULL)
	{
		if (s_vcalls++ < 20)
		{
			char sz[128];
			_snprintf(sz, sizeof(sz), "DEAD Unit %p: exe called setup() (vtable slot 1) after the unit was destroyed; ignored", self);
			sz[sizeof(sz) - 1] = 0;
			logLine(sz);
		}
		return;
	}
	if (s_pfnEntitySetup != NULL)
	{
		healEntity(SHIMFAM_Unit, px, px->pCore, -1);
		s_pfnEntitySetup(SHIMFAM_Unit, px->pCore);
	}
}

static const void* const s_plotVtbl[1] = { (const void*)&proxySlot0 };
static const void* const s_unitVtbl[2] = { (const void*)&proxySlot0, (const void*)&unitSlot1 };

// Per-family stand-in shape.
struct ProxyKind
{
	const void* const* pVtbl;   // NULL: family not proxied by the shim
	int iSize;
	int iCoreOff;               // offset of pCore in the stand-in
	int iEntOff;                // offset of pEntity in the stand-in; -1: none
};
static ProxyKind s_kind[SHIMFAM_COUNT];

static void initKinds()
{
	memset(s_kind, 0, sizeof(s_kind));
	ProxyKind plot = { s_plotVtbl, sizeof(ShimPlotProxy), offsetof(ShimPlotProxy, pCore), -1 };
	ProxyKind unit = { s_unitVtbl, sizeof(ShimUnitProxy), offsetof(ShimUnitProxy, pCore), offsetof(ShimUnitProxy, pEntity) };
	s_kind[SHIMFAM_Plot] = plot;
	s_kind[SHIMFAM_Unit] = unit;
}

static inline void* proxyCore(int family, void* px)
{
	return *(void**)((char*)px + s_kind[family].iCoreOff);
}

static void healEntity(int family, void* pProxy, void* pCore, int site)
{
	int iEnt = s_kind[family].iEntOff, iCoreEnt = s_entOff[family];
	if (iEnt < 0 || iCoreEnt < 0)
	{
		return;
	}
	void* pEntExe = *(void**)((char*)pProxy + iEnt);
	void** ppEntCore = (void**)((char*)pCore + iCoreEnt);
	if (*ppEntCore != pEntExe)
	{
		if (s_entityHeals[family]++ < 20)
		{
			char sz[512];
			_snprintf(sz, sizeof(sz), "ENTITY %s %p: core had %p, stand-in %p (taken) at %s",
				s_famNames[family], pProxy, *ppEntCore, pEntExe, site >= 0 ? siteName(site) : "vtable slot 1");
			sz[sizeof(sz) - 1] = 0;
			logLine(sz);
		}
		*ppEntCore = pEntExe;
	}
}

static void* __cdecl hookCreateProxy(int family, void* pCore)
{
	if (family >= 0 && family < SHIMFAM_COUNT && s_kind[family].pVtbl != NULL)
	{
		void* px = malloc(s_kind[family].iSize);
		if (px == NULL)
		{
			logLine("FATAL out of memory for a stand-in");
			abort();
		}
		memset(px, 0, s_kind[family].iSize);
		*(const void* const**)px = s_kind[family].pVtbl;
		*(void**)((char*)px + s_kind[family].iCoreOff) = pCore;
		++s_proxyMade[family];
		return px;
	}
	char sz[128];
	_snprintf(sz, sizeof(sz), "FATAL core asked for a stand-in of unsupported family %d", family);
	sz[sizeof(sz) - 1] = 0;
	logLine(sz);
	abort();
	return NULL;
}

static void __cdecl hookDestroyProxy(int family, void* pProxy)
{
	if (family >= 0 && family < SHIMFAM_COUNT && s_kind[family].pVtbl != NULL && pProxy != NULL)
	{
		// Kept, not freed: the exe may still hold it (see DEAD). The vtable stays; the core link goes.
		*(void**)((char*)pProxy + s_kind[family].iCoreOff) = NULL;
		++s_proxyFreed[family];
	}
}

static const ShimHooks s_hooks = { SHIM_CORE_ABI_VERSION, &hookCreateProxy, &hookDestroyProxy };

// ---- setup ----

extern "C" void shimXlateInit(const char* szDir)
{
	_snprintf(s_szLog, sizeof(s_szLog), "%sshim_audit.log", szDir);
	s_szLog[sizeof(s_szLog) - 1] = 0;
	for (int f = 0; f < SHIMFAM_COUNT; ++f)
	{
		s_known[f] = new std::set<void*>();
		s_proxyOff[f] = -1;
		s_entOff[f] = -1;
		s_entBase[f] = -1;
	}
	initKinds();
	s_unknownPerSite[0] = new unsigned short[g_xlateSitesFwdCount + 1];
	s_unknownPerSite[1] = new unsigned short[g_xlateSitesIfaceCount + 1];
	memset(s_unknownPerSite[0], 0, sizeof(unsigned short) * (g_xlateSitesFwdCount + 1));
	memset(s_unknownPerSite[1], 0, sizeof(unsigned short) * (g_xlateSitesIfaceCount + 1));
	s_coreSeen[0] = new unsigned char[g_xlateSitesFwdCount + 1];
	s_coreSeen[1] = new unsigned char[g_xlateSitesIfaceCount + 1];
	memset(s_coreSeen[0], 0, g_xlateSitesFwdCount + 1);
	memset(s_coreSeen[1], 0, g_xlateSitesIfaceCount + 1);
	logLine("# shim audit: run start (3b.3b stand-ins for proxied families, identity + provenance check for the rest)");
}

extern "C" int shimXlateAttach(void* hCore, char* szErr, int cchErr)
{
	ShimAttachFn pfn = (ShimAttachFn)GetProcAddress((HMODULE)hCore, SHIM_ATTACH_EXPORT);
	if (pfn == NULL)
	{
		_snprintf(szErr, cchErr, "Shim: MoMCore.dll has no %s; core and shim don't match", SHIM_ATTACH_EXPORT);
		szErr[cchErr - 1] = 0;
		return 0;
	}
	ShimCoreInfo info;
	memset(&info, 0, sizeof(info));
	if (!pfn(&s_hooks, &info) || info.iVersion != SHIM_CORE_ABI_VERSION)
	{
		_snprintf(szErr, cchErr, "Shim: MoMCore.dll refused the shim (core ABI version %d, shim %d)",
			info.iVersion, SHIM_CORE_ABI_VERSION);
		szErr[cchErr - 1] = 0;
		return 0;
	}
	char sz[256];
	for (int f = 0; f < SHIMFAM_COUNT; ++f)
	{
		s_proxyOff[f] = info.aiProxyOffset[f];
		s_entOff[f] = info.aiEntityOffset[f];
		s_entBase[f] = info.aiEntityBase[f];
		if (s_proxyOff[f] >= 0 && s_kind[f].pVtbl == NULL)
		{
			_snprintf(szErr, cchErr, "Shim: MoMCore.dll proxies %s, which this shim doesn't support", s_famNames[f]);
			szErr[cchErr - 1] = 0;
			return 0;
		}
		if (s_proxyOff[f] >= 0)
		{
			_snprintf(sz, sizeof(sz), "# proxied: %s (stand-in pointer at core offset %d)", s_famNames[f], s_proxyOff[f]);
			sz[sizeof(sz) - 1] = 0;
			logLine(sz);
		}
	}
	s_pfnEntitySetup = info.pfnEntitySetup;
	return 1;
}

// ---- translation ----

// If p is a genuine core object of the family, its stand-in; else NULL. p came from the exe and may be
// anything (a stale pointer into freed or unmapped memory), so the reads are guarded. Off the hot path:
// only pointers that aren't stand-ins get here. No C++ objects in this function (SEH).
static void* probeBackLink(int family, void* p, int off)
{
	__try
	{
		void* pBack = *(void**)((char*)p + off);
		if (pBack != NULL && *(const void**)pBack == (const void*)s_kind[family].pVtbl
			&& proxyCore(family, pBack) == p)
		{
			return pBack;
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}
	return NULL;
}

extern "C" void* shimToExe(int family, void* p, int site)
{
	if (p == NULL || family < 0 || family >= SHIMFAM_COUNT || s_known[family] == NULL)
	{
		return p;
	}
	++s_toExe[family];
	int off = s_proxyOff[family];
	if (off >= 0)
	{
		void* px = *(void**)((char*)p + off);
		if (px != NULL)
		{
			return px;
		}
		report("NOPROXY", family, p, site);
		return p;
	}
	s_known[family]->insert(p);
	return p;
}

extern "C" void* shimToCore(int family, void* p, int site)
{
	if (p == NULL || family < 0 || family >= SHIMFAM_COUNT || s_known[family] == NULL)
	{
		return p;
	}
	++s_toCore[family];
	int off = s_proxyOff[family];
	if (off >= 0)
	{
		if (*(const void**)p == (const void*)s_kind[family].pVtbl)
		{
			void* pCore = proxyCore(family, p);
			if (pCore != NULL && *(void**)((char*)pCore + off) == p)
			{
				healEntity(family, p, pCore, site);
				return pCore;
			}
			if (pCore == NULL)
			{
				report("DEAD", family, p, site);
				return NULL;
			}
			report("STALE", family, p, site);
			return pCore;
		}
		// A genuine core object links to a stand-in that links back to it.
		void* pBack = probeBackLink(family, p, off);
		if (pBack != NULL)
		{
			++s_coreBack[family];
			int t = site >> 16, i = site & 0xffff;
			if ((t == 0 || t == 1) && !s_coreSeen[t][i])
			{
				s_coreSeen[t][i] = 1;
				char sz[512];
				_snprintf(sz, sizeof(sz), "CORE %s %p at %s (core object from an inline getter; accepted)",
					s_famNames[family], p, siteName(site));
				sz[sizeof(sz) - 1] = 0;
				logLine(sz);
			}
			healEntity(family, pBack, p, site);
			return p;
		}
		report("NOTPROXY", family, p, site);
		return p;
	}
	if (s_known[family]->find(p) == s_known[family]->end())
	{
		report("UNKNOWN", family, p, site);
		// Accept it from now on, so one untranslated path shows up once per site rather than on every call.
		s_known[family]->insert(p);
	}
	return p;
}

// CvDLLEntity* from the exe (CvDLLEntity::IsSelected): a unit stand-in, or an object the exe got
// directly (a city, until cities have stand-ins).
extern "C" void* shimEntityToCore(void* p, int site)
{
	if (p == NULL)
	{
		return p;
	}
	for (int f = 0; f < SHIMFAM_COUNT; ++f)
	{
		if (s_kind[f].pVtbl != NULL && s_proxyOff[f] >= 0 && s_entBase[f] >= 0
			&& *(const void**)p == (const void*)s_kind[f].pVtbl)
		{
			void* pCore = shimToCore(f, p, site);
			return (char*)pCore + s_entBase[f];
		}
	}
	return p;
}

// std::vector<Family*>& filled by the core and read by the exe (CvGame::getPlotUnits). Same layout in the
// shim and the exe (both VC7.1 msvcp71), so any pointer element type can be walked as void*.
extern "C" void shimVecToCore(int family, void* pVec, int site)
{
	std::vector<void*>& v = *(std::vector<void*>*)pVec;
	for (size_t i = 0; i < v.size(); ++i)
	{
		v[i] = shimToCore(family, v[i], site);
	}
}

extern "C" void shimVecToExe(int family, void* pVec, int site)
{
	std::vector<void*>& v = *(std::vector<void*>*)pVec;
	for (size_t i = 0; i < v.size(); ++i)
	{
		v[i] = shimToExe(family, v[i], site);
	}
}

extern "C" void shimXlateReport()
{
	char sz[256];
	logLine("# summary: family to_exe to_core unknown known_pointers(identity)|live_stand-ins(proxied)");
	for (int f = 0; f < SHIMFAM_COUNT; ++f)
	{
		unsigned known = (s_proxyOff[f] >= 0) ? (unsigned)(s_proxyMade[f] - s_proxyFreed[f])
			: (s_known[f] ? (unsigned)s_known[f]->size() : 0u);
		_snprintf(sz, sizeof(sz), "%-10s %10lu %10lu %8lu %8u%s", s_famNames[f], s_toExe[f], s_toCore[f],
			s_unknown[f], known, (s_proxyOff[f] >= 0) ? "  (stand-ins)" : "");
		sz[sizeof(sz) - 1] = 0;
		logLine(sz);
	}
	for (int f = 0; f < SHIMFAM_COUNT; ++f)
	{
		if (s_proxyOff[f] >= 0)
		{
			_snprintf(sz, sizeof(sz), "stand-ins %s: created %lu, core object destroyed %lu, core objects passed back %lu, entity fixes %lu",
				s_famNames[f], s_proxyMade[f], s_proxyFreed[f], s_coreBack[f], s_entityHeals[f]);
			sz[sizeof(sz) - 1] = 0;
			logLine(sz);
		}
	}
	if (s_vcalls > 0)
	{
		_snprintf(sz, sizeof(sz), "virtual calls on stand-ins: %lu", s_vcalls);
		sz[sizeof(sz) - 1] = 0;
		logLine(sz);
	}
	for (int t = 0; t < 2; ++t)
	{
		int n = (t == 0) ? g_xlateSitesFwdCount : g_xlateSitesIfaceCount;
		for (int i = 0; i < n; ++i)
		{
			if (s_unknownPerSite[t] && s_unknownPerSite[t][i] > 0)
			{
				_snprintf(sz, sizeof(sz), "site %s: %u unexpected", siteName((t << 16) | i), s_unknownPerSite[t][i]);
				sz[sizeof(sz) - 1] = 0;
				logLine(sz);
			}
		}
	}
	logLine("# run end");
}
