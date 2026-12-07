// See ShimXlate.h.
//   Proxied families (3b.3b; Plot, Unit, City, Map): stand-in <-> core object, O(1) both ways (ShimCoreAbi.h).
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
extern "C" unsigned shimApiSig();   // generated/forwarders.cpp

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
static void* (__cdecl* s_pfnNewSelectionGroup)() = NULL;
static void (__cdecl* s_pfnDeleteSelectionGroup)(void*) = NULL;
static void (__cdecl* s_pfnMapSerialize)(void*, void*, int) = NULL;
extern "C" void* const g_shimIfFns[];                                    // generated/ifaces.cpp
extern "C" const int g_shimIfCount;
extern "C" const unsigned g_shimIfSig;
extern "C" void shimStreamReport(void (*pfnLog)(const char*));        // generated/ifaces.cpp
// Python stand-ins (Phase 3b.4): pybind/generated/pybind.cpp and pybind/manual.cpp
#include "pybind/ShimPyManual.h"
extern "C" int shimPyCount();
extern "C" unsigned shimPySig();
extern "C" void** shimPyTable();
extern "C" void** shimPyManualTable();
extern "C" void* shimMakePyObject(const char* szType, void* p);
typedef int (__cdecl* PyTableFn)(void* const** ppTable, unsigned* pSig);
typedef int (__cdecl* PyManualTableFn)(void* const** ppTable, int* piVersion);
static unsigned long s_entityHeals[SHIMFAM_COUNT];

// Last boundary events, dumped by the crash handler. Cheap enough for the hot path.
struct ShimEvent
{
	int iSite;       // site id, or -1
	char cKind;      // 'X' core->exe, 'C' exe->core, '+' stand-in created, '-' core object destroyed, 'V' vtable call
	char cFamily;
	void* p;         // pointer passed in
	void* q;         // pointer handed out
};
#define SHIM_RING 64
static ShimEvent s_ring[SHIM_RING];
static unsigned s_ringPos = 0;
static inline void ringAdd(int iSite, char cKind, int iFamily, void* p, void* q)
{
	ShimEvent& e = s_ring[s_ringPos++ & (SHIM_RING - 1)];
	e.iSite = iSite; e.cKind = cKind; e.cFamily = (char)iFamily; e.p = p; e.q = q;
}
static volatile LONG s_inProbe = 0;   // guarded reads in progress: the crash handler ignores those faults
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

// Slot 1 of units and cities: CvDLLEntity::setup(), __thiscall with no arguments. Forward to the core.
static void entitySlot1(int family, void* self, void* pCore)
{
	ringAdd(-1, 'V', family, self, pCore);
	if (pCore == NULL)
	{
		if (s_vcalls++ < 20)
		{
			char sz[160];
			_snprintf(sz, sizeof(sz), "DEAD %s %p: exe called setup() (vtable slot 1) after the object was destroyed; ignored",
				s_famNames[family], self);
			sz[sizeof(sz) - 1] = 0;
			logLine(sz);
		}
		return;
	}
	if (s_pfnEntitySetup != NULL)
	{
		healEntity(family, self, pCore, -1);
		s_pfnEntitySetup(family, pCore);
	}
}
static void __fastcall unitSlot1(void* self, int /*edx*/)
{
	entitySlot1(SHIMFAM_Unit, self, ((ShimUnitProxy*)self)->pCore);
}
static void __fastcall citySlot1(void* self, int /*edx*/)
{
	entitySlot1(SHIMFAM_City, self, ((ShimCityProxy*)self)->pCore);
}

// City slots 2-8 (AI_init ... AI_specialistValue): MoM kept them in place, so the exe could call them.
// Jump to the same slot of the core object with this = the core city; the stack is untouched, so
// arguments and cleanup are the core function's own. Calls are counted (s_cityVcalls, in the summary).
// A destroyed city: log, return 0, pop the slot's arguments.
static unsigned long s_cityVcalls[9];
static unsigned long s_mapVcalls[3];
static void __cdecl proxyDeadVcall(int iSlot, void* self)
{
	if (s_vcalls++ < 20)
	{
		char sz[160];
		_snprintf(sz, sizeof(sz), "DEAD %p: exe called vtable slot %d after the object was destroyed; ignored", self, iSlot);
		sz[sizeof(sz) - 1] = 0;
		logLine(sz);
	}
}
#define PROXY_SLOT(name, counters, Proxy, k, popbytes) \
	static __declspec(naked) void name##k() \
	{ \
		__asm inc dword ptr [counters + 4 * k] \
		__asm mov eax, [ecx]Proxy.pCore \
		__asm test eax, eax \
		__asm jz dead \
		__asm mov ecx, eax \
		__asm mov eax, [ecx] \
		__asm jmp dword ptr [eax + 4 * k] \
		__asm dead: \
		__asm push ecx \
		__asm push k \
		__asm call proxyDeadVcall \
		__asm add esp, 8 \
		__asm xor eax, eax \
		__asm ret popbytes \
	}
#define CITY_SLOT(k, popbytes) PROXY_SLOT(citySlot, s_cityVcalls, ShimCityProxy, k, popbytes)
CITY_SLOT(2, 0)    // AI_init()
CITY_SLOT(3, 0)    // AI_reset()
CITY_SLOT(4, 0)    // AI_doTurn()
CITY_SLOT(5, 0)    // AI_assignWorkingPlots()
CITY_SLOT(6, 0)    // AI_updateAssignWork()
CITY_SLOT(7, 0)    // bool AI_avoidGrowth()
CITY_SLOT(8, 12)   // int AI_specialistValue(SpecialistTypes, bool, bool)

// Map slots 1-2: read(FDataStreamBase*), write(FDataStreamBase*). The exe loads and saves the map
// through them (once per load, once per autosave). The core gets the stream wrapped (generated/ifaces.cpp),
// like every other stream crossing.
static void mapSerialize(void* self, void* pStream, int bWrite)
{
	++s_mapVcalls[bWrite ? 2 : 1];
	void* pCore = ((ShimMapProxy*)self)->pCore;
	ringAdd(-1, 'V', SHIMFAM_Map, self, pCore);
	if (pCore == NULL || s_pfnMapSerialize == NULL)
	{
		proxyDeadVcall(bWrite ? 2 : 1, self);
		return;
	}
	s_pfnMapSerialize(pCore, pStream, bWrite);   // the exe's stream; the core wraps it (core_ifaces.cpp)
}
static void __fastcall mapSlot1(void* self, int /*edx*/, void* pStream) { mapSerialize(self, pStream, 0); }
static void __fastcall mapSlot2(void* self, int /*edx*/, void* pStream) { mapSerialize(self, pStream, 1); }

static const void* const s_plotVtbl[1] = { (const void*)&proxySlot0 };
static const void* const s_unitVtbl[2] = { (const void*)&proxySlot0, (const void*)&unitSlot1 };
static const void* const s_cityVtbl[9] = { (const void*)&proxySlot0, (const void*)&citySlot1,
	(const void*)&citySlot2, (const void*)&citySlot3, (const void*)&citySlot4, (const void*)&citySlot5,
	(const void*)&citySlot6, (const void*)&citySlot7, (const void*)&citySlot8 };
static const void* const s_mapVtbl[3] = { (const void*)&proxySlot0, (const void*)&mapSlot1, (const void*)&mapSlot2 };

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
	ProxyKind city = { s_cityVtbl, sizeof(ShimCityProxy), offsetof(ShimCityProxy, pCore), offsetof(ShimCityProxy, pEntity) };
	s_kind[SHIMFAM_Unit] = unit;
	ProxyKind map = { s_mapVtbl, sizeof(ShimMapProxy), offsetof(ShimMapProxy, pCore), -1 };
	s_kind[SHIMFAM_City] = city;
	s_kind[SHIMFAM_Map] = map;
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
		ringAdd(-1, '+', family, pCore, px);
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
		ringAdd(-1, '-', family, *(void**)((char*)pProxy + s_kind[family].iCoreOff), pProxy);
		*(void**)((char*)pProxy + s_kind[family].iCoreOff) = NULL;
		++s_proxyFreed[family];
	}
}

static const ShimHooks s_hooks = { SHIM_CORE_ABI_VERSION, &hookCreateProxy, &hookDestroyProxy, &shimMakePyObject,
	g_shimIfFns, g_shimIfCount, g_shimIfSig };

static bool isGroupVtbl(const void* vt);   // defined with the selection group code below

// ---- crash report ----
// A vectored exception handler: sees faults first (before the exe's own handlers) and writes what it can
// to shim_audit.log, then lets the fault continue as before. Plain C, guarded reads, no allocation.

static bool safeRead(const void* a, void* out, int n)
{
	bool ok = false;
	InterlockedIncrement(&s_inProbe);
	__try
	{
		memcpy(out, a, n);
		ok = true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}
	InterlockedDecrement(&s_inProbe);
	return ok;
}

// "Module+0xOFF", "Unit stand-in", "heap" or "unmapped" for an address.
static void describeAddr(const void* a, char* out, int n)
{
	MEMORY_BASIC_INFORMATION mbi;
	if (a == NULL)
	{
		_snprintf(out, n, "NULL");
	}
	else if (VirtualQuery(a, &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT)
	{
		_snprintf(out, n, "%p (unmapped)", a);
	}
	else
	{
		char szPath[MAX_PATH];
		if (mbi.AllocationBase != NULL && GetModuleFileNameA((HMODULE)mbi.AllocationBase, szPath, MAX_PATH))
		{
			const char* szName = strrchr(szPath, '\\');
			_snprintf(out, n, "%s+0x%X", szName ? szName + 1 : szPath, (unsigned)((const char*)a - (const char*)mbi.AllocationBase));
		}
		else
		{
			const void* vt = NULL;
			const char* szWhat = "data";
			if (safeRead(a, &vt, sizeof(vt)))
			{
				for (int f = 0; f < SHIMFAM_COUNT; ++f)
				{
					if (s_kind[f].pVtbl != NULL && vt == (const void*)s_kind[f].pVtbl)
					{
						szWhat = (f == SHIMFAM_Unit) ? "Unit stand-in" : (f == SHIMFAM_City) ? "City stand-in" : (f == SHIMFAM_Map) ? "Map stand-in" : "Plot stand-in";
					}
				}
				if (isGroupVtbl(vt))
				{
					szWhat = "exe selection group";
				}
			}
			_snprintf(out, n, "%p (%s)", a, szWhat);
		}
	}
	out[n - 1] = 0;
}

static bool isCode(const void* a)
{
	MEMORY_BASIC_INFORMATION mbi;
	if (VirtualQuery(a, &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE)
	{
		return false;
	}
	return (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

static LONG s_crashes = 0;

static LONG CALLBACK shimCrashHandler(EXCEPTION_POINTERS* ep)
{
	DWORD code = ep->ExceptionRecord->ExceptionCode;
	if (s_inProbe > 0)
	{
		return EXCEPTION_CONTINUE_SEARCH;
	}
	if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_PRIV_INSTRUCTION
		&& code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_ARRAY_BOUNDS_EXCEEDED)
	{
		return EXCEPTION_CONTINUE_SEARCH;
	}
	if (InterlockedIncrement(&s_crashes) > 3)
	{
		return EXCEPTION_CONTINUE_SEARCH;
	}
	CONTEXT* c = ep->ContextRecord;
	char sz[512], a1[160], a2[160];
	logLine("# FAULT ---------------------------------------------------------------");
	describeAddr(ep->ExceptionRecord->ExceptionAddress, a1, sizeof(a1));
	_snprintf(sz, sizeof(sz), "FAULT code %08lX at %s (thread %lu)", code, a1, GetCurrentThreadId());
	sz[sizeof(sz) - 1] = 0; logLine(sz);
	if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
	{
		ULONG_PTR how = ep->ExceptionRecord->ExceptionInformation[0];
		describeAddr((void*)ep->ExceptionRecord->ExceptionInformation[1], a2, sizeof(a2));
		_snprintf(sz, sizeof(sz), "FAULT %s of %s", how == 0 ? "read" : (how == 1 ? "write" : "execute"), a2);
		sz[sizeof(sz) - 1] = 0; logLine(sz);
	}
	unsigned char bytes[16];
	if (safeRead(ep->ExceptionRecord->ExceptionAddress, bytes, sizeof(bytes)))
	{
		char* q = sz + _snprintf(sz, sizeof(sz), "FAULT bytes");
		for (int i = 0; i < 16; ++i) q += _snprintf(q, 8, " %02X", bytes[i]);
		logLine(sz);
	}
	const char* names[8] = { "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp" };
	DWORD regs[8] = { c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp };
	for (int r = 0; r < 8; ++r)
	{
		describeAddr((void*)regs[r], a1, sizeof(a1));
		_snprintf(sz, sizeof(sz), "FAULT %s %08lX %s", names[r], regs[r], a1);
		sz[sizeof(sz) - 1] = 0; logLine(sz);
	}
	// Return addresses on the stack (values pointing into code), innermost first.
	int nFound = 0;
	for (int i = 0; i < 2048 && nFound < 48; ++i)
	{
		DWORD v = 0;
		if (!safeRead((const DWORD*)c->Esp + i, &v, sizeof(v)))
		{
			break;
		}
		if (v > 0x10000 && isCode((void*)v))
		{
			describeAddr((void*)v, a1, sizeof(a1));
			_snprintf(sz, sizeof(sz), "FAULT stack[%d] %s", i, a1);
			sz[sizeof(sz) - 1] = 0; logLine(sz);
			++nFound;
		}
	}
	// What crossed the boundary last, oldest first.
	for (int k = 0; k < SHIM_RING; ++k)
	{
		const ShimEvent& e = s_ring[(s_ringPos + k) & (SHIM_RING - 1)];
		if (e.cKind == 0) continue;
		_snprintf(sz, sizeof(sz), "FAULT recent %c %-6s %p -> %p %s", e.cKind,
			(e.cFamily >= 0 && e.cFamily < SHIMFAM_COUNT) ? s_famNames[(int)e.cFamily] : "?", e.p, e.q,
			e.iSite >= 0 ? siteName(e.iSite) : "");
		sz[sizeof(sz) - 1] = 0; logLine(sz);
	}
	logLine("# FAULT end (the fault continues to the game's own handling)");
	return EXCEPTION_CONTINUE_SEARCH;
}

typedef PVOID (WINAPI* AddVehFn)(ULONG, PVECTORED_EXCEPTION_HANDLER);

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
	AddVehFn pfnAdd = (AddVehFn)GetProcAddress(GetModuleHandleA("kernel32.dll"), "AddVectoredExceptionHandler");
	if (pfnAdd != NULL)
	{
		pfnAdd(1, &shimCrashHandler);
	}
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
	s_pfnNewSelectionGroup = info.pfnNewSelectionGroup;
	s_pfnDeleteSelectionGroup = info.pfnDeleteSelectionGroup;
	s_pfnMapSerialize = info.pfnMapSerialize;

	// Export entry signatures (strings cross as characters since Phase 4.2): must match the generated shim.
	typedef unsigned (__cdecl* ApiSigFn)();
	ApiSigFn pfnApiSig = (ApiSigFn)GetProcAddress((HMODULE)hCore, "momcore_apiSig");
	if (pfnApiSig == NULL || pfnApiSig() != shimApiSig())
	{
		_snprintf(szErr, cchErr, "Shim: export signature mismatch (core %08X, shim %08X). Rebuild core and shim together.",
			pfnApiSig ? pfnApiSig() : 0, shimApiSig());
		szErr[cchErr - 1] = 0;
		return 0;
	}

	// Python stand-ins: both core tables must match what this shim was generated against.
	PyTableFn pfnPy = (PyTableFn)GetProcAddress((HMODULE)hCore, "momcore_pyTable");
	PyManualTableFn pfnPyManual = (PyManualTableFn)GetProcAddress((HMODULE)hCore, "momcore_pyManualTable");
	if (pfnPy == NULL || pfnPyManual == NULL)
	{
		_snprintf(szErr, cchErr, "Shim: MoMCore.dll has no Python tables; core and shim don't match");
		szErr[cchErr - 1] = 0;
		return 0;
	}
	void* const* pTable = NULL;
	unsigned uSig = 0;
	int n = pfnPy(&pTable, &uSig);
	if (n != shimPyCount() || uSig != shimPySig())
	{
		_snprintf(szErr, cchErr, "Shim: Python table mismatch (core %d entries, signature %08X; shim %d, %08X). "
			"Rebuild core and shim together.", n, uSig, shimPyCount(), shimPySig());
		szErr[cchErr - 1] = 0;
		return 0;
	}
	memcpy(shimPyTable(), pTable, n * sizeof(void*));
	int iVersion = 0;
	int nManual = pfnPyManual(&pTable, &iVersion);
	if (nManual != SPM_COUNT || iVersion != SHIM_PY_MANUAL_VERSION)
	{
		_snprintf(szErr, cchErr, "Shim: hand-written Python table mismatch (core %d/v%d, shim %d/v%d)",
			nManual, iVersion, SPM_COUNT, SHIM_PY_MANUAL_VERSION);
		szErr[cchErr - 1] = 0;
		return 0;
	}
	memcpy(shimPyManualTable(), pTable, nManual * sizeof(void*));
	_snprintf(sz, sizeof(sz), "# Python: %d core entries (signature %08X) + %d hand-written; bindings registered by the shim",
		n, uSig, nManual);
	sz[sizeof(sz) - 1] = 0;
	logLine(sz);
	return 1;
}

// ---- the exe's own selection group (DESIGN §11) ----
// The exe allocates CvSelectionGroupAI at the vanilla 116 bytes (embedded in its own structures) and
// calls the exported constructor and destructor on that memory. The shim's constructor writes this
// header into it and gets a real group from the core. Every export called on the block is forwarded to
// that real group (Group family translation below). The exe reads no group fields (MoM shifted them all)
// and can't use vtable slots past 0 (MoM changed slot 1), so the header is all it needs.
struct ShimGroupBlock
{
	const void* pVtbl;   // s_groupVtbl: identifies a stand-in
	void* pCore;         // the core's CvSelectionGroupAI; NULL after the destructor
	unsigned uMagic;
};
#define SHIM_GROUP_MAGIC 0x53475250u   // 'SGRP'

// Slot 0, scalar deleting destructor: the exe destroys its group through the exported destructor, not
// the vtable. If it ever does, behave like the destructor and log it. Freeing the memory (flags & 1)
// is left to the exe: the block isn't ours.
extern "C" void __fastcall shimGroupDtor(void* self, int edx);
static void* __fastcall groupSlot0(void* self, int edx, unsigned /*flags*/)
{
	if (s_vcalls++ < 20)
	{
		char sz[128];
		_snprintf(sz, sizeof(sz), "VCALL Group %p slot 0 (destructor) on the exe's selection group", self);
		sz[sizeof(sz) - 1] = 0;
		logLine(sz);
	}
	shimGroupDtor(self, edx);
	return self;
}
static const void* const s_groupVtbl[1] = { (const void*)&groupSlot0 };
static bool isGroupVtbl(const void* vt)
{
	return vt == (const void*)s_groupVtbl;
}

// Live exe-owned groups, for core -> exe translation (the core hands its twin back, e.g. to the
// interface). The exe has one or two; a short list is enough.
#define SHIM_MAX_GROUPS 16
static ShimGroupBlock* s_groups[SHIM_MAX_GROUPS];
static unsigned long s_groupsMade = 0, s_groupsFreed = 0;

extern "C" void* __fastcall shimGroupCtor(void* self, int /*edx*/)
{
	ShimGroupBlock* b = (ShimGroupBlock*)self;
	b->pVtbl = s_groupVtbl;
	b->pCore = (s_pfnNewSelectionGroup != NULL) ? s_pfnNewSelectionGroup() : NULL;
	b->uMagic = SHIM_GROUP_MAGIC;
	++s_groupsMade;
	ringAdd(-1, '+', SHIMFAM_Group, b->pCore, b);
	int i;
	for (i = 0; i < SHIM_MAX_GROUPS; ++i)
	{
		if (s_groups[i] == NULL)
		{
			s_groups[i] = b;
			break;
		}
	}
	char sz[160];
	_snprintf(sz, sizeof(sz), "# exe selection group %p constructed, core group %p%s", self, b->pCore,
		i == SHIM_MAX_GROUPS ? " (list full: core->exe translation won't find it)" : "");
	sz[sizeof(sz) - 1] = 0;
	logLine(sz);
	return self;
}

extern "C" void __fastcall shimGroupDtor(void* self, int /*edx*/)
{
	ShimGroupBlock* b = (ShimGroupBlock*)self;
	if (b->pVtbl != s_groupVtbl || b->uMagic != SHIM_GROUP_MAGIC)
	{
		report("NOTPROXY", SHIMFAM_Group, self, -1);
		return;
	}
	ringAdd(-1, '-', SHIMFAM_Group, b->pCore, b);
	for (int i = 0; i < SHIM_MAX_GROUPS; ++i)
	{
		if (s_groups[i] == b)
		{
			s_groups[i] = NULL;
		}
	}
	if (b->pCore != NULL && s_pfnDeleteSelectionGroup != NULL)
	{
		s_pfnDeleteSelectionGroup(b->pCore);
		++s_groupsFreed;
	}
	b->pCore = NULL;
}

// ---- translation ----

// If p is a genuine core object of the family, its stand-in; else NULL. p came from the exe and may be
// anything (a stale pointer into freed or unmapped memory), so the reads are guarded. Off the hot path:
// only pointers that aren't stand-ins get here. No C++ objects in this function (SEH).
static void* probeBackLink(int family, void* p, int off)
{
	void* pResult = NULL;
	InterlockedIncrement(&s_inProbe);
	__try
	{
		void* pBack = *(void**)((char*)p + off);
		if (pBack != NULL && *(const void**)pBack == (const void*)s_kind[family].pVtbl
			&& proxyCore(family, pBack) == p)
		{
			pResult = pBack;
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}
	InterlockedDecrement(&s_inProbe);
	return pResult;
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
			ringAdd(site, 'X', family, p, px);
			return px;
		}
		report("NOPROXY", family, p, site);
		return p;
	}
	if (family == SHIMFAM_Group)
	{
		for (int i = 0; i < SHIM_MAX_GROUPS; ++i)
		{
			if (s_groups[i] != NULL && s_groups[i]->pCore == p)
			{
				ringAdd(site, 'X', family, p, s_groups[i]);
				return s_groups[i];
			}
		}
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
				ringAdd(site, 'C', family, p, pCore);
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
	if (family == SHIMFAM_Group && *(const void**)p == (const void*)s_groupVtbl)
	{
		ShimGroupBlock* b = (ShimGroupBlock*)p;
		if (b->pCore == NULL)
		{
			report("DEAD", family, p, site);
			return NULL;
		}
		ringAdd(site, 'C', family, p, b->pCore);
		return b->pCore;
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
	for (int k = 2; k < 9; ++k)
	{
		if (s_cityVcalls[k] > 0)
		{
			_snprintf(sz, sizeof(sz), "exe called City vtable slot %d: %lu times", k, s_cityVcalls[k]);
			sz[sizeof(sz) - 1] = 0;
			logLine(sz);
		}
	}
	_snprintf(sz, sizeof(sz), "exe selection groups: constructed %lu, destroyed %lu", s_groupsMade, s_groupsFreed);
	sz[sizeof(sz) - 1] = 0;
	logLine(sz);
	for (int k = 1; k < 3; ++k)
	{
		if (s_mapVcalls[k] > 0)
		{
			_snprintf(sz, sizeof(sz), "exe called Map vtable slot %d (%s): %lu times", k, k == 1 ? "read" : "write", s_mapVcalls[k]);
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
	shimStreamReport(&logLine);
	logLine("# run end");
}
