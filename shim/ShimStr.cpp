// See ShimStr.h. Compiled with the shim's private copy of the game headers (CvString.h).
#include "CvGameCoreDLL.h"
#include <new>
#include <map>
#include "ShimStr.h"

typedef std::basic_string<wchar> ShimWStr;   // CvWString adds no fields to std::wstring
typedef std::string ShimAStr;                // nor CvString to std::string

extern "C" void shimStrIn(int kind, const void* obj, const void** ppChars, int* pnLength)
{
	if (obj == NULL)
	{
		*ppChars = NULL;
		*pnLength = -1;
		return;
	}
	switch (kind)
	{
	case 0: *ppChars = ((const ShimWStr*)obj)->c_str(); *pnLength = (int)((const ShimWStr*)obj)->size(); break;
	case 1: *ppChars = ((const ShimAStr*)obj)->c_str(); *pnLength = (int)((const ShimAStr*)obj)->size(); break;
	default:
	{
		const wchar* q = ((CvWStringBuffer*)obj)->getCString();
		*ppChars = q;
		*pnLength = q ? (int)wcslen(q) : 0;
	}
	}
}

static void __cdecl sinkW(void* ctx, const void* p, int n) { ((ShimWStr*)ctx)->assign((const wchar*)p, n); }
static void __cdecl sinkA(void* ctx, const void* p, int n) { ((ShimAStr*)ctx)->assign((const char*)p, n); }
static void __cdecl sinkB(void* ctx, const void* p, int n)
{
	ShimWStr t((const wchar*)p, n);
	((CvWStringBuffer*)ctx)->assign(t.c_str());
}

extern "C" ShimStrSinkFn shimStrSinkFn(int kind)
{
	return kind == 0 ? &sinkW : (kind == 1 ? &sinkA : &sinkB);
}

struct ShimRing
{
	ShimWStr w[16];
	ShimAStr a[16];
	unsigned next;
	ShimRing() : next(0) {}
};

extern "C" void* shimStrRing(int kind, int site)
{
	static std::map<int, ShimRing*> s_rings;
	ShimRing*& r = s_rings[site];
	if (r == NULL)
	{
		r = new ShimRing;
	}
	unsigned k = (r->next++) & 15;
	return kind == 0 ? (void*)&r->w[k] : (void*)&r->a[k];
}

extern "C" void shimStrConstruct(int kind, void* mem)
{
	if (kind == 0)
	{
		new (mem) ShimWStr();
	}
	else
	{
		new (mem) ShimAStr();
	}
}
