// Oracle logging for the Master of Mana Shim project (see DESIGN.md §8).
//
// Compiled in only with /DORACLE_LOG. After every game turn it appends the sync checksum, both RNG
// seeds and per-player state hashes to <mod folder>\Oracle\oracle.log. Two builds that write the
// same log for the same save and the same number of AIAutoPlay turns behaved identically.
//
// Rules: read-only. Call only const getters and nothing that rolls an RNG, caches or marks anything dirty.
// The file is written directly with stdio, so CivilizationIV.ini logging doesn't need to be on.

#include "CvGameCoreDLL.h"

#ifdef ORACLE_LOG

#include "CvGameAI.h"
#include "CvPlayerAI.h"
#include "CvTeamAI.h"
#include "CvGlobals.h"
#include "CvDLLUtilityIFaceBase.h"
#include <stdio.h>
#include "CvAIGroup.h"
#include "CoreProfile.h"
#include <map>

// The build script passes the tag unquoted (quotes don't survive wine's command line).
#define ORACLE_STR2(x) #x
#define ORACLE_STR(x) ORACLE_STR2(x)
#ifdef ORACLE_BUILD_TAG_RAW
#define ORACLE_BUILD_TAG ORACLE_STR(ORACLE_BUILD_TAG_RAW)
#else
#define ORACLE_BUILD_TAG "unknown"
#endif

namespace
{
	// FNV-1a over 32-bit values: order-sensitive, compiler-independent.
	struct Hasher
	{
		unsigned int h;
		Hasher() : h(2166136261u) {}
		void add(int v)
		{
			unsigned int u = (unsigned int)v;
			for (int i = 0; i < 4; ++i) { h ^= (u & 0xff); h *= 16777619u; u >>= 8; }
		}
	};

	FILE* openLog()
	{
		CvString szDir = gDLL->getModName(true);   // e.g. "...\Mods\Master of Mana Tweaked - Shim\"
		if (szDir.empty())
		{
			return NULL;   // not running a mod: never write into the game install
		}
		szDir += "Oracle";
		CreateDirectoryA(szDir.c_str(), NULL);     // ok if it already exists
		CvString szFile = szDir + "\\oracle.log";
		return fopen(szFile.c_str(), "a");
	}
}

static bool s_bHeaderWritten = false;

// Stranded-units log (Oracle\stranded.log, FINDINGS "Phase 5"): land units standing on water and not carried,
// and flying/water-walking land units that haven't moved, with how many turns in a row they've been like that.
// Key: (owner, unit ID). Value: (turns, x * 65536 + y at the last check).
static std::map<std::pair<int, int>, std::pair<int, int> > s_stranded;
static bool s_bStrandedHeaderWritten = false;

// Last AI_leaveWater result per unit (AI_Group.cpp), shown in the stranded log: (turn, result).
static std::map<std::pair<int, int>, std::pair<int, int> > s_leaveWater;
void oracleNoteLeaveWater(int iOwner, int iUnitID, int iResult)
{
	s_leaveWater[std::make_pair(iOwner, iUnitID)] = std::make_pair(GC.getGameINLINE().getGameTurn(), iResult);
}

// Wall-clock time per turn, written as a '#' line (tools/oracle_diff.py ignores those).
static DWORD s_dwLastTick = 0;

// Hover-help diagnostics (2026-12-16): one line per distinct (widget, data1, data2), up to 3 times each, and
// every fault, to <mod>\Oracle\help.log. Written from CvDLLWidgetData::parseHelp (oracle builds only).
static std::map<std::pair<int, std::pair<int, int> >, int> s_helpSeen;
void oracleNoteHelp(int iWidget, int iData1, int iData2, const wchar* szText, unsigned long ulFault)
{
	int& n = s_helpSeen[std::make_pair(iWidget, std::make_pair(iData1, iData2))];
	if (ulFault == 0 && n >= 3)
	{
		return;
	}
	++n;
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	CvString szFile = szDir + "\\help.log";
	FILE* fp = fopen(szFile.c_str(), "a");
	if (fp == NULL)
	{
		return;
	}
	int iLen = 0;
	char acStart[161];
	int k = 0;
	if (szText != NULL)
	{
		for (const wchar* p = szText; *p; ++p, ++iLen)
		{
			if (k < 160)
			{
				wchar c = *p;
				acStart[k++] = (c == L'\n') ? '|' : ((c >= 32 && c < 127) ? (char)c : '?');
			}
		}
	}
	acStart[k] = 0;
	fprintf(fp, "widget=%d data1=%d data2=%d len=%d fault=%08lX text=%s\n", iWidget, iData1, iData2, szText ? iLen : -1, ulFault, acStart);
	fclose(fp);
}

static FILE* openStrandedLog()
{
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return NULL;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	CvString szFile = szDir + "\\stranded.log";
	return fopen(szFile.c_str(), "a");
}

static void strandedLogTurn()
{
	FILE* f = openStrandedLog();
	if (f == NULL)
	{
		return;
	}
	CvGame& kGame = GC.getGameINLINE();
	if (!s_bStrandedHeaderWritten)
	{
		fprintf(f, "# run start, build=%s\n", ORACLE_BUILD_TAG);
		fprintf(f, "# U turn player unit type unitai groupflag aigroup aiarea aistatus(x,y) plotarea x,y water fly walk mission(x,y) turns city impr moves/max activity groupsize ownships leavewater(result@turn)\n");
		s_bStrandedHeaderWritten = true;
	}

	std::map<std::pair<int, int>, std::pair<int, int> > now;
	int iOnWater = 0, iOnWaterLong = 0, iIdle = 0, iIdleLong = 0;

	for (int iI = 0; iI < MAX_PLAYERS; iI++)
	{
		const CvPlayerAI& kPlayer = GET_PLAYER((PlayerTypes)iI);
		if (!kPlayer.isAlive())
		{
			continue;
		}
		int iLoop;
		for (CvUnit* pUnit = kPlayer.firstUnit(&iLoop); pUnit != NULL; pUnit = kPlayer.nextUnit(&iLoop))
		{
			if (pUnit->getDomainType() != DOMAIN_LAND || pUnit->getTransportUnit() != NULL)
			{
				continue;
			}
			const CvPlot* pPlot = pUnit->plot();
			if (pPlot == NULL)
			{
				continue;
			}
			bool bWater = pPlot->isWater();
			bool bFly = pUnit->isFlying();
			bool bWalk = pUnit->isWaterWalking();
			if (!bWater && !bFly && !bWalk)
			{
				continue;
			}

			std::pair<int, int> key(iI, pUnit->getID());
			int iPos = pUnit->getX() * 65536 + pUnit->getY();
			int iTurns = 1;
			std::map<std::pair<int, int>, std::pair<int, int> >::const_iterator it = s_stranded.find(key);
			if (it != s_stranded.end())
			{
				// On water: turns in a row on water. On land: turns in a row without moving.
				iTurns = (bWater || it->second.second == iPos) ? it->second.first + 1 : 1;
			}
			now[key] = std::make_pair(iTurns, iPos);
			if (!bWater && (pPlot->isCity() || iTurns < 2))
			{
				continue;   // a flier or water walker resting in a city is normal; one turn still isn't idle
			}

			if (bWater)
			{
				iOnWater++;
				if (iTurns >= 3) iOnWaterLong++;
			}
			else
			{
				iIdle++;
				if (iTurns >= 3) iIdleLong++;
			}

			CvAIGroup* pAIGroup = pUnit->getAIGroup();
			const CvPlot* pAIPlot = (pAIGroup != NULL) ? pAIGroup->getMissionPlot() : NULL;
			const CvSelectionGroup* pGroup = pUnit->getGroup();
			const CLLNode<MissionData>* pMission = (pGroup != NULL) ? pGroup->headMissionQueueNode() : NULL;

			char szLeave[32] = "-";
			std::map<std::pair<int, int>, std::pair<int, int> >::const_iterator itLeave = s_leaveWater.find(key);
			if (itLeave != s_leaveWater.end())
			{
				sprintf(szLeave, "%d@%d", itLeave->second.second, itLeave->second.first);
			}
			int iOwnShips = 0;
			for (CLLNode<IDInfo>* pNode = pPlot->headUnitNode(); pNode != NULL; pNode = pPlot->nextUnitNode(pNode))
			{
				const CvUnit* pOther = ::getUnit(pNode->m_data);
				if (pOther != NULL && pOther->getOwnerINLINE() == iI && pOther->getDomainType() == DOMAIN_SEA)
				{
					iOwnShips++;
				}
			}

			fprintf(f, "U %d %d %d %s %d %d %d %d %d(%d,%d) %d %d,%d %d %d %d %d(%d,%d) %d %d %d %d/%d %d %d %d %s\n",
				kGame.getGameTurn(), iI, pUnit->getID(), GC.getUnitInfo(pUnit->getUnitType()).getType(),
				(int)pUnit->AI_getUnitAIType(), pUnit->AI_getGroupflag(),
				(pAIGroup != NULL) ? (int)pAIGroup->getGroupType() : -1,
				(pAIGroup != NULL) ? pAIGroup->getMissionArea() : -1,
				(pAIGroup != NULL) ? pAIGroup->getMissionStatus() : -1,
				(pAIPlot != NULL) ? pAIPlot->getX() : -1, (pAIPlot != NULL) ? pAIPlot->getY() : -1,
				pPlot->getArea(), pUnit->getX(), pUnit->getY(), bWater ? 1 : 0, bFly ? 1 : 0, bWalk ? 1 : 0,
				(pMission != NULL) ? (int)pMission->m_data.eMissionType : -1,
				(pMission != NULL) ? pMission->m_data.iData1 : -1, (pMission != NULL) ? pMission->m_data.iData2 : -1,
				iTurns, pPlot->isCity() ? 1 : 0, (int)pPlot->getImprovementType(), pUnit->movesLeft(), pUnit->maxMoves(),
				(pGroup != NULL) ? (int)pGroup->getActivityType() : -2, (pGroup != NULL) ? pGroup->getNumUnits() : 0,
				iOwnShips, szLeave);
		}
	}
	s_stranded.swap(now);

	fprintf(f, "S %d onwater=%d onwater3=%d idle=%d idle3=%d\n",
		kGame.getGameTurn(), iOnWater, iOnWaterLong, iIdle, iIdleLong);
	fclose(f);
}

static void writeHeaderOnce(FILE* f)
{
	if (!s_bHeaderWritten)
	{
		// Lines starting with '#' are ignored by tools/oracle_diff.py (they differ between runs).
		fprintf(f, "# run start, build=%s\n", ORACLE_BUILD_TAG);
		s_bHeaderWritten = true;
	}
}

// Called from CvGame::read. In oracle builds the "New Random Seed" reseed is skipped (see CvGame.cpp).
void oracleLogLoad(bool bNewRandomSeedOption, unsigned long ulSavedSorenSeed)
{
	FILE* f = openLog();
	if (f == NULL)
	{
		return;
	}
	s_bHeaderWritten = false;   // a load inside the same session starts a new run
	s_bStrandedHeaderWritten = false;
	s_stranded.clear();
	s_leaveWater.clear();
	s_dwLastTick = GetTickCount();
	writeHeaderOnce(f);
	fprintf(f, "L new_random_seed_option=%d soren_from_save=%lu reseed_skipped=%d\n",
		bNewRandomSeedOption ? 1 : 0, ulSavedSorenSeed, bNewRandomSeedOption ? 1 : 0);
	fclose(f);
}

void oracleLogTurn()
{
	FILE* f = openLog();
	if (f == NULL)
	{
		return;
	}

	CvGame& kGame = GC.getGameINLINE();
	writeHeaderOnce(f);

	DWORD dwNow = GetTickCount();
	if (s_dwLastTick != 0)
	{
		fprintf(f, "# time turn=%d ms=%lu\n", kGame.getGameTurn(), (unsigned long)(dwNow - s_dwLastTick));
	}
	s_dwLastTick = dwNow;

	// The sync checksum mixes in different state depending on getTurnSlice() % 4, and the turn slice is a
	// real-time update counter. So the checksum is only comparable between runs with the same slice % 4.
	// tools/oracle_diff.py handles that.
	fprintf(f, "T %d slice=%d checksum=%d soren=%lu map=%lu cities=%d pop=%d deals=%d\n",
		kGame.getGameTurn(), kGame.getTurnSlice(), kGame.calculateSyncChecksum(),
		kGame.getSorenRand().getSeed(), kGame.getMapRand().getSeed(),
		kGame.getNumCities(), kGame.getTotalPopulation(), kGame.getNumDeals());

	for (int iI = 0; iI < MAX_PLAYERS; iI++)
	{
		const CvPlayerAI& kPlayer = GET_PLAYER((PlayerTypes)iI);
		if (!kPlayer.isAlive())
		{
			continue;
		}

		Hasher units, cities;
		int iLoop;
		for (CvUnit* pUnit = kPlayer.firstUnit(&iLoop); pUnit != NULL; pUnit = kPlayer.nextUnit(&iLoop))
		{
			units.add(pUnit->getID());
			units.add(pUnit->getUnitType());
			units.add(pUnit->getX());
			units.add(pUnit->getY());
			units.add(pUnit->getDamage());
			units.add(pUnit->getExperience());
		}
		for (CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
		{
			cities.add(pCity->getID());
			cities.add(pCity->getPopulation());
			cities.add(pCity->getFood());
			cities.add(pCity->getProduction());
		}

		TechTypes eTech = kPlayer.getCurrentResearch();
		int iProgress = (eTech == NO_TECH) ? -1 : GET_TEAM(kPlayer.getTeam()).getResearchProgress(eTech);

		fprintf(f, "  P %d score=%d gold=%d pop=%d land=%d power=%d assets=%d cities=%d units=%d"
			" research=%d/%d unithash=%08x cityhash=%08x\n",
			iI, kGame.getPlayerScore((PlayerTypes)iI), kPlayer.getGold(), kPlayer.getTotalPopulation(),
			kPlayer.getTotalLand(), kPlayer.getPower(), kPlayer.getAssets(), kPlayer.getNumCities(),
			kPlayer.getNumUnits(), (int)eTech, iProgress, units.h, cities.h);
	}

	fclose(f);

	strandedLogTurn();
	coreProfWriteTurn(kGame.getGameTurn());
#ifdef PATH_COMPARE
	extern void corePathCompareWriteTurn(int iTurn);
	corePathCompareWriteTurn(kGame.getGameTurn());
#endif
}

#endif // ORACLE_LOG
