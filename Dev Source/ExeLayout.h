// Phase 4.2 part 2: fields the exe can see keep the exe's (VC7.1) layout, whatever compiler builds the core.
//
// The exe allocates some core classes itself (CvPopupInfo, PopupReturn, CvGameText, ...) and reads fields of
// others through inline header code (CvInitCore, CvArtFileMgr, ...). Their std::basic_string / std::vector
// members must therefore look like VC7.1's: 28-byte strings, 16-byte vectors, and memory from the exe's heap
// (the same allocator the original core's std::allocator used), because the exe may free or grow what it finds.
//
// Field types (docs/FINDINGS.md "Phase 4.2 part 2"):
//   ExeString, ExeWString   instead of CvString, CvWString
//   EXE_VECTOR(T)           instead of std::vector<T>
//
// EXE_LAYOUT 0 (default with VC7.1): these ARE CvString / CvWString / std::vector<T>, so nothing changes.
// EXE_LAYOUT 1 (forced for any newer compiler; selectable with VC7.1 to test the replicas against the real
// VC7.1 std library): replicas with VC7.1's exact layout, allocating through msvcr71.
#ifndef EXE_LAYOUT_H
#define EXE_LAYOUT_H

#ifndef EXE_LAYOUT
#if defined(_MSC_VER) && _MSC_VER > 1310
#define EXE_LAYOUT 1
#else
#define EXE_LAYOUT 0
#endif
#endif

// The exe's C runtime (msvcr71) for memory that may cross: see ExeLayout.cpp. Used in every build.
void* exeCrtMalloc(size_t n);
void exeCrtFree(void* p);
char* exeCrtStrdup(const char* s);

typedef std::pair<int, int> ExePairII;   // for EXE_VECTOR (a macro argument cannot hold the comma)

#if !EXE_LAYOUT

typedef CvString ExeString;
typedef CvWString ExeWString;
#define EXE_VECTOR(T) std::vector< T >
#define EXE_STR_RET(T) const T&     // getters of such fields keep returning references
// exeOut(x): x for an API that fills a std::string&/std::wstring& (XML loader, streams). Identity here.
template <class T> inline T& exeOut(T& x) { return x; }
// exeOutVec(v).ref(): v for an API that fills a std::vector<T>& (the XML loader's LoadGlobalClassInfo).
template <class V> struct ExeVecRef { V& v; explicit ExeVecRef(V& x) : v(x) {} V& ref() { return v; } };
template <class V> inline ExeVecRef<V> exeOutVec(V& v) { return ExeVecRef<V>(v); }
// exeStrVec(v): a std::vector<CvString> for an API taking one. Identity here.
inline const std::vector<CvString>& exeStrVec(const std::vector<CvString>& v) { return v; }
// String arrays in save streams (CvInitCore's per-player names).
inline void exeReadStrings(FDataStreamBase* s, int n, CvWString* a) { s->ReadString(n, a); }
inline void exeReadStrings(FDataStreamBase* s, int n, CvString* a) { s->ReadString(n, a); }
inline void exeWriteStrings(FDataStreamBase* s, int n, CvWString* a) { s->WriteString(n, a); }
inline void exeWriteStrings(FDataStreamBase* s, int n, CvString* a) { s->WriteString(n, a); }
inline const CvString& exeStr(const ExeString& s) { return s; }
inline const CvWString& exeStr(const ExeWString& s) { return s; }
inline void exeReadString(FDataStreamBase& s, ExeWString& x) { s.ReadString(x); }
inline void exeReadString(FDataStreamBase& s, ExeString& x) { s.ReadString(x); }
inline void exeWriteString(FDataStreamBase& s, const ExeWString& x) { s.WriteString(x); }
inline void exeWriteString(FDataStreamBase& s, const ExeString& x) { s.WriteString(x); }

#else

#include <string.h>
#include <wchar.h>
#include <new>
#include <vector>
#include <string>

// Memory of the replicas: the core's operator new/delete, like VC7.1's std::allocator in the original core
// (ExeLayout.cpp). exeHeapSetFns redirects it (tools/exelayout_check: VC7.1 code in another DLL frees it there).
void* exeHeapAlloc(unsigned int nBytes);
void exeHeapFree(void* p);
void exeHeapSetFns(void* (__cdecl* pfnNew)(unsigned int), void (__cdecl* pfnDelete)(void*));

// VC7.1 std::basic_string<E> (Dinkumware): { allocator (1 byte, padded to 4), union { E _Buf[16 / sizeof(E)]; E* _Ptr; },
// size_t _Mysize, size_t _Myres }. The characters live in _Buf while _Myres < 16 / sizeof(E), else in _Ptr.
// _Myres is the capacity without the terminating zero.
template <class E, class Cv> class ExeBasicString
{
public:
	typedef E value_type;
	typedef unsigned int size_type;
	enum { BUF = 16 / sizeof(E) };

	ExeBasicString() { init(); }
	ExeBasicString(const E* s) { init(); assign(s); }
	ExeBasicString(const E* s, size_type n) { init(); assign(s, n); }
	ExeBasicString(const Cv& s) { init(); assign(s.c_str(), (size_type)s.size()); }
	ExeBasicString(const ExeBasicString& o) { init(); assign(o.c_str(), o.size()); }
	~ExeBasicString() { tidy(); }

	ExeBasicString& operator=(const ExeBasicString& o) { if (&o != this) assign(o.c_str(), o.size()); return *this; }
	ExeBasicString& operator=(const Cv& s) { return assign(s.c_str(), (size_type)s.size()); }
	ExeBasicString& operator=(const E* s) { if (s) assign(s); else clear(); return *this; }

	ExeBasicString& assign(const E* s) { return assign(s, (size_type)len(s)); }
	ExeBasicString& assign(const E* s, size_type n)
	{
		if (n > m_res)
		{
			// s may point into our own buffer: build the new one first
			E* p = (E*)exeHeapAlloc((n + 1) * sizeof(E));
			memcpy(p, s, n * sizeof(E));
			tidy();
			m_bx.ptr = p;
			m_res = n;
		}
		else
		{
			memmove(data(), s, n * sizeof(E));
		}
		m_size = n;
		data()[n] = 0;
		return *this;
	}
	ExeBasicString& append(const E* s, size_type n)
	{
		if (m_size + n > m_res)
		{
			size_type nRes = m_size + n;
			if (nRes < m_res + m_res / 2) nRes = m_res + m_res / 2;
			E* p = (E*)exeHeapAlloc((nRes + 1) * sizeof(E));
			memcpy(p, data(), m_size * sizeof(E));
			memcpy(p + m_size, s, n * sizeof(E));
			size_type nSize = m_size + n;
			tidy();
			m_bx.ptr = p;
			m_res = nRes;
			m_size = nSize;
		}
		else
		{
			memmove(data() + m_size, s, n * sizeof(E));
			m_size += n;
		}
		data()[m_size] = 0;
		return *this;
	}
	ExeBasicString& operator+=(const E* s) { return append(s, (size_type)len(s)); }
	ExeBasicString& operator+=(const Cv& s) { return append(s.c_str(), (size_type)s.size()); }
	ExeBasicString& operator+=(E c) { return append(&c, 1); }

	void clear() { m_size = 0; data()[0] = 0; }
	void erase() { clear(); }
	const E* c_str() const { return m_res < BUF ? m_bx.buf : m_bx.ptr; }
	const E* GetCString() const { return c_str(); }
	const E* data() const { return c_str(); }
	size_type size() const { return m_size; }
	size_type length() const { return m_size; }
	int GetLength() const { return (int)m_size; }
	bool empty() const { return m_size == 0; }
	bool IsEmpty() const { return m_size == 0; }
	E operator[](int i) const { return c_str()[i]; }
	E operator[](size_type i) const { return c_str()[i]; }

	operator const E*() const { return c_str(); }
	Cv str() const { Cv s; s.assign(c_str(), m_size); return s; }   // a CvString/CvWString copy
	operator Cv() const { return str(); }

	bool operator==(const E* s) const { size_type n = (size_type)len(s); return n == m_size && memcmp(c_str(), s, n * sizeof(E)) == 0; }
	bool operator==(const Cv& s) const { return s.size() == m_size && memcmp(c_str(), s.c_str(), m_size * sizeof(E)) == 0; }
	bool operator==(const ExeBasicString& s) const { return s.m_size == m_size && memcmp(c_str(), s.c_str(), m_size * sizeof(E)) == 0; }
	bool operator!=(const E* s) const { return !(*this == s); }
	bool operator!=(const Cv& s) const { return !(*this == s); }
	bool operator!=(const ExeBasicString& s) const { return !(*this == s); }

private:
	E* data() { return m_res < BUF ? m_bx.buf : m_bx.ptr; }
	static size_t len(const E* s) { size_t n = 0; if (s) while (s[n]) ++n; return n; }
	void init() { m_res = BUF - 1; m_size = 0; m_bx.buf[0] = 0; }
	void tidy() { if (m_res >= BUF) exeHeapFree(m_bx.ptr); init(); }

	unsigned char m_al[4];   // the allocator (empty) and its padding
	union { E buf[BUF]; E* ptr; } m_bx;
	size_type m_size;
	size_type m_res;
};

typedef ExeBasicString<char, CvString> ExeString;
typedef ExeBasicString<wchar, CvWString> ExeWString;
inline CvString exeStr(const ExeString& s) { return s.str(); }
inline CvWString exeStr(const ExeWString& s) { return s.str(); }
// exeOut(x): hand an API that fills a std::string&/std::wstring& (XML loader, streams) a temporary CvString/
// CvWString; it is copied into x at the end of the full expression. Any other type: x itself.
template <class X, class S> class ExeOutTmp
{
public:
	explicit ExeOutTmp(X& x) : m_x(x), m_t(x.str()) {}
	~ExeOutTmp() { m_x = m_t; }
	operator S&() { return m_t; }
private:
	X& m_x;
	S m_t;
};
inline ExeOutTmp<ExeString, CvString> exeOut(ExeString& x) { return ExeOutTmp<ExeString, CvString>(x); }
inline ExeOutTmp<ExeWString, CvWString> exeOut(ExeWString& x) { return ExeOutTmp<ExeWString, CvWString>(x); }
template <class T> inline T& exeOut(T& x) { return x; }
template <class T> inline const T& exeStr(const T& x) { return x; }

#ifndef EXE_LAYOUT_NO_STREAMS   // (tools/exelayout_check has no FDataStreamBase)
template <class X, class S> inline void exeReadStringsT(FDataStreamBase* s, int n, X* a)
{
	std::vector<S> t(n);
	if (n > 0) s->ReadString(n, &t[0]);
	for (int i = 0; i < n; ++i) a[i] = t[i];
}
template <class X, class S> inline void exeWriteStringsT(FDataStreamBase* s, int n, X* a)
{
	std::vector<S> t(n);
	for (int i = 0; i < n; ++i) t[i] = a[i].str();
	if (n > 0) s->WriteString(n, &t[0]);
}
inline void exeReadStrings(FDataStreamBase* s, int n, ExeWString* a) { exeReadStringsT<ExeWString, std::wstring>(s, n, a); }
inline void exeReadStrings(FDataStreamBase* s, int n, ExeString* a) { exeReadStringsT<ExeString, std::string>(s, n, a); }
inline void exeWriteStrings(FDataStreamBase* s, int n, ExeWString* a) { exeWriteStringsT<ExeWString, std::wstring>(s, n, a); }
inline void exeWriteStrings(FDataStreamBase* s, int n, ExeString* a) { exeWriteStringsT<ExeString, std::string>(s, n, a); }

// Save streams take std strings: go through a copy.
inline void exeReadString(FDataStreamBase& s, ExeWString& x) { CvWString t; s.ReadString(t); x = t; }
inline void exeReadString(FDataStreamBase& s, ExeString& x) { CvString t; s.ReadString(t); x = t; }
inline void exeWriteString(FDataStreamBase& s, const ExeWString& x) { CvWString t = x.str(); s.WriteString(t); }
inline void exeWriteString(FDataStreamBase& s, const ExeString& x) { CvString t = x.str(); s.WriteString(t); }
#endif

// VC7.1 std::vector<T>: { allocator (padded to 4), T* _Myfirst, T* _Mylast, T* _Myend }. Elements are moved by
// copying their bytes: true for every element type used here (scalars, pointers, ExeBasicString, records of those).
template <class T> class ExeVector
{
public:
	typedef T value_type;
	typedef T* iterator;
	typedef const T* const_iterator;
	typedef unsigned int size_type;

	ExeVector() : m_first(0), m_last(0), m_end(0) {}
	ExeVector(const ExeVector& o) : m_first(0), m_last(0), m_end(0) { *this = o; }
	~ExeVector() { clear(); if (m_first) exeHeapFree(m_first); }
	ExeVector& operator=(const ExeVector& o)
	{
		if (&o != this)
		{
			clear();
			reserve(o.size());
			for (const T* p = o.m_first; p != o.m_last; ++p) push_back(*p);
		}
		return *this;
	}

	template <class A> ExeVector& operator=(const std::vector<T, A>& o)
	{
		clear();
		reserve((size_type)o.size());
		for (typename std::vector<T, A>::const_iterator it = o.begin(); it != o.end(); ++it) push_back(*it);
		return *this;
	}
	std::vector<T> vec() const { return std::vector<T>(m_first, m_last); }   // a std::vector copy

	size_type size() const { return (size_type)(m_last - m_first); }
	size_type capacity() const { return (size_type)(m_end - m_first); }
	bool empty() const { return m_first == m_last; }
	T* begin() { return m_first; }
	T* end() { return m_last; }
	const T* begin() const { return m_first; }
	const T* end() const { return m_last; }
	T& operator[](size_type i) { return m_first[i]; }
	const T& operator[](size_type i) const { return m_first[i]; }
	T& at(size_type i) { return m_first[i]; }
	const T& at(size_type i) const { return m_first[i]; }
	T& front() { return *m_first; }
	T& back() { return m_last[-1]; }
	const T& front() const { return *m_first; }
	const T& back() const { return m_last[-1]; }

	void reserve(size_type n)
	{
		if (n <= capacity()) return;
		T* p = (T*)exeHeapAlloc(n * sizeof(T));
		size_type k = size();
		if (k) memcpy((void*)p, (const void*)m_first, k * sizeof(T));   // relocate
		if (m_first) exeHeapFree(m_first);
		m_first = p;
		m_last = p + k;
		m_end = p + n;
	}
	void push_back(const T& v)
	{
		if (m_last == m_end)
		{
			T tmp(v);   // v may be one of our elements
			size_type n = capacity();
			reserve(n < 4 ? 4 : n + n / 2);
			new ((void*)m_last) T(tmp);
		}
		else
		{
			new ((void*)m_last) T(v);
		}
		++m_last;
	}
	void pop_back() { --m_last; m_last->~T(); }
	void clear() { while (m_last != m_first) pop_back(); }
	void resize(size_type n, const T& v = T())
	{
		while (size() > n) pop_back();
		if (n > capacity()) reserve(n);
		while (size() < n) { new ((void*)m_last) T(v); ++m_last; }
	}
	T* erase(T* pos)
	{
		pos->~T();
		memmove((void*)pos, (const void*)(pos + 1), (m_last - pos - 1) * sizeof(T));
		--m_last;
		return pos;
	}
	T* erase(T* b, T* e)
	{
		for (T* p = b; p != e; ++p) p->~T();
		memmove((void*)b, (const void*)e, (m_last - e) * sizeof(T));
		m_last -= (e - b);
		return b;
	}
	void assign(size_type n, const T& v) { clear(); resize(n, v); }
	void assign(const T* b, const T* e)
	{
		if (b >= m_first && b < m_last) { ExeVector t; t.assign(b, e); *this = t; return; }   // from ourselves
		clear();
		reserve((size_type)(e - b));
		for (; b != e; ++b) push_back(*b);
	}

private:
	unsigned char m_al[4];
	T* m_first;
	T* m_last;
	T* m_end;
};
template <class T> class ExeVecOutTmp
{
public:
	explicit ExeVecOutTmp(ExeVector<T>& v) : m_v(v), m_t(v.vec()) {}
	~ExeVecOutTmp() { m_v = m_t; }
	std::vector<T>& ref() { return m_t; }
private:
	ExeVector<T>& m_v;
	std::vector<T> m_t;
};
template <class T> inline ExeVecOutTmp<T> exeOutVec(ExeVector<T>& v) { return ExeVecOutTmp<T>(v); }
inline std::vector<CvString> exeStrVec(const ExeVector<ExeString>& v)
{
	std::vector<CvString> t;
	for (const ExeString* p = v.begin(); p != v.end(); ++p) t.push_back(p->str());
	return t;
}
#define EXE_VECTOR(T) ExeVector< T >
#define EXE_STR_RET(T) T            // getters of such fields return a copy
#endif

#endif
