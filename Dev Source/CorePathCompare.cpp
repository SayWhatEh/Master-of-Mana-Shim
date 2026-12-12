// Phase 5, step 2 test (oracle builds with PATH_COMPARE=1): after every exe unit path search (CvSelectionGroup::generatePath), run the
// core path finder's variants on the same request and compare. The game keeps using the exe's result. Written per
// turn to Oracle\pathcmp.log: per variant, searches and mismatches by kind, and the first mismatches in detail.
#include "CvGameCoreDLL.h"

#if defined(ORACLE_LOG) && defined(PATH_COMPARE)
#include "CorePathFinder.h"
#include "CvGlobals.h"
#include "CvMap.h"
#include "CvSelectionGroup.h"
#include "CvDLLUtilityIFaceBase.h"
#include <stdio.h>
#include <vector>

namespace
{
	// Rounds 1-6 (FINDINGS): M6 is in use. Round 7: how much work each search does (callback calls and time).
	const int NUM_VARIANTS = 1;
	const CorePathVariant s_aVariants[NUM_VARIANTS] =
	{
		{ false, 6, true, false, 0 },
	};
	const char* s_aszVariant[NUM_VARIANTS] = { "M6" };

	// Callback calls and time: [0] the exe's searches, [1] the core's.
	__int64 s_aiCalls[2][5];
	__int64 s_aiTicks[2];
	int s_aiStartCalls[5];
	__int64 s_iExeStart;
	__int64 ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

	enum { SAME, FOUND, DATA, COST, ROUTE, NUM_KINDS };
	const char* s_aszKind[NUM_KINDS] = { "same", "found", "data", "cost", "route" };

	int s_aiCount[NUM_VARIANTS][NUM_KINDS][2];   // [variant][kind][reuse]
	int s_aiLogged[NUM_VARIANTS][NUM_KINDS];
	std::vector<std::string> s_aDetails;

	struct Result
	{
		bool bFound;
		int iData1, iData2, iCost;
		std::vector<int> aiRoute;   // plot numbers, destination first
	};

	void summarize(bool bFound, const FAStarNode* pLast, Result& r)
	{
		r.bFound = bFound;
		r.iData1 = r.iData2 = r.iCost = -1;
		r.aiRoute.clear();
		if (bFound && pLast != 0)
		{
			r.iData1 = pLast->m_iData1;
			r.iData2 = pLast->m_iData2;
			r.iCost = pLast->m_iKnownCost;
			for (const FAStarNode* p = pLast; p != 0 && r.aiRoute.size() < 1000; p = p->m_pParent)
			{
				r.aiRoute.push_back(GC.getMapINLINE().plotNumINLINE(p->m_iX, p->m_iY));
			}
		}
	}

	// Each node of a route, start first: x,y g/moves/turns. For the exe's route also the core search's own node at
	// that plot (after '|').
	std::string nodesText(const FAStarNode* pLast, const CorePathFinder* pCore)
	{
		std::vector<const FAStarNode*> a;
		for (const FAStarNode* p = pLast; p != 0 && a.size() < 60; p = p->m_pParent)
		{
			a.push_back(p);
		}
		std::string s;
		char sz[96];
		for (int i = (int)a.size() - 1; i >= 0; i--)
		{
			sprintf(sz, " %d,%d:%d/%d/%d", a[i]->m_iX, a[i]->m_iY, a[i]->m_iKnownCost, a[i]->m_iData1, a[i]->m_iData2);
			s += sz;
			if (pCore != 0)
			{
				const FAStarNode* q = pCore->nodeIfSearched(a[i]->m_iX, a[i]->m_iY);
				if (q != 0)
				{
					sprintf(sz, "|%d/%d/%d%s", q->m_iKnownCost, q->m_iData1, q->m_iData2,
						q->m_pParent != 0 ? "" : "(root)");
					s += sz;
					if (q->m_pParent != 0)
					{
						sprintf(sz, "<%d,%d", q->m_pParent->m_iX, q->m_pParent->m_iY);
						s += sz;
					}
				}
				else
				{
					s += "|-";
				}
			}
		}
		return s;
	}

	std::string routeText(const std::vector<int>& a)
	{
		std::string s;
		char sz[24];
		int iWidth = GC.getMapINLINE().getGridWidthINLINE();
		for (int i = (int)a.size() - 1; i >= 0; i--)
		{
			sprintf(sz, "%s%d,%d", s.empty() ? "" : " ", a[i] % iWidth, a[i] / iWidth);
			s += sz;
			if (s.size() > 400)
			{
				s += " ...";
				break;
			}
		}
		return s;
	}
}

extern int g_aiPathCallbackCount[5];
static CorePathFinder s_aFinder[NUM_VARIANTS];

void corePathCompareBeforeExe()
{
	memcpy(s_aiStartCalls, g_aiPathCallbackCount, sizeof(s_aiStartCalls));
	s_iExeStart = ticks();
}   // one each: bReuse continues a variant's own previous tree

void corePathCompareReset()
{
	for (int iV = 0; iV < NUM_VARIANTS; iV++)
	{
		s_aFinder[iV].forceReset();
	}
}

void corePathCompare(const CvSelectionGroup* pGroup, const CvPlot* pFrom, const CvPlot* pTo, int iFlags, bool bReuse,
	bool bExeFound, const FAStarNode* pExeLast)
{
	__int64 iExeEnd = ticks();
	s_aiTicks[0] += iExeEnd - s_iExeStart;
	for (int i = 0; i < 5; i++)
	{
		s_aiCalls[0][i] += g_aiPathCallbackCount[i] - s_aiStartCalls[i];
	}
	Result kExe, kMine;
	summarize(bExeFound, pExeLast, kExe);

	for (int iV = 0; iV < NUM_VARIANTS; iV++)
	{
		int aiBefore[5];
		memcpy(aiBefore, g_aiPathCallbackCount, sizeof(aiBefore));
		__int64 iCoreStart = ticks();
		bool bFound = s_aFinder[iV].generatePath(pGroup, pFrom->getX_INLINE(), pFrom->getY_INLINE(), pTo->getX_INLINE(),
			pTo->getY_INLINE(), iFlags, s_aVariants[iV], bReuse);
		s_aiTicks[1] += ticks() - iCoreStart;
		for (int i = 0; i < 5; i++)
		{
			s_aiCalls[1][i] += g_aiPathCallbackCount[i] - aiBefore[i];
		}
		summarize(bFound, s_aFinder[iV].getLastNode(), kMine);

		int eKind = SAME;
		if (kMine.bFound != kExe.bFound)
		{
			eKind = FOUND;
		}
		else if (kMine.bFound && (kMine.iData1 != kExe.iData1 || kMine.iData2 != kExe.iData2))
		{
			eKind = DATA;
		}
		else if (kMine.bFound && kMine.iCost != kExe.iCost)
		{
			eKind = COST;
		}
		else if (kMine.bFound && kMine.aiRoute != kExe.aiRoute)
		{
			eKind = ROUTE;
		}
		s_aiCount[iV][eKind][bReuse ? 1 : 0]++;

		if (eKind != SAME && s_aiLogged[iV][eKind] < 6)
		{
			s_aiLogged[iV][eKind]++;
			char sz[512];
			sprintf(sz, "  %s %s turn=%d group=%d owner=%d units=%d from=%d,%d to=%d,%d flags=0x%x reuse=%d\n"
				"    exe:  found=%d moves=%d turns=%d cost=%d route=%s\n",
				s_aszVariant[iV], s_aszKind[eKind], GC.getGameINLINE().getGameTurn(), pGroup->getID(),
				(int)pGroup->getOwnerINLINE(), pGroup->getNumUnits(), pFrom->getX_INLINE(), pFrom->getY_INLINE(),
				pTo->getX_INLINE(), pTo->getY_INLINE(), iFlags, bReuse ? 1 : 0,
				kExe.bFound ? 1 : 0, kExe.iData1, kExe.iData2, kExe.iCost, routeText(kExe.aiRoute).c_str());
			std::string s = sz;
			sprintf(sz, "    core: found=%d moves=%d turns=%d cost=%d route=", kMine.bFound ? 1 : 0, kMine.iData1,
				kMine.iData2, kMine.iCost);
			s += sz;
			s += routeText(kMine.aiRoute);
			s += "\n";
			if (eKind == ROUTE || eKind == DATA || eKind == COST)
			{
				s += "    exe nodes:" + nodesText(pExeLast, &s_aFinder[iV]) + "\n";
				s += "    core nodes:" + nodesText(s_aFinder[iV].getLastNode(), 0) + "\n";
			}
			s_aDetails.push_back(s);
		}
	}
}

void corePathCompareWriteTurn(int iTurn)
{
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	CvString szFile = szDir + "\\pathcmp.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f == NULL)
	{
		return;
	}
	fprintf(f, "T %d\n", iTurn);
	{
		LARGE_INTEGER fr;
		QueryPerformanceFrequency(&fr);
		const char* aszSide[2] = { "exe ", "core" };
		for (int iS = 0; iS < 2; iS++)
		{
			fprintf(f, "  work %s ms=%.1f destValid=%I64d heuristic=%I64d cost=%I64d valid=%I64d add=%I64d\n", aszSide[iS],
				(double)s_aiTicks[iS] * 1000.0 / (double)fr.QuadPart, s_aiCalls[iS][0], s_aiCalls[iS][1], s_aiCalls[iS][2],
				s_aiCalls[iS][3], s_aiCalls[iS][4]);
		}
		memset(s_aiCalls, 0, sizeof(s_aiCalls));
		memset(s_aiTicks, 0, sizeof(s_aiTicks));
	}
	for (int iV = 0; iV < NUM_VARIANTS; iV++)
	{
		fprintf(f, "  %s", s_aszVariant[iV]);
		for (int eKind = 0; eKind < NUM_KINDS; eKind++)
		{
			fprintf(f, " %s=%d/%d", s_aszKind[eKind], s_aiCount[iV][eKind][0], s_aiCount[iV][eKind][1]);
		}
		fprintf(f, "\n");
	}
	for (size_t i = 0; i < s_aDetails.size(); i++)
	{
		fputs(s_aDetails[i].c_str(), f);
	}
	fclose(f);
	memset(s_aiCount, 0, sizeof(s_aiCount));
	s_aDetails.clear();
}

#endif
