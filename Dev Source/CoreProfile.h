#pragma once
// Phase 5 profiler (oracle builds only, ORACLE_LOG): wall-clock time per named scope, with calls, inclusive and
// exclusive (minus timed scopes inside it) time. Written per turn to Oracle\profile.log by oracleLogTurn.
// Reads the clock only; it never touches game state, so oracle runs stay identical. Names are registered under a
// lock (any thread); only the main game thread is timed.
//
//   CORE_PROF("CvCityAI::AI_chooseProduction");           a fixed name
//   CORE_PROF_DYN(szName);                                 a name built at run time (looked up each call)
#ifndef COREPROFILE_H
#define COREPROFILE_H

#ifdef ORACLE_LOG

int coreProfSlot(const char* szName);           // the slot for a name (same name, same slot)
int coreProfSlot2(const char* szA, const char* szB);   // the slot for "A.B", e.g. a Python module and function
bool coreProfEnter(int iSlot, __int64* piStart, __int64* piChildren);
void coreProfLeave(int iSlot, __int64 iStart, __int64 iChildren);
void coreProfWriteTurn(int iTurn);              // oracleLogTurn: write this turn's numbers and reset
void coreProfSetMainThread();                   // CvGame::update: only this thread is timed

struct CoreProfScope
{
	int m_iSlot;
	__int64 m_iStart;
	__int64 m_iChildren;
	// coreProfEnter returns false on other threads (the exe loads data on a second thread at startup) and before
	// the game runs; such scopes record nothing.
	explicit CoreProfScope(int iSlot) : m_iSlot(coreProfEnter(iSlot, &m_iStart, &m_iChildren) ? iSlot : -1) {}
	~CoreProfScope() { if (m_iSlot >= 0) coreProfLeave(m_iSlot, m_iStart, m_iChildren); }
};

// Unit path searches by caller (CvSelectionGroup::generatePath): calls, reused, found and time per return address,
// written per turn as "caller <rva> calls reuse found ms" lines (symbolize with MoMCore.map).
struct CorePathCallerScope
{
	void* m_pCaller;
	bool m_bReuse;
	bool m_bFound;
	__int64 m_iStart;
	CorePathCallerScope(void* pCaller, bool bReuse);
	~CorePathCallerScope();
};

#define CORE_PROF_CAT2(a, b) a##b
#define CORE_PROF_CAT(a, b) CORE_PROF_CAT2(a, b)
#define CORE_PROF(name) \
	static const int CORE_PROF_CAT(s_iProfSlot, __LINE__) = coreProfSlot(name); \
	CoreProfScope CORE_PROF_CAT(profScope, __LINE__)(CORE_PROF_CAT(s_iProfSlot, __LINE__))
#define CORE_PROF_DYN(name) CoreProfScope CORE_PROF_CAT(profScope, __LINE__)(coreProfSlot(name))
#define CORE_PROF_PY(module, fn) CoreProfScope CORE_PROF_CAT(profScopePy, __LINE__)(coreProfSlot2(module, fn))

#else

#define CORE_PROF(name)
#define CORE_PROF_DYN(name)
#define CORE_PROF_PY(module, fn)

#endif

#endif
