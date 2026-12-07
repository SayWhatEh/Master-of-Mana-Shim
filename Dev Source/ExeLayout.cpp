// See ExeLayout.h.
#include "CvGameCoreDLL.h"
#include "CvGameCoreDLLUndefNew.h"   // the real malloc/free below, not the memory-manager macros
#include <windows.h>

// ---- The exe's C runtime (msvcr71), already loaded by the exe; never loaded or changed by us. ----
// The original core was built /MD against msvcr71, so its malloc/free/_strdup were the exe's. A core built by a
// newer compiler links its own CRT; where such memory can reach the exe (or exe memory reaches us), use these.
typedef void* (__cdecl* ExeMallocFn)(size_t);
typedef void (__cdecl* ExeFreeFn)(void*);
static ExeMallocFn s_pfnCrtMalloc = 0;
static ExeFreeFn s_pfnCrtFree = 0;
static bool s_bCrtResolved = false;

static void exeCrtResolve()
{
	HMODULE h = GetModuleHandleA("msvcr71.dll");
	if (h)
	{
		s_pfnCrtMalloc = (ExeMallocFn)GetProcAddress(h, "malloc");
		s_pfnCrtFree = (ExeFreeFn)GetProcAddress(h, "free");
	}
	if (s_pfnCrtMalloc == 0 || s_pfnCrtFree == 0)
	{
		s_pfnCrtMalloc = 0;   // no msvcr71 (tests): our own CRT
		s_pfnCrtFree = 0;
	}
	s_bCrtResolved = true;
}

void* exeCrtMalloc(size_t n)
{
	if (!s_bCrtResolved) exeCrtResolve();
	return s_pfnCrtMalloc ? s_pfnCrtMalloc(n) : malloc(n);
}

void exeCrtFree(void* p)
{
	if (p == 0) return;
	if (!s_bCrtResolved) exeCrtResolve();
	if (s_pfnCrtFree) s_pfnCrtFree(p); else free(p);
}

char* exeCrtStrdup(const char* s)
{
	if (s == 0) return 0;
	size_t n = strlen(s) + 1;
	char* p = (char*)exeCrtMalloc(n);
	if (p) memcpy(p, s, n);
	return p;
}

#if EXE_LAYOUT
// ---- Memory of the VC7.1-layout replicas: what VC7.1's std::allocator in the original core used, i.e. the core's
// global operator new/delete (CvGameCoreDLL.cpp: the exe's memory manager once gDLL is set). Tests point it elsewhere.
typedef void* (__cdecl* ExeNewFn)(unsigned int);
typedef void (__cdecl* ExeDeleteFn)(void*);
static ExeNewFn s_pfnNew = 0;
static ExeDeleteFn s_pfnDelete = 0;

void exeHeapSetFns(void* (__cdecl* pfnNew)(unsigned int), void (__cdecl* pfnDelete)(void*))
{
	s_pfnNew = pfnNew;
	s_pfnDelete = pfnDelete;
}

void* exeHeapAlloc(unsigned int nBytes)
{
	return s_pfnNew ? s_pfnNew(nBytes) : ::operator new(nBytes);
}

void exeHeapFree(void* p)
{
	if (p == 0) return;
	if (s_pfnDelete) s_pfnDelete(p); else ::operator delete(p);
}
#endif
