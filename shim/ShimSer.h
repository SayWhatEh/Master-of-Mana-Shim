// Phase 4.2 part 1b: containers and value records cross the shim/core boundary as a flat byte image.
//
// Compiled into BOTH DLLs, each with its own compiler and its own std library. Each side writes its own
// objects into a buffer and builds its own objects from one; neither side ever touches the other side's
// std::vector/std::list/std::map or string, and nothing allocated by one heap is freed by the other.
// The image never leaves the process and both sides come from one build (momcore_apiSig), so it carries
// no version, and plain scalars are copied bitwise (same sizes on both compilers: x86, /Zc:wchar_t-).
//
// Hooks the including file may define before including this header:
//   SHIM_SER_UNIT_TO_CORE(p), SHIM_SER_UNIT_TO_EXE(p)   translate a CvUnit* (shim side only)
//   SHIM_SER_THM_LINK                                   remember mirror message -> core message (shim side)
#ifndef SHIM_SER_H
#define SHIM_SER_H

#include <vector>
#include <list>
#include <map>
#include <string>
#include <string.h>
#include "ShimCoreAbi.h"

#ifndef SHIM_SER_UNIT_TO_CORE
#define SHIM_SER_UNIT_TO_CORE(p) (p)
#endif
#ifndef SHIM_SER_UNIT_TO_EXE
#define SHIM_SER_UNIT_TO_EXE(p) (p)
#endif

struct ShimSerW
{
	std::vector<char> b;
	void raw(const void* p, int n) { if (n > 0) b.insert(b.end(), (const char*)p, (const char*)p + n); }
	void i(int v) { raw(&v, 4); }
};

struct ShimSerR
{
	const char* p;
	const char* e;
	ShimSerR(const void* d, int n) : p((const char*)d), e((const char*)d + (n > 0 ? n : 0)) {}
	void raw(void* d, int n)
	{
		// Both sides come from one build, so an overrun means a codec bug: stop reading, leave zeros.
		if (n <= 0) return;
		if (p + n > e) { memset(d, 0, n); p = e; return; }
		memcpy(d, p, n);
		p += n;
	}
	int i() { int v; raw(&v, 4); return v; }
};

// ---- codecs. Default: bitwise (ints, floats, enums, bools, raw pointers, NiColor/NiColorA/NiPoint2).
// tools/gen_shim.py (ser_leaf_check) refuses any other type that would fall through to it. ----
template <class T> struct ShimSerT
{
	static void put(ShimSerW& w, const T& v) { w.raw(&v, sizeof(T)); }
	static void get(ShimSerR& r, T& v) { r.raw(&v, sizeof(T)); }
	static T make() { T v; memset(&v, 0, sizeof(T)); return v; }   // a value to decode into
	static void placed(T*) {}       // the decoded value now sits at its final address in a container
	static void unplaced(T*) {}     // ... and is about to be destroyed
	static void release(T&) {}      // the core frees what it allocated for the caller (CvStatBase*)
};

template <class C> struct ShimSerStr   // CvString / CvWString / std::basic_string
{
	static void put(ShimSerW& w, const C& v)
	{
		w.i((int)v.size());
		w.raw(v.c_str(), (int)(v.size() * sizeof(typename C::value_type)));
	}
	static void get(ShimSerR& r, C& v)
	{
		int n = r.i();
		v.erase();
		if (n > 0 && r.p + n * (int)sizeof(typename C::value_type) <= r.e)
		{
			v.assign((const typename C::value_type*)r.p, n);
			r.p += n * sizeof(typename C::value_type);
		}
	}
};
template <> struct ShimSerT<CvString> : ShimSerStr<CvString>
{
	static CvString make() { return CvString(); }
	static void placed(CvString*) {}
	static void unplaced(CvString*) {}
	static void release(CvString&) {}
};
template <> struct ShimSerT<CvWString> : ShimSerStr<CvWString>
{
	static CvWString make() { return CvWString(); }
	static void placed(CvWString*) {}
	static void unplaced(CvWString*) {}
	static void release(CvWString&) {}
};

template <class Ch, class Tr, class Al> struct ShimSerT< std::basic_string<Ch, Tr, Al> > : ShimSerStr< std::basic_string<Ch, Tr, Al> >
{
	typedef std::basic_string<Ch, Tr, Al> T;
	static T make() { return T(); }
	static void placed(T*) {}
	static void unplaced(T*) {}
	static void release(T&) {}
};

template <class A, class B> struct ShimSerT< std::pair<A, B> >
{
	typedef std::pair<A, B> T;
	static void put(ShimSerW& w, const T& v) { ShimSerT<A>::put(w, v.first); ShimSerT<B>::put(w, v.second); }
	static void get(ShimSerR& r, T& v) { ShimSerT<A>::get(r, v.first); ShimSerT<B>::get(r, v.second); }
	static T make() { return T(ShimSerT<A>::make(), ShimSerT<B>::make()); }
	static void placed(T*) {}
	static void unplaced(T*) {}
	static void release(T&) {}
};

// Sequences: count, then the elements. Decoding replaces the whole content.
template <class C> struct ShimSerSeq
{
	typedef typename C::value_type E;
	static void put(ShimSerW& w, const C& v)
	{
		w.i((int)v.size());
		for (typename C::const_iterator it = v.begin(); it != v.end(); ++it)
			ShimSerT<E>::put(w, *it);
	}
	static void get(ShimSerR& r, C& v)
	{
		for (typename C::iterator it = v.begin(); it != v.end(); ++it)
			ShimSerT<E>::unplaced(&*it);
		v.clear();
		int n = r.i();
		for (int k = 0; k < n && r.p < r.e; ++k)
		{
			E e = ShimSerT<E>::make();
			ShimSerT<E>::get(r, e);
			v.push_back(e);
			ShimSerT<E>::placed(&v.back());   // final address for a list (the only use: message mirrors)
		}
	}
	static C make() { return C(); }
	static void placed(C*) {}
	static void unplaced(C* p) { for (typename C::iterator it = p->begin(); it != p->end(); ++it) ShimSerT<E>::unplaced(&*it); }
	static void release(C& v) { for (typename C::iterator it = v.begin(); it != v.end(); ++it) ShimSerT<E>::release(*it); }
};
template <class E, class A> struct ShimSerT< std::vector<E, A> > : ShimSerSeq< std::vector<E, A> > {};
template <class E, class A> struct ShimSerT< std::list<E, A> > : ShimSerSeq< std::list<E, A> > {};

template <class K, class V, class P, class A> struct ShimSerT< std::map<K, V, P, A> >
{
	typedef std::map<K, V, P, A> C;
	static void put(ShimSerW& w, const C& v)
	{
		w.i((int)v.size());
		for (typename C::const_iterator it = v.begin(); it != v.end(); ++it)
		{
			ShimSerT<K>::put(w, it->first);
			ShimSerT<V>::put(w, it->second);
		}
	}
	static void get(ShimSerR& r, C& v)
	{
		v.clear();
		int n = r.i();
		for (int k = 0; k < n && r.p < r.e; ++k)
		{
			K key = ShimSerT<K>::make();
			ShimSerT<K>::get(r, key);
			ShimSerT<V>::get(r, v[key]);
		}
	}
	static C make() { return C(); }
	static void placed(C*) {}
	static void unplaced(C*) {}
	static void release(C&) {}
};

// ---- value records (CvStructs.h) ----
#define SHIM_SER_RECORD_TAIL(T) \
	static void placed(T*) {} \
	static void unplaced(T*) {} \
	static void release(T&) {}

template <> struct ShimSerT<CvWBData>
{
	static void put(ShimSerW& w, const CvWBData& v)
	{
		w.i(v.m_iId);
		ShimSerT<CvWString>::put(w, v.m_strHelp);
		ShimSerT<CvString>::put(w, v.m_strButton);
	}
	static void get(ShimSerR& r, CvWBData& v)
	{
		v.m_iId = r.i();
		ShimSerT<CvWString>::get(r, v.m_strHelp);
		ShimSerT<CvString>::get(r, v.m_strButton);
	}
	static CvWBData make() { return CvWBData(0, (const wchar*)L"", ""); }
	SHIM_SER_RECORD_TAIL(CvWBData)
};

template <> struct ShimSerT<CvGlobeLayerData>
{
	static void put(ShimSerW& w, const CvGlobeLayerData& v)
	{
		w.i(v.m_eType);
		ShimSerT<CvString>::put(w, v.m_strName);
		ShimSerT<CvString>::put(w, v.m_strButtonHelpTag);
		ShimSerT<CvString>::put(w, v.m_strButtonStyle);
		w.i(v.m_bGlobeViewRequired);
		w.i(v.m_bShouldCitiesZoom);
		w.i(v.m_iNumOptions);
	}
	static void get(ShimSerR& r, CvGlobeLayerData& v)
	{
		v.m_eType = (GlobeLayerTypes)r.i();
		ShimSerT<CvString>::get(r, v.m_strName);
		ShimSerT<CvString>::get(r, v.m_strButtonHelpTag);
		ShimSerT<CvString>::get(r, v.m_strButtonStyle);
		v.m_bGlobeViewRequired = r.i() != 0;
		v.m_bShouldCitiesZoom = r.i() != 0;
		v.m_iNumOptions = r.i();
	}
	static CvGlobeLayerData make() { return CvGlobeLayerData((GlobeLayerTypes)0); }
	SHIM_SER_RECORD_TAIL(CvGlobeLayerData)
};

template <> struct ShimSerT<CvFlyoutMenuData>
{
	static void put(ShimSerW& w, const CvFlyoutMenuData& v)
	{
		w.i(v.m_eFlyout);
		w.i(v.m_iID);
		w.i(v.m_iX);
		w.i(v.m_iY);
		ShimSerT<CvWString>::put(w, v.m_strTitle);
	}
	static void get(ShimSerR& r, CvFlyoutMenuData& v)
	{
		v.m_eFlyout = (FlyoutTypes)r.i();
		v.m_iID = r.i();
		v.m_iX = r.i();
		v.m_iY = r.i();
		ShimSerT<CvWString>::get(r, v.m_strTitle);
	}
	static CvFlyoutMenuData make() { return CvFlyoutMenuData((FlyoutTypes)0, 0, 0, 0, (const wchar*)L""); }
	SHIM_SER_RECORD_TAIL(CvFlyoutMenuData)
};

template <> struct ShimSerT<CvPlotIndicatorData>
{
	static void put(ShimSerW& w, const CvPlotIndicatorData& v)
	{
		ShimSerT<CvString>::put(w, v.m_strIcon);
		ShimSerT<CvString>::put(w, v.m_strLabel);
		w.raw(&v.m_kColor, sizeof(v.m_kColor));
		ShimSerT<CvWString>::put(w, v.m_strHelpText);
		w.i(v.m_eVisibility);
		w.i(v.m_bFlashing);
		w.raw(&v.m_Target, sizeof(v.m_Target));
		const void* pUnit = SHIM_SER_UNIT_TO_CORE((void*)v.m_pUnit);   // exe -> core (identity in the core)
		w.raw(&pUnit, sizeof(pUnit));
		w.i(v.m_bTestEnemyVisibility);
		w.i(v.m_bVisibleOnlyIfSelected);
		w.i(v.m_bPersistentRotation);
	}
	static void get(ShimSerR& r, CvPlotIndicatorData& v)
	{
		ShimSerT<CvString>::get(r, v.m_strIcon);
		ShimSerT<CvString>::get(r, v.m_strLabel);
		r.raw(&v.m_kColor, sizeof(v.m_kColor));
		ShimSerT<CvWString>::get(r, v.m_strHelpText);
		v.m_eVisibility = (PlotIndicatorVisibilityFlags)r.i();
		v.m_bFlashing = r.i() != 0;
		r.raw(&v.m_Target, sizeof(v.m_Target));
		void* pUnit;
		r.raw(&pUnit, sizeof(pUnit));
		v.m_pUnit = (const CvUnit*)SHIM_SER_UNIT_TO_EXE(pUnit);           // core -> exe (identity in the core)
		v.m_bTestEnemyVisibility = r.i() != 0;
		v.m_bVisibleOnlyIfSelected = r.i() != 0;
		v.m_bPersistentRotation = r.i() != 0;
	}
	static CvPlotIndicatorData make() { return CvPlotIndicatorData(); }
	SHIM_SER_RECORD_TAIL(CvPlotIndicatorData)
};

// CvTalkingHeadMessage: private fields, so through its own getters and setters. The address of the source
// object goes along: a mirror the shim builds of the core's message list (CvPlayer::getGameMessages) knows
// which core message each of its elements stands for, so the exe's setShown() & co. reach the core too.
template <> struct ShimSerT<CvTalkingHeadMessage>
{
	typedef CvTalkingHeadMessage T;
	static const void*& lastSource() { static const void* s = 0; return s; }
	static void put(ShimSerW& w, const T& v)
	{
		const void* src = &v;
		w.raw(&src, sizeof(src));
		const wchar* d = v.getDescription();
		CvWString desc(d ? d : (const wchar*)L"");
		ShimSerT<CvWString>::put(w, desc);
		ShimSerT<CvString>::put(w, v.getSound());
		ShimSerT<CvString>::put(w, v.getIcon());
		w.i(v.getLength());
		w.i(v.getFlashColor());
		w.i(v.getX());
		w.i(v.getY());
		w.i(v.getOffScreenArrows());
		w.i(v.getOnScreenArrows());
		w.i(v.getTurn());
		w.i(v.getMessageType());
		w.i(v.getFromPlayer());
		w.i(v.getTarget());
		w.i(v.getShown());
	}
	static void get(ShimSerR& r, T& v)
	{
		const void* src;
		r.raw(&src, sizeof(src));
		lastSource() = src;
		CvWString desc;
		ShimSerT<CvWString>::get(r, desc);
		v.setDescription(desc);
		CvString s;
		ShimSerT<CvString>::get(r, s);
		v.setSound(s.c_str());
		ShimSerT<CvString>::get(r, s);
		v.setIcon(s.c_str());
		v.setLength(r.i());
		v.setFlashColor((ColorTypes)r.i());
		v.setX(r.i());
		v.setY(r.i());
		v.setOffScreenArrows(r.i() != 0);
		v.setOnScreenArrows(r.i() != 0);
		v.setTurn(r.i());
		v.setMessageType((InterfaceMessageTypes)r.i());
		v.setFromPlayer((PlayerTypes)r.i());
		v.setTarget((ChatTargetTypes)r.i());
		v.setShown(r.i() != 0);
	}
	static T make() { return T(); }
	static void placed(T*);     // right after get(): pairs the element with lastSource() (shim side)
	static void unplaced(T*);
	static void release(T&) {}
};
#ifndef SHIM_SER_THM_LINK
inline void ShimSerT<CvTalkingHeadMessage>::placed(CvTalkingHeadMessage*) {}
inline void ShimSerT<CvTalkingHeadMessage>::unplaced(CvTalkingHeadMessage*) {}
#endif

// ---- CvStatBase* (CvEventReporter statistics): the callee allocates, the caller owns and deletes. ----
template <> struct ShimSerT<CvStatBase*>
{
	static void put(ShimSerW& w, CvStatBase* const& v)
	{
		if (v == NULL) { w.i(-1); return; }
		if (CvStatInt* p = dynamic_cast<CvStatInt*>(v)) { w.i(0); ShimSerT<CvString>::put(w, p->m_strKey); w.i(p->m_iValue); }
		else if (CvStatFloat* p = dynamic_cast<CvStatFloat*>(v)) { w.i(1); ShimSerT<CvString>::put(w, p->m_strKey); w.raw(&p->m_fValue, 4); }
		else if (CvStatString* p = dynamic_cast<CvStatString*>(v)) { w.i(2); ShimSerT<CvString>::put(w, p->m_strKey); ShimSerT<CvString>::put(w, p->m_strValue); }
		else { w.i(3); ShimSerT<CvString>::put(w, v->m_strKey); }
	}
	static void get(ShimSerR& r, CvStatBase*& v)
	{
		int tag = r.i();
		v = NULL;
		if (tag < 0) return;
		CvString key;
		ShimSerT<CvString>::get(r, key);
		switch (tag)
		{
		case 0: { int i = r.i(); v = new CvStatInt(key.c_str(), i); break; }
		case 1: { float f; r.raw(&f, 4); v = new CvStatFloat(key.c_str(), f); break; }
		case 2: { CvString s; ShimSerT<CvString>::get(r, s); v = new CvStatString(key.c_str(), s.c_str()); break; }
		default: v = new CvStatBase(key.c_str());
		}
	}
	static CvStatBase* make() { return NULL; }
	static void placed(CvStatBase**) {}
	static void unplaced(CvStatBase**) {}
	static void release(CvStatBase*& v) { delete v; v = NULL; }
};

// ---- the core's VC7.1-layout replicas (Dev Source/ExeLayout.h, EXE_LAYOUT 1) ----
#if defined(EXE_LAYOUT) && EXE_LAYOUT
template <class E> struct ShimSerT< ExeVector<E> > : ShimSerSeq< ExeVector<E> > {};
template <class E, class Cv> struct ShimSerT< ExeBasicString<E, Cv> > : ShimSerStr< ExeBasicString<E, Cv> >
{
	typedef ExeBasicString<E, Cv> T;
	static T make() { return T(); }
	static void placed(T*) {}
	static void unplaced(T*) {}
	static void release(T&) {}
};
#endif

// ---- entry helpers ----
template <class C> inline void shimSerDecode(const void* p, int n, C& c)
{
	ShimSerR r(p, n);
	ShimSerT<C>::get(r, c);
}
template <class C> inline void shimSerSend(const C& c, const ShimStrSink& s)
{
	ShimSerW w;
	ShimSerT<C>::put(w, c);
	s.fn(s.ctx, w.b.empty() ? (const void*)"" : (const void*)&w.b[0], (int)w.b.size());
}
template <class C> inline void shimSerRelease(C& c) { ShimSerT<C>::release(c); }
// A container returned by reference or pointer (the declared type may differ from the generator's view).
template <class C> inline void shimSerSendPtr(const C* r, const ShimStrSink& s)
{
	if (r == NULL) s.fn(s.ctx, NULL, -1); else shimSerSend(*r, s);
}

#endif
