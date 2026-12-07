// Checks the ExeLayout replicas against the real VC7.1 std library (tools/exelayout_check.sh).
#include <string>
#include <vector>
#include <stdio.h>
typedef unsigned short wchar;
class CvWString : public std::basic_string<wchar> { public: CvWString() {} CvWString(const wchar* s) { if (s) assign(s); } };
class CvString : public std::string { public: CvString() {} CvString(const char* s) { if (s) assign(s); } };
#define EXE_LAYOUT 1
#define EXE_LAYOUT_NO_STREAMS
#include "ExeLayout.h"
#include "ExeLayout.cpp.inc"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

template <class E> static void fill(E* b, int n, int seed) { for (int i = 0; i < n; ++i) b[i] = (E)('a' + (i + seed) % 26); b[n] = 0; }

template <class E, class Cv> static void strings()
{
	typedef ExeBasicString<E, Cv> X;
	typedef std::basic_string<E> S;
	CHECK(sizeof(X) == sizeof(S));
	E b[64], c[64];
	for (int n = 0; n < 40; ++n)
	{
		fill(b, n, n);
		// replica built -> read and changed by VC7.1 code
		{
			char raw[sizeof(X)];
			X* x = new (raw) X(b);
			S* s = (S*)raw;
			CHECK(s->size() == (size_t)n && s->compare(b) == 0 && s->c_str()[n] == 0);
			for (int m = 0; m < 40; m += 3)
			{
				fill(c, m, m + 1);
				s->assign(c);                     // VC7.1 frees/reuses our buffer
				CHECK(x->size() == (unsigned)m && memcmp(x->c_str(), c, (m + 1) * sizeof(E)) == 0);
				x->assign(b, n);                  // and we take it back
				CHECK(s->size() == (size_t)n && s->compare(b) == 0);
				s->append(c);
				CHECK(x->size() == (unsigned)(n + m));
				x->clear();
			}
			s->~S();                              // VC7.1 destroys what we built
		}
		// VC7.1 built -> read and changed through the replica
		{
			char raw[sizeof(S)];
			S* s = new (raw) S(b);
			X* x = (X*)raw;
			CHECK(x->size() == (unsigned)n && memcmp(x->c_str(), b, (n + 1) * sizeof(E)) == 0);
			for (int m = 0; m < 40; m += 5)
			{
				fill(c, m, 2 * m);
				*x = c;
				CHECK(s->size() == (size_t)m && s->compare(c) == 0);
				*x += b;
				CHECK(s->size() == (size_t)(m + n));
				s->assign(b);
				CHECK(*x == b);
			}
			x->~X();                              // we destroy what VC7.1 built
		}
	}
}

static void vectors()
{
	typedef ExeVector<int> X;
	typedef std::vector<int> S;
	CHECK(sizeof(X) == sizeof(S));
	for (int n = 0; n < 50; ++n)
	{
		char raw[sizeof(X)];
		X* x = new (raw) X;
		S* s = (S*)raw;
		for (int i = 0; i < n; ++i) x->push_back(i * 7);
		CHECK(s->size() == (size_t)n);
		for (int i = 0; i < n; ++i) CHECK((*s)[i] == i * 7);
		s->push_back(-1); s->push_back(-2);          // VC7.1 reallocates our storage
		CHECK(x->size() == (unsigned)n + 2 && x->back() == -2);
		x->resize(3 * n + 1, 5);
		CHECK(s->size() == (size_t)(3 * n + 1) && (n == 0 || s->back() == 5));
		s->~S();
	}
	// vector of strings: element layout and moves
	typedef ExeVector<ExeWString> XW;
	typedef std::vector< std::basic_string<wchar> > SW;
	CHECK(sizeof(XW) == sizeof(SW));
	wchar b[64];
	for (int n = 0; n < 30; ++n)
	{
		char raw[sizeof(SW)];
		SW* s = new (raw) SW;
		XW* x = (XW*)raw;
		for (int i = 0; i < n; ++i) { fill(b, i, n); s->push_back(b); }
		for (int i = 0; i < n; ++i) { fill(b, i, n); CHECK((*x)[i] == b); }
		for (int i = 0; i < n; ++i) { fill(b, 2 * i, i); x->push_back(ExeWString(b)); }   // grows: moves VC7.1 strings bytewise
		CHECK(s->size() == (size_t)(2 * n));
		for (int i = 0; i < n; ++i) { fill(b, 2 * i, i); CHECK((*s)[n + i].compare(b) == 0); }
		x->~XW();
	}
}

int main()
{
	strings<char, CvString>();
	strings<wchar, CvWString>();
	vectors();
	printf(g_fail ? "exelayout_check: %d FAILED\n" : "exelayout_check: all passed\n", g_fail);
	return g_fail != 0;
}
