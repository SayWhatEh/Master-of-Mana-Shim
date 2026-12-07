// See ExeLayout.h. Only does something when the replicas are in use (EXE_LAYOUT 1).
#include "CvGameCoreDLL.h"
#if EXE_LAYOUT
#include <windows.h>

// msvcr71's operator new/delete: what the exe's VC7.1 std::allocator uses. msvcr71.dll is already loaded by the
// exe (and by the shim); never loaded or changed by us. Without it (tests) the core's own operators stand in.
typedef void* (__cdecl* ExeNewFn)(unsigned int);
typedef void (__cdecl* ExeDeleteFn)(void*);
static ExeNewFn s_pfnNew = 0;
static ExeDeleteFn s_pfnDelete = 0;

static void exeHeapResolve()
{
	HMODULE h = GetModuleHandleA("msvcr71.dll");
	if (h)
	{
		s_pfnNew = (ExeNewFn)GetProcAddress(h, "??2@YAPAXI@Z");
		s_pfnDelete = (ExeDeleteFn)GetProcAddress(h, "??3@YAXPAX@Z");
	}
	if (s_pfnNew == 0 || s_pfnDelete == 0)
	{
		s_pfnNew = 0;
		s_pfnDelete = 0;
	}
}

void* exeHeapAlloc(unsigned int nBytes)
{
	if (s_pfnNew == 0) exeHeapResolve();
	return s_pfnNew ? s_pfnNew(nBytes) : ::operator new(nBytes);
}

void exeHeapFree(void* p)
{
	if (p == 0) return;
	if (s_pfnDelete == 0) exeHeapResolve();
	if (s_pfnDelete) s_pfnDelete(p); else ::operator delete(p);
}
#endif
