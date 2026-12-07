// Shim loader (DESIGN.md §4.1).
//
// The exe loads this DLL as Assets\CvGameCoreDLL.dll. On DLL_PROCESS_ATTACH it loads MoMCore.dll from
// the same folder by full path, and fills the jump table used by the exported stubs (generated/stubs.s):
//   FWD exports jump to their typed forwarder (generated/forwarders.cpp), which calls the core's C entry
//   point momcore_<i>. That entry point is resolved here into g_coreFn.
//   RAW exports jump straight to the same mangled export in MoMCore.dll (Phase 3a behavior).
//
// Loading the core from DllMain is acceptable here: MoMCore's DllMain only calls timeBeginPeriod, and
// every DLL it imports (msvcr71, msvcp71, boost_python, python24, user32, winmm) is already loaded
// by the exe.
//
// If anything is missing, the shim says so in a message box and in shim.log next to the DLL, and
// refuses to load. The exe then fails at startup with a clear cause instead of crashing later.

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "ShimTable.h"
#include "ShimXlate.h"
#include "generated/symbols.inc"

extern "C" void* g_shimTable[SHIM_NUM_SYMBOLS] = { 0 };
extern "C" void* g_coreFn[SHIM_NUM_SYMBOLS] = { 0 };

static HMODULE g_hCore = NULL;

// The core's function for an export, by its mangled name (shim-native classes reaching the core: ShimValues.cpp).
extern "C" void* shimCoreFnByName(const char* szMangled)
{
	for (int i = 0; i < SHIM_NUM_SYMBOLS; ++i)
	{
		if (strcmp(g_shimSymbols[i], szMangled) == 0)
		{
			return g_coreFn[i];
		}
	}
	return NULL;
}

static void shimLog(const char* szDir, const char* szMsg)
{
	char szPath[MAX_PATH * 2];
	_snprintf(szPath, sizeof(szPath), "%sshim.log", szDir);
	szPath[sizeof(szPath) - 1] = 0;
	FILE* f = fopen(szPath, "a");
	if (f != NULL)
	{
		fprintf(f, "%s\n", szMsg);
		fclose(f);
	}
}

static BOOL shimLoadCore(HMODULE hSelf)
{
	char szDir[MAX_PATH];
	DWORD n = GetModuleFileNameA(hSelf, szDir, MAX_PATH);
	if (n == 0 || n >= MAX_PATH)
	{
		return FALSE;
	}
	char* pSlash = strrchr(szDir, '\\');
	if (pSlash == NULL)
	{
		return FALSE;
	}
	pSlash[1] = 0;   // keep the trailing backslash

	shimXlateInit(szDir);

	char szCore[MAX_PATH * 2];
	_snprintf(szCore, sizeof(szCore), "%sMoMCore.dll", szDir);
	szCore[sizeof(szCore) - 1] = 0;

	// LOAD_WITH_ALTERED_SEARCH_PATH: the core's own imports are searched from its folder first.
	g_hCore = LoadLibraryExA(szCore, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (g_hCore == NULL)
	{
		char szMsg[MAX_PATH * 3];
		_snprintf(szMsg, sizeof(szMsg), "Shim: could not load %s (error %lu)", szCore, GetLastError());
		szMsg[sizeof(szMsg) - 1] = 0;
		shimLog(szDir, szMsg);
		MessageBoxA(NULL, szMsg, "Master of Mana Shim", MB_OK | MB_ICONERROR);
		return FALSE;
	}

	int iMissing = 0;
	for (int i = 0; i < SHIM_NUM_SYMBOLS; ++i)
	{
		const char* szName;
		if (g_shimFwd[i] != 0)
		{
			szName = g_coreEntries[i];
			g_coreFn[i] = (void*)GetProcAddress(g_hCore, szName);
			g_shimTable[i] = (g_coreFn[i] != NULL) ? g_shimFwd[i] : NULL;
		}
		else
		{
			szName = g_shimSymbols[i];
			g_shimTable[i] = (void*)GetProcAddress(g_hCore, szName);
		}
		if (g_shimTable[i] == NULL)
		{
			char szMsg[1024];
			_snprintf(szMsg, sizeof(szMsg), "Shim: MoMCore.dll has no export %s (for %s)", szName, g_shimSymbols[i]);
			szMsg[sizeof(szMsg) - 1] = 0;
			shimLog(szDir, szMsg);
			++iMissing;
		}
	}
	if (iMissing == 0)
	{
		char szErr[512];
		if (!shimXlateAttach((void*)g_hCore, szErr, sizeof(szErr)))
		{
			shimLog(szDir, szErr);
			MessageBoxA(NULL, szErr, "Master of Mana Shim", MB_OK | MB_ICONERROR);
			FreeLibrary(g_hCore);
			g_hCore = NULL;
			return FALSE;
		}
	}
	if (iMissing > 0)
	{
		char szMsg[256];
		_snprintf(szMsg, sizeof(szMsg), "Shim: %d export(s) missing from MoMCore.dll, see shim.log", iMissing);
		szMsg[sizeof(szMsg) - 1] = 0;
		MessageBoxA(NULL, szMsg, "Master of Mana Shim", MB_OK | MB_ICONERROR);
		FreeLibrary(g_hCore);
		g_hCore = NULL;
		return FALSE;
	}
	return TRUE;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD dwReason, LPVOID /*lpReserved*/)
{
	switch (dwReason)
	{
	case DLL_PROCESS_ATTACH:
		DisableThreadLibraryCalls(hModule);
		return shimLoadCore(hModule);
	case DLL_PROCESS_DETACH:
		shimXlateReport();
		// The core is unloaded by the OS at process exit. Freeing it here would run its destructors
		// while the exe may still hold pointers into it.
		break;
	}
	return TRUE;
}
