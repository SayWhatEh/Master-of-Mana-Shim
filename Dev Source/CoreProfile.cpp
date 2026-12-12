// Phase 5 profiler: see CoreProfile.h.
#include "CvGameCoreDLL.h"
#include "CoreProfile.h"

#ifdef ORACLE_LOG
#include "CvGlobals.h"
#include "CvDLLUtilityIFaceBase.h"
#include "CvUnit.h"
#include "CvPlot.h"
#include "CvSelectionGroup.h"
#include "CvPlayerAI.h"
#include "CvGameCoreUtils.h"
#include "CvInfos.h"
#include <stdio.h>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

namespace
{
	struct Slot
	{
		std::string name;
		int calls;
		__int64 incl;
		__int64 excl;
		int depth;   // > 0 while running: recursive entries add to exclusive time only
	};

	std::vector<Slot>& slots() { static std::vector<Slot> v; return v; }
	std::map<std::string, int>& byName() { static std::map<std::string, int> m; return m; }

	// The running scopes' child-time accumulators, innermost last.
	std::vector<__int64*>& stack() { static std::vector<__int64*> v; return v; }

	__int64 now()
	{
		LARGE_INTEGER t;
		QueryPerformanceCounter(&t);
		return t.QuadPart;
	}

	double toMs(__int64 t)
	{
		static double dFreq = 0.0;
		if (dFreq == 0.0)
		{
			LARGE_INTEGER f;
			QueryPerformanceFrequency(&f);
			dFreq = (double)f.QuadPart;
		}
		return (double)t * 1000.0 / dFreq;
	}

	struct Lock
	{
		CRITICAL_SECTION cs;
		Lock() { InitializeCriticalSection(&cs); }
	};
	CRITICAL_SECTION& lock() { static Lock l; return l.cs; }

	volatile DWORD s_dwMainThread = 0;

	bool byIncl(const Slot* a, const Slot* b) { return a->incl > b->incl || (a->incl == b->incl && a->name < b->name); }
}

void coreProfSetMainThread()
{
	s_dwMainThread = GetCurrentThreadId();
}

int coreProfSlot(const char* szName)
{
	EnterCriticalSection(&lock());
	int iSlot;
	std::map<std::string, int>::const_iterator it = byName().find(szName);
	if (it != byName().end())
	{
		iSlot = it->second;
	}
	else
	{
		Slot s = { szName, 0, 0, 0, 0 };
		slots().push_back(s);
		iSlot = (int)slots().size() - 1;
		byName()[szName] = iSlot;
	}
	LeaveCriticalSection(&lock());
	return iSlot;
}

int coreProfSlot2(const char* szA, const char* szB)
{
	// Python calls are keyed by the (module, function) pointers of the call site first, so the common case is one
	// pointer-pair lookup, not a string build.
	// Only the main thread gets here with timing on; other threads are turned away before the cache.
	if (s_dwMainThread == 0 || GetCurrentThreadId() != s_dwMainThread)
	{
		return 0;
	}
	static std::map<std::pair<const void*, const void*>, int> s_cache;
	std::pair<const void*, const void*> key(szA, szB);
	std::map<std::pair<const void*, const void*>, int>::const_iterator it = s_cache.find(key);
	if (it != s_cache.end())
	{
		return it->second;
	}
	std::string name = "py ";
	name += szA ? szA : "?";
	name += ".";
	name += szB ? szB : "?";
	int iSlot = coreProfSlot(name.c_str());
	s_cache[key] = iSlot;
	return iSlot;
}

bool coreProfEnter(int iSlot, __int64* piStart, __int64* piChildren)
{
	if (s_dwMainThread == 0 || GetCurrentThreadId() != s_dwMainThread)
	{
		return false;
	}
	*piChildren = 0;
	slots()[iSlot].depth++;
	stack().push_back(piChildren);
	*piStart = now();
	return true;
}

void coreProfLeave(int iSlot, __int64 iStart, __int64 iChildren)
{
	__int64 iTotal = now() - iStart;
	Slot& s = slots()[iSlot];
	s.calls++;
	s.depth--;
	if (s.depth == 0)
	{
		s.incl += iTotal;   // the outermost entry only, so recursion isn't counted twice
	}
	s.excl += iTotal - iChildren;
	stack().pop_back();
	if (!stack().empty())
	{
		*stack().back() += iTotal;
	}
}

void* g_pPathCaller = NULL;

namespace
{
	struct CallerStats
	{
		int calls, reuse, found;
		__int64 ticks;
	};
	std::map<unsigned int, CallerStats>& callers() { static std::map<unsigned int, CallerStats> m; return m; }

	unsigned int moduleRva(void* p)
	{
		static unsigned int s_uBase = 0;
		if (s_uBase == 0)
		{
			HMODULE h = NULL;
			GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				(LPCSTR)&moduleRva, &h);
			s_uBase = (unsigned int)h;
		}
		return (unsigned int)p - s_uBase;
	}

	bool byTicks(const std::pair<unsigned int, CallerStats>& a, const std::pair<unsigned int, CallerStats>& b)
	{
		return a.second.ticks > b.second.ticks;
	}
}

// getCloseUnit diagnostics: searches classified by (caller of getCloseUnit, domain, bSameArea, start area == target
// area, target owner: 0 none / 1 own team / 2 other team, found).
namespace
{
	void* s_pCloseUnitCaller = NULL;
	struct CloseStats { int calls; __int64 expanded; __int64 ticks; };
	std::map<std::string, CloseStats>& closeStats() { static std::map<std::string, CloseStats> m; return m; }
	std::vector<std::string>& closeExamples() { static std::vector<std::string> v; return v; }
}

void coreProfCloseUnitBegin(void* pCaller)
{
	s_pCloseUnitCaller = pCaller;
}

void coreProfCloseUnitSearch(const CvUnit* pUnit, const CvPlot* pTarget, bool bSameArea, bool bFound, int iExpanded, __int64 iStart)
{
	if (s_dwMainThread == 0 || GetCurrentThreadId() != s_dwMainThread)
	{
		return;
	}
	char sz[160];
	int iOwner = !pTarget->isOwned() ? 0 : (pTarget->getTeam() == pUnit->getTeam() ? 1 : 2);
	sprintf(sz, "%X dom=%d same=%d area=%d owner=%d found=%d", moduleRva(s_pCloseUnitCaller), (int)pUnit->getDomainType(),
		bSameArea ? 1 : 0, pUnit->getArea() == pTarget->getArea() ? 1 : 0, iOwner, bFound ? 1 : 0);
	CloseStats& c = closeStats()[sz];
	c.calls++;
	c.expanded += iExpanded;
	c.ticks += now() - iStart;

	// A few examples of expensive failures per turn, with what is around the target.
	if (!bFound && iExpanded > 500 && closeExamples().size() < 10)
	{
		CvSelectionGroup* pGroup = pUnit->getGroup();   // read-only use; these getters just are not const
		int iOccupied = 0, iImpassable = 0, iWater = 0, iForeign = 0, iEnemyUnits = 0, iCanEnter = 0;
		for (int iDX = -1; iDX <= 1; iDX++)
		{
			for (int iDY = -1; iDY <= 1; iDY++)
			{
				if (iDX == 0 && iDY == 0) continue;
				CvPlot* pAdj = plotXY(pTarget->getX_INLINE(), pTarget->getY_INLINE(), iDX, iDY);
				if (pAdj == NULL) continue;
				if (pAdj->getNumUnits() > 0) iOccupied++;
				if (pAdj->isImpassable()) iImpassable++;
				if (pAdj->isWater()) iWater++;
				if (pAdj->isOwned() && pAdj->getTeam() != pUnit->getTeam()) iForeign++;
				if (pAdj->isVisibleEnemyUnit(pUnit)) iEnemyUnits++;
				if (pGroup->canMoveThrough(pAdj)) iCanEnter++;
			}
		}
		char szEx[600];
		sprintf(szEx, "  closefail unit=%s at=%d,%d group=%d units=%d fight=%d target=%d,%d impr=%s units_on=%d enemy_on=%d "
			"danger=%d canAttackInto=%d adj: occupied=%d enemy=%d impassable=%d water=%d foreign=%d canMoveThrough=%d expanded=%d",
			GC.getUnitInfo(pUnit->getUnitType()).getType(), pUnit->getX_INLINE(), pUnit->getY_INLINE(), pGroup->getID(),
			pGroup->getNumUnits(), pGroup->canFight() ? 1 : 0, pTarget->getX_INLINE(), pTarget->getY_INLINE(),
			pTarget->getImprovementType() != NO_IMPROVEMENT ? GC.getImprovementInfo(pTarget->getImprovementType()).getType() : "-",
			pTarget->getNumUnits(), pTarget->isVisibleEnemyUnit(pUnit) ? 1 : 0,
			GET_PLAYER(pUnit->getOwnerINLINE()).AI_getPlotDanger((CvPlot*)pTarget), pGroup->canMoveOrAttackInto((CvPlot*)pTarget) ? 1 : 0,
			iOccupied, iEnemyUnits, iImpassable, iWater, iForeign, iCanEnter, iExpanded);
		closeExamples().push_back(szEx);
	}
}

CorePathCallerScope::CorePathCallerScope(void* pCaller, bool bReuse) : m_pCaller(pCaller), m_bReuse(bReuse), m_bFound(false)
{
	m_iStart = now();
}

CorePathCallerScope::~CorePathCallerScope()
{
	if (s_dwMainThread == 0 || GetCurrentThreadId() != s_dwMainThread)
	{
		return;
	}
	CallerStats& c = callers()[moduleRva(m_pCaller)];
	c.calls++;
	c.reuse += m_bReuse ? 1 : 0;
	c.found += m_bFound ? 1 : 0;
	c.ticks += now() - m_iStart;
}

void coreProfWriteTurn(int iTurn)
{
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	CvString szFile = szDir + "\\profile.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f == NULL)
	{
		return;
	}

	std::vector<Slot*> used;
	for (size_t i = 0; i < slots().size(); i++)
	{
		if (slots()[i].calls > 0)
		{
			used.push_back(&slots()[i]);
		}
	}
	std::sort(used.begin(), used.end(), byIncl);

	fprintf(f, "T %d\n", iTurn);
	for (size_t i = 0; i < used.size(); i++)
	{
		fprintf(f, "  %.1f %.1f %d %s\n", toMs(used[i]->incl), toMs(used[i]->excl), used[i]->calls, used[i]->name.c_str());
	}
	std::vector<std::pair<unsigned int, CallerStats> > aCallers(callers().begin(), callers().end());
	std::sort(aCallers.begin(), aCallers.end(), byTicks);
	for (size_t i = 0; i < aCallers.size() && i < 60; i++)
	{
		fprintf(f, "  caller %X %d %d %d %.1f\n", aCallers[i].first, aCallers[i].second.calls, aCallers[i].second.reuse,
			aCallers[i].second.found, toMs(aCallers[i].second.ticks));
	}
	callers().clear();
	for (std::map<std::string, CloseStats>::const_iterator it = closeStats().begin(); it != closeStats().end(); ++it)
	{
		fprintf(f, "  close %s calls=%d expanded=%I64d ms=%.1f\n", it->first.c_str(), it->second.calls, it->second.expanded,
			toMs(it->second.ticks));
	}
	closeStats().clear();
	for (size_t i = 0; i < closeExamples().size(); i++)
	{
		fprintf(f, "%s\n", closeExamples()[i].c_str());
	}
	closeExamples().clear();
	fclose(f);

	for (size_t i = 0; i < slots().size(); i++)
	{
		slots()[i].calls = 0;
		slots()[i].incl = 0;
		slots()[i].excl = 0;
	}
}

#endif
