// See ShimXlate.h. 3b.3a: identity mapping + provenance check.
#include <windows.h>
#include <stdio.h>
#include <set>
#include "ShimXlate.h"

// Site names, generated alongside the code that uses them.
extern "C" const char* const g_xlateSitesFwd[];
extern "C" const int g_xlateSitesFwdCount;
extern "C" const char* const g_xlateSitesIface[];
extern "C" const int g_xlateSitesIfaceCount;

static const char* const s_famNames[SHIMFAM_COUNT] = {
	"Area", "City", "Deal", "Game", "Globals", "Group", "Map", "Player", "Plot", "PlotGroup", "Team", "Unit"
};

static std::set<void*>* s_known[SHIMFAM_COUNT];   // pointers handed to the exe, per family
static char s_szLog[MAX_PATH * 2] = { 0 };
static unsigned long s_toExe[SHIMFAM_COUNT];
static unsigned long s_toCore[SHIMFAM_COUNT];
static unsigned long s_unknown[SHIMFAM_COUNT];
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

extern "C" void shimXlateInit(const char* szDir)
{
	_snprintf(s_szLog, sizeof(s_szLog), "%sshim_audit.log", szDir);
	s_szLog[sizeof(s_szLog) - 1] = 0;
	for (int f = 0; f < SHIMFAM_COUNT; ++f)
	{
		s_known[f] = new std::set<void*>();
	}
	s_unknownPerSite[0] = new unsigned short[g_xlateSitesFwdCount + 1];
	s_unknownPerSite[1] = new unsigned short[g_xlateSitesIfaceCount + 1];
	memset(s_unknownPerSite[0], 0, sizeof(unsigned short) * (g_xlateSitesFwdCount + 1));
	memset(s_unknownPerSite[1], 0, sizeof(unsigned short) * (g_xlateSitesIfaceCount + 1));
	logLine("# shim audit: run start (3b.3a identity translation + provenance check)");
}

extern "C" void* shimToExe(int family, void* p, int /*site*/)
{
	if (p != NULL && family >= 0 && family < SHIMFAM_COUNT && s_known[family] != NULL)
	{
		s_known[family]->insert(p);
		++s_toExe[family];
	}
	return p;
}

extern "C" void* shimToCore(int family, void* p, int site)
{
	if (p == NULL || family < 0 || family >= SHIMFAM_COUNT || s_known[family] == NULL)
	{
		return p;
	}
	++s_toCore[family];
	if (s_known[family]->find(p) == s_known[family]->end())
	{
		++s_unknown[family];
		int t = site >> 16, i = site & 0xffff;
		unsigned short* pc = (t == 0 || t == 1) ? &s_unknownPerSite[t][i] : NULL;
		if (pc == NULL || *pc < 5)
		{
			char sz[512];
			_snprintf(sz, sizeof(sz), "UNKNOWN %s %p at %s", s_famNames[family], p, siteName(site));
			sz[sizeof(sz) - 1] = 0;
			logLine(sz);
		}
		if (pc != NULL && *pc < 0xffff) ++*pc;
		// Accept it from now on, so one untranslated path shows up once per site rather than on every call.
		s_known[family]->insert(p);
	}
	return p;
}

extern "C" void shimXlateReport()
{
	char sz[256];
	logLine("# summary: family to_exe to_core unknown known_pointers");
	for (int f = 0; f < SHIMFAM_COUNT; ++f)
	{
		_snprintf(sz, sizeof(sz), "%-10s %10lu %10lu %8lu %8u", s_famNames[f], s_toExe[f], s_toCore[f],
			s_unknown[f], s_known[f] ? (unsigned)s_known[f]->size() : 0u);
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
				_snprintf(sz, sizeof(sz), "site %s: %u unknown", siteName((t << 16) | i), s_unknownPerSite[t][i]);
				sz[sizeof(sz) - 1] = 0;
				logLine(sz);
			}
		}
	}
	logLine("# run end");
}
