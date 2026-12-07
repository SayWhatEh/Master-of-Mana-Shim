// MSVC 2022 side: the replicas, as the modern core will compile them, against VC7.1 code in vc71ops.dll.
#include <stdio.h>
#include <string.h>
#include <string>
#include <windows.h>
typedef unsigned short wchar;
class CvWString : public std::basic_string<wchar> { public: CvWString() {} CvWString(const wchar* s) { if (s) assign(s); } };
class CvString : public std::string { public: CvString() {} CvString(const char* s) { if (s) assign(s); } };
#define EXE_LAYOUT_NO_STREAMS
#include "ExeLayout.h"            // EXE_LAYOUT defaults to 1 for this compiler
#include "ExeLayout.cpp.inc"
#pragma comment(lib, "vc71ops.lib")
#define I extern "C" __declspec(dllimport)
I int w_eq(void*, const wchar*); I int w_size(void*); I void w_assign(void*, const wchar*); I void w_append(void*, const wchar*);
I void w_construct(void*, const wchar*); I void w_destroy(void*); I int a_eq(void*, const char*); I void a_assign(void*, const char*);
I void a_construct(void*, const char*); I void a_destroy(void*); I int vi_size(void*); I int vi_at(void*, int); I void vi_push(void*, int);
I void vi_destroy(void*); I void vw_construct(void*); I void vw_push(void*, const wchar*); I int vw_eq(void*, int, const wchar*);
I int vw_size(void*); I void vw_destroy(void*); I int sizes(int);

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++g_fail; } } while (0)
template <class E> static void fill(E* b, int n, int seed) { for (int i = 0; i < n; ++i) b[i] = (E)('a' + (i + seed) % 26); b[n] = 0; }

int main()
{
	// The replicas' memory must be what VC7.1's std::allocator in vc71ops.dll frees: msvcr71's operator new/delete.
	// (In the game the core's operator new hands out the exe's memory manager, as in the original core.)
	HMODULE hCrt = GetModuleHandleA("msvcr71.dll");
	CHECK(hCrt != 0);
	exeHeapSetFns((void* (__cdecl*)(unsigned int))GetProcAddress(hCrt, "??2@YAPAXI@Z"),
		(void (__cdecl*)(void*))GetProcAddress(hCrt, "??3@YAXPAX@Z"));
	CHECK(sizeof(ExeWString) == (size_t)sizes(0) && sizeof(ExeString) == (size_t)sizes(1));
	CHECK(sizeof(ExeVector<int>) == (size_t)sizes(2) && sizeof(ExeVector<ExeWString>) == (size_t)sizes(3));
	wchar b[64], c[64];
	char ab[64];
	for (int n = 0; n < 40; ++n)
	{
		fill(b, n, n);
		{ ExeWString* x = new ExeWString(b); CHECK(w_eq(x, b) && w_size(x) == n);
		  for (int m = 0; m < 40; m += 3) { fill(c, m, m + 1); w_assign(x, c); CHECK(x->size() == (unsigned)m && *x == c);
		    x->assign(b, n); CHECK(w_eq(x, b)); w_append(x, c); CHECK(x->size() == (unsigned)(n + m)); }
		  w_destroy(x); ::operator delete(x); }
		{ void* raw = ::operator new(sizeof(ExeWString)); w_construct(raw, b); ExeWString* x = (ExeWString*)raw;
		  CHECK(*x == b); for (int m = 0; m < 40; m += 5) { fill(c, m, 2 * m); *x = c; CHECK(w_eq(x, c)); *x += b; CHECK(w_size(x) == n + m); }
		  x->~ExeWString(); ::operator delete(raw); }
		fill(ab, n, n);
		{ ExeString* x = new ExeString(ab); CHECK(a_eq(x, ab)); a_assign(x, "a fairly long string, longer than sixteen"); CHECK(*x == "a fairly long string, longer than sixteen");
		  a_destroy(x); ::operator delete(x); }
	}
	for (int n = 0; n < 50; ++n)
	{
		ExeVector<int>* v = new ExeVector<int>;
		for (int i = 0; i < n; ++i) v->push_back(i * 7);
		CHECK(vi_size(v) == n); for (int i = 0; i < n; ++i) CHECK(vi_at(v, i) == i * 7);
		vi_push(v, -1); vi_push(v, -2); CHECK(v->size() == (unsigned)n + 2 && v->back() == -2);
		vi_destroy(v); ::operator delete(v);
	}
	for (int n = 0; n < 30; ++n)
	{
		void* raw = ::operator new(sizeof(ExeVector<ExeWString>));
		vw_construct(raw); ExeVector<ExeWString>* x = (ExeVector<ExeWString>*)raw;
		for (int i = 0; i < n; ++i) { fill(b, i, n); vw_push(raw, b); }
		for (int i = 0; i < n; ++i) { fill(b, i, n); CHECK((*x)[i] == b); }
		for (int i = 0; i < n; ++i) { fill(b, 2 * i, i); x->push_back(ExeWString(b)); }
		CHECK(vw_size(raw) == 2 * n); for (int i = 0; i < n; ++i) { fill(b, 2 * i, i); CHECK(vw_eq(raw, n + i, b)); }
		vw_destroy(raw); ::operator delete(raw);
	}
	printf(g_fail ? "exelayout_check (MSVC 2022 replicas vs VC7.1 std): %d FAILED\n" : "exelayout_check (MSVC 2022 replicas vs VC7.1 std): all passed\n", g_fail);
	return g_fail != 0;
}
