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
#include <stdarg.h>
#include "CvAIGroup.h"
#include "CvSelectionGroupAI.h"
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

// Idle-stacks log (2026-12-19, Oracle\idle.log): AI selection groups that stay on the same plot. Outside their own
// cities after 3 turns; inside their own city only groups with an offensive unit AI, after 5 turns (normal
// garrisons are left out). Key: (owner, head unit ID). Value: (turns, x * 65536 + y at the last check).
static std::map<std::pair<int, int>, std::pair<int, int> > s_idle;
static bool s_bIdleHeaderWritten = false;

static bool idleOffensiveAI(UnitAITypes eAI)
{
	return eAI == UNITAI_ATTACK || eAI == UNITAI_ATTACK_CITY || eAI == UNITAI_COLLATERAL || eAI == UNITAI_PILLAGE || eAI == UNITAI_COUNTER;
}

static void idleLogTurn()
{
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	CvString szFile = szDir + "\\idle.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f == NULL)
	{
		return;
	}
	CvGame& kGame = GC.getGameINLINE();
	if (!s_bIdleHeaderWritten)
	{
		fprintf(f, "# run start, build=%s\n", ORACLE_BUILD_TAG);
		fprintf(f, "# I turn player x,y area plotowner war incity turns units unitais missionai missionplot(x,y) missionunit activity automate queue(type,d1,d2)/len aigroup(id,type,status,plot,target,city,units) aigroups moves/max damage%%\n");
		s_bIdleHeaderWritten = true;
	}

	std::map<std::pair<int, int>, std::pair<int, int> > now;
	int iGroupsOut = 0, iUnitsOut = 0, iGroupsIn = 0, iUnitsIn = 0;

	for (int iI = 0; iI < MAX_PLAYERS; iI++)
	{
		const CvPlayerAI& kPlayer = GET_PLAYER((PlayerTypes)iI);
		if (!kPlayer.isAlive() || kPlayer.isHuman())
		{
			continue;
		}
		int iLoop;
		for (CvSelectionGroup* pGroup = kPlayer.firstSelectionGroup(&iLoop); pGroup != NULL; pGroup = kPlayer.nextSelectionGroup(&iLoop))
		{
			CvUnit* pHead = pGroup->getHeadUnit();
			if (pHead == NULL || pGroup->getNumUnits() == 0)
			{
				continue;
			}
			const CvPlot* pPlot = pHead->plot();
			if (pPlot == NULL)
			{
				continue;
			}
			std::pair<int, int> key(iI, pHead->getID());
			int iPos = pHead->getX() * 65536 + pHead->getY();
			int iTurns = 1;
			std::map<std::pair<int, int>, std::pair<int, int> >::const_iterator it = s_idle.find(key);
			if (it != s_idle.end() && it->second.second == iPos)
			{
				iTurns = it->second.first + 1;
			}
			now[key] = std::make_pair(iTurns, iPos);

			const bool bOwnCity = pPlot->isCity() && pPlot->getOwnerINLINE() == iI;
			bool bOffensive = false;
			std::map<int, int> aiCounts;
			int iDamagePct = 0;
			std::map<int, bool> aiAIGroups;
			for (CLLNode<IDInfo>* pNode = pGroup->headUnitNode(); pNode != NULL; pNode = pGroup->nextUnitNode(pNode))
			{
				CvUnit* pUnit = ::getUnit(pNode->m_data);
				if (pUnit == NULL)
				{
					continue;
				}
				aiCounts[(int)pUnit->AI_getUnitAIType()]++;
				bOffensive = bOffensive || idleOffensiveAI(pUnit->AI_getUnitAIType());
				iDamagePct += pUnit->getDamage();
				if (pUnit->getAIGroup() != NULL)
				{
					aiAIGroups[pUnit->getAIGroup()->getID()] = true;
				}
			}
			if (bOwnCity ? (!bOffensive || iTurns < 5) : (iTurns < 3))
			{
				continue;
			}
			if (bOwnCity)
			{
				iGroupsIn++;
				iUnitsIn += pGroup->getNumUnits();
			}
			else
			{
				iGroupsOut++;
				iUnitsOut += pGroup->getNumUnits();
			}

			CvString szAIs;
			for (std::map<int, int>::const_iterator itAI = aiCounts.begin(); itAI != aiCounts.end(); ++itAI)
			{
				const char* szType = (itAI->first >= 0 && itAI->first < NUM_UNITAI_TYPES) ? GC.getUnitAIInfo((UnitAITypes)itAI->first).getType() : "NONE";
				if (strncmp(szType, "UNITAI_", 7) == 0)
				{
					szType += 7;
				}
				char szPart[64];
				sprintf(szPart, "%s%s:%d", szAIs.empty() ? "" : ",", szType, itAI->second);
				szAIs += szPart;
			}
			const PlayerTypes ePlotOwner = pPlot->getOwnerINLINE();
			const bool bWar = (ePlotOwner != NO_PLAYER) && GET_TEAM(kPlayer.getTeam()).isAtWar(GET_PLAYER(ePlotOwner).getTeam());
			CvSelectionGroupAI* pGroupAI = (CvSelectionGroupAI*)pGroup;
			const CvPlot* pMissionPlot = pGroupAI->AI_getMissionAIPlot();
			const CvUnit* pMissionUnit = pGroupAI->AI_getMissionAIUnit();
			const CLLNode<MissionData>* pMission = pGroup->headMissionQueueNode();
			CvAIGroup* pAIGroup = pHead->getAIGroup();
			const CvPlot* pAIPlot = (pAIGroup != NULL) ? pAIGroup->getMissionPlot() : NULL;
			const CvPlot* pAITarget = (pAIGroup != NULL) ? pAIGroup->getMissionTarget() : NULL;
			const CvCity* pAICity = (pAIGroup != NULL) ? pAIGroup->getMissionCity() : NULL;

			fprintf(f, "I %d %d %d,%d %d %d %d %d %d %d %s %d %d,%d %d %d %d %d,%d,%d/%d %d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d %d %d/%d %d\n",
				kGame.getGameTurn(), iI, pHead->getX(), pHead->getY(), pPlot->getArea(), (int)ePlotOwner, bWar ? 1 : 0,
				bOwnCity ? 1 : (pPlot->isCity() ? 2 : 0), iTurns, pGroup->getNumUnits(), szAIs.c_str(),
				(int)pGroupAI->AI_getMissionAIType(),
				(pMissionPlot != NULL) ? pMissionPlot->getX() : -1, (pMissionPlot != NULL) ? pMissionPlot->getY() : -1,
				(pMissionUnit != NULL) ? pMissionUnit->getID() : -1,
				(int)pGroup->getActivityType(), (int)pGroup->getAutomateType(),
				(pMission != NULL) ? (int)pMission->m_data.eMissionType : -1,
				(pMission != NULL) ? pMission->m_data.iData1 : -1, (pMission != NULL) ? pMission->m_data.iData2 : -1,
				pGroup->getLengthMissionQueue(),
				(pAIGroup != NULL) ? pAIGroup->getID() : -1, (pAIGroup != NULL) ? (int)pAIGroup->getGroupType() : -1,
				(pAIGroup != NULL) ? pAIGroup->getMissionStatus() : -1,
				(pAIPlot != NULL) ? pAIPlot->getX() : -1, (pAIPlot != NULL) ? pAIPlot->getY() : -1,
				(pAITarget != NULL) ? pAITarget->getX() : -1, (pAITarget != NULL) ? pAITarget->getY() : -1,
				(pAICity != NULL) ? pAICity->getX() : -1, (pAICity != NULL) ? pAICity->getY() : -1,
				(pAIGroup != NULL) ? pAIGroup->getNumUnits() : 0, 0,
				(int)aiAIGroups.size(), pHead->movesLeft(), pHead->maxMoves(), iDamagePct / pGroup->getNumUnits());
		}
	}
	s_idle.swap(now);
	fprintf(f, "S %d out_groups=%d out_units=%d city_groups=%d city_units=%d\n", kGame.getGameTurn(), iGroupsOut, iUnitsOut, iGroupsIn, iUnitsIn);
	fclose(f);
}

// Opportunity log (2026-12-21, Oracle\opportunity.log): every city with at most one defender, and for each AI player
// at war with its owner that has units within 4 plots, those units and what they are doing.
static bool s_bOppHeaderWritten = false;
static void oppLogTurn()
{
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	FILE* f = fopen((szDir + "\\opportunity.log").c_str(), "a");
	if (f == NULL)
	{
		return;
	}
	CvGame& kGame = GC.getGameINLINE();
	if (!s_bOppHeaderWritten)
	{
		fprintf(f, "# run start, build=%s\n", ORACLE_BUILD_TAG);
		fprintf(f, "# C turn cityowner x,y defenders name | then per AI at war with units within 4: A player units-aNear closest-dist\n# U player unitid x,y dist unitai aigroup(type,status,plot,target) group-missionai activity moves/max canattack\n");
		s_bOppHeaderWritten = true;
	}
	for (int iO = 0; iO < MAX_PLAYERS; iO++)
	{
		CvPlayer& kOwner = GET_PLAYER((PlayerTypes)iO);
		if (!kOwner.isAlive())
		{
			continue;
		}
		int iLoop;
		for (CvCity* pCity = kOwner.firstCity(&iLoop); pCity != NULL; pCity = kOwner.nextCity(&iLoop))
		{
			CvPlot* pCityPlot = pCity->plot();
			int iDefenders = 0;
			for (CLLNode<IDInfo>* pNode = pCityPlot->headUnitNode(); pNode != NULL; pNode = pCityPlot->nextUnitNode(pNode))
			{
				CvUnit* pU = ::getUnit(pNode->m_data);
				if (pU != NULL && pU->getTeam() == kOwner.getTeam() && pU->canDefend())
				{
					iDefenders++;
				}
			}
			if (iDefenders > 1)
			{
				continue;
			}
			bool bCityLine = false;
			for (int iP = 0; iP < MAX_PLAYERS; iP++)
			{
				CvPlayerAI& kP = GET_PLAYER((PlayerTypes)iP);
				if (!kP.isAlive() || kP.isHuman() || kP.isBarbarian() || !GET_TEAM(kP.getTeam()).isAtWar(kOwner.getTeam()))
				{
					continue;
				}
				std::vector<CvUnit*> aNear;
				int iMin = MAX_INT;
				int iULoop;
				for (CvUnit* pU = kP.firstUnit(&iULoop); pU != NULL; pU = kP.nextUnit(&iULoop))
				{
					if (pU->plot() == NULL || pU->getDomainType() != DOMAIN_LAND || !pU->canAttack())
					{
						continue;
					}
					int iDist = stepDistance(pU->getX_INLINE(), pU->getY_INLINE(), pCity->getX_INLINE(), pCity->getY_INLINE());
					if (iDist <= 4)
					{
						aNear.push_back(pU);
						if (iDist < iMin) { iMin = iDist; }
					}
				}
				if (aNear.empty())
				{
					continue;
				}
				if (!bCityLine)
				{
					fprintf(f, "C %d %d %d,%d %d %S\n", kGame.getGameTurn(), iO, pCity->getX_INLINE(), pCity->getY_INLINE(), iDefenders, pCity->getName().GetCString());
					bCityLine = true;
				}
				fprintf(f, "A %d %d %d\n", iP, (int)aNear.size(), iMin);
				int iShown = 0;
				for (size_t k = 0; k < aNear.size() && iShown < 12; k++)
				{
					CvUnit* pU = aNear[k];
					int iDist = stepDistance(pU->getX_INLINE(), pU->getY_INLINE(), pCity->getX_INLINE(), pCity->getY_INLINE());
					if (iDist > iMin + 1)
					{
						continue;
					}
					++iShown;
					CvAIGroup* pAG = pU->getAIGroup();
					const CvPlot* pAP = (pAG != NULL) ? pAG->getMissionPlot() : NULL;
					const CvPlot* pAT = (pAG != NULL) ? pAG->getMissionTarget() : NULL;
					CvSelectionGroupAI* pG = (CvSelectionGroupAI*)pU->getGroup();
					const char* szAI = GC.getUnitAIInfo(pU->AI_getUnitAIType()).getType();
					if (strncmp(szAI, "UNITAI_", 7) == 0)
					{
						szAI += 7;
					}
					fprintf(f, "U %d %d %d,%d %d %s %d,%d,%d,%d,%d,%d %d %d %d/%d %d\n", iP, pU->getID(), pU->getX_INLINE(), pU->getY_INLINE(), iDist, szAI,
						(pAG != NULL) ? (int)pAG->getGroupType() : -1, (pAG != NULL) ? pAG->getMissionStatus() : -1,
						(pAP != NULL) ? pAP->getX_INLINE() : -1, (pAP != NULL) ? pAP->getY_INLINE() : -1,
						(pAT != NULL) ? pAT->getX_INLINE() : -1, (pAT != NULL) ? pAT->getY_INLINE() : -1,
						(pG != NULL) ? (int)pG->AI_getMissionAIType() : -1, (pG != NULL) ? (int)pG->getActivityType() : -1,
						pU->movesLeft(), pU->maxMoves(), pU->canMoveOrAttackInto(pCityPlot) ? 1 : 0);
				}
			}
		}
	}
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
// Stuck-turn log (2026-12-28, Oracle\stuck.log): an AI player whose turn is still open after many
// CvGame::updateMoves calls in one game turn. Lists the groups that keep it open: ready to move (with
// isUpdateNecessary, as CvPlayer::hasReadyUnit checks) or busy (CvPlayer::hasBusyUnit).
int g_iOracleStuckPlayer = -1;   // set by oracleStuckCheck; traced by pushMission and CvSelectionGroupAI::AI_update
static int s_iOracleStuckLines = 0;

void oracleStuckNote(const char* szFormat, ...)
{
	if (s_iOracleStuckLines <= 0)
	{
		return;
	}
	s_iOracleStuckLines--;
	CvString szFile = gDLL->getModName(true);
	if (szFile.empty())
	{
		return;
	}
	szFile += "Oracle\\stuck.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f == NULL)
	{
		return;
	}
	va_list args;
	va_start(args, szFormat);
	vfprintf(f, szFormat, args);
	va_end(args);
	fprintf(f, "\n");
	fclose(f);
}

void oracleArmStuckTrace(int iPlayer)
{
	if (g_iOracleStuckPlayer != iPlayer || s_iOracleStuckLines <= 0)
	{
		g_iOracleStuckPlayer = iPlayer;
		s_iOracleStuckLines = 400;
		oracleStuckNote("R player=%d: a unit passed 150 AI updates this turn, tracing its orders", iPlayer);
	}
}

void oracleEndlessUnit(int iPlayer, int iUnit, int iX, int iY, int iUnitAI)
{
	CvString szFile = gDLL->getModName(true);
	if (szFile.empty())
	{
		return;
	}
	szFile += "Oracle";
	CreateDirectoryA(szFile.c_str(), NULL);
	szFile += "\\stuck.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f != NULL)
	{
		fprintf(f, "E turn=%d player=%d unit=%d at=%d,%d unitai=%d: over 200 AI updates this turn, moves ended\n",
			GC.getGameINLINE().getGameTurn(), iPlayer, iUnit, iX, iY, iUnitAI);
		fclose(f);
	}
}

void oracleStuckCheck(int iPlayer)
{
	static int s_iTurn = -1;
	static int s_aiCalls[MAX_PLAYERS];
	CvGame& kGame = GC.getGameINLINE();
	if (kGame.getGameTurn() != s_iTurn)
	{
		s_iTurn = kGame.getGameTurn();
		memset(s_aiCalls, 0, sizeof(s_aiCalls));
	}
	if (iPlayer < 0 || iPlayer >= MAX_PLAYERS)
	{
		return;
	}
	const int iCalls = ++s_aiCalls[iPlayer];
	if (iCalls < 300 || (iCalls % 300) != 0 || iCalls > 3000)
	{
		return;
	}
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	CvString szFile = szDir + "\\stuck.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f == NULL)
	{
		return;
	}
	CvPlayerAI& kPlayer = GET_PLAYER((PlayerTypes)iPlayer);
	fprintf(f, "P turn=%d player=%d calls=%d automoves=%d busy=%d ready=%d groups=%d\n", kGame.getGameTurn(), iPlayer, iCalls,
		kPlayer.isAutoMoves() ? 1 : 0, kPlayer.hasBusyUnit() ? 1 : 0, kPlayer.hasReadyUnit(true) ? 1 : 0, kPlayer.getNumSelectionGroups());
	int iLoop = 0;
	int iShown = 0;
	for (CvSelectionGroup* pGroup = kPlayer.firstSelectionGroup(&iLoop); pGroup != NULL && iShown < 40; pGroup = kPlayer.nextSelectionGroup(&iLoop))
	{
		const bool bUpd = pGroup->isUpdateNecessary();
		const bool bReady = bUpd && pGroup->readyToMove(true);
		const bool bBusy = pGroup->isBusy();
		if (!bReady && !bBusy)
		{
			continue;
		}
		iShown++;
		CvUnit* pHead = pGroup->getHeadUnit();
		CvSelectionGroupAI* pGroupAI = (CvSelectionGroupAI*)pGroup;
		const CLLNode<MissionData>* pMission = pGroup->headMissionQueueNode();
		CvAIGroup* pAIGroup = (pHead != NULL) ? pHead->getAIGroup() : NULL;
		const CvPlot* pMissionPlot = pGroupAI->AI_getMissionAIPlot();
		fprintf(f, "G id=%d units=%d ready=%d busy=%d upd=%d anymove=%d cargobusy=%d timer=%d activity=%d automate=%d mission=%d(%d,%d) queue=%d missionai=%d@%d,%d",
			pGroup->getID(), pGroup->getNumUnits(), bReady ? 1 : 0, bBusy ? 1 : 0, bUpd ? 1 : 0, pGroup->canAnyMove() ? 1 : 0,
			pGroup->isCargoBusy() ? 1 : 0, pGroup->getMissionTimer(), (int)pGroup->getActivityType(), (int)pGroup->getAutomateType(),
			(pMission != NULL) ? (int)pMission->m_data.eMissionType : -1, (pMission != NULL) ? pMission->m_data.iData1 : -1,
			(pMission != NULL) ? pMission->m_data.iData2 : -1, pGroup->getLengthMissionQueue(), (int)pGroupAI->AI_getMissionAIType(),
			(pMissionPlot != NULL) ? pMissionPlot->getX() : -1, (pMissionPlot != NULL) ? pMissionPlot->getY() : -1);
		if (pAIGroup != NULL)
		{
			fprintf(f, " aigroup=%d,type=%d,status=%d", pAIGroup->getID(), (int)pAIGroup->getGroupType(), pAIGroup->getMissionStatus());
		}
		bool bInCycle = false;
		for (CLLNode<int>* pC = kPlayer.headGroupCycleNode(); pC != NULL; pC = kPlayer.nextGroupCycleNode(pC))
		{
			if (pC->m_data == pGroup->getID()) { bInCycle = true; break; }
		}
		fprintf(f, " incycle=%d controlled=%d aicontrol=%d forceupdate=%d", bInCycle ? 1 : 0, ((CvSelectionGroupAI*)pGroup)->AI_isControlled() ? 1 : 0,
			(pHead != NULL && pHead->isAIControl()) ? 1 : 0, pGroup->isForceUpdate() ? 1 : 0);
		fprintf(f, "\n");
		int iU = 0;
		for (CLLNode<IDInfo>* pNode = pGroup->headUnitNode(); pNode != NULL && iU < 6; pNode = pGroup->nextUnitNode(pNode), ++iU)
		{
			CvUnit* pUnit = ::getUnit(pNode->m_data);
			if (pUnit == NULL)
			{
				fprintf(f, "  U (null)\n");
				continue;
			}
			const char* szAI = (pUnit->AI_getUnitAIType() >= 0 && pUnit->AI_getUnitAIType() < NUM_UNITAI_TYPES) ? GC.getUnitAIInfo(pUnit->AI_getUnitAIType()).getType() : "NONE";
			fprintf(f, "  U id=%d %s ai=%s at=%d,%d moves=%d/%d combat=%d dmg=%d cargo=%d transport=%d aigroup=%d\n",
				pUnit->getID(), GC.getUnitInfo(pUnit->getUnitType()).getType(), szAI, pUnit->getX(), pUnit->getY(),
				pUnit->movesLeft(), pUnit->maxMoves(), pUnit->isCombat() ? 1 : 0, pUnit->getDamage(), pUnit->getCargo(),
				(pUnit->getTransportUnit() != NULL) ? pUnit->getTransportUnit()->getID() : -1,
				(pUnit->getAIGroup() != NULL) ? pUnit->getAIGroup()->getID() : -1);
		}
	}
	fclose(f);
	g_iOracleStuckPlayer = iPlayer;   // trace the next frames of this player
	s_iOracleStuckLines = 400;
}

// Unit-class count check (2026-12-30, Oracle\unitcount.log): every limited unit class (max per player) of
// every player, the stored count (CvPlayer/CvTeam::getUnitClassCount) against the units the player really has.
void oracleUnitCountNote(const char* szFormat, ...)
{
	CvString szFile = gDLL->getModName(true);
	if (szFile.empty())
	{
		return;
	}
	szFile += "Oracle";
	CreateDirectoryA(szFile.c_str(), NULL);
	szFile += "\\unitcount.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f == NULL)
	{
		return;
	}
	va_list args;
	va_start(args, szFormat);
	vfprintf(f, szFormat, args);
	va_end(args);
	fprintf(f, "\n");
	fclose(f);
}

static void unitCountLogTurn()
{
	CvGame& kGame = GC.getGameINLINE();
	const int iNumClasses = GC.getNumUnitClassInfos();
	std::vector<int> aiReal(iNumClasses);
	std::vector<int> aiDelayed(iNumClasses);
	int iMismatch = 0;
	for (int iPlayer = 0; iPlayer < MAX_PLAYERS; ++iPlayer)
	{
		CvPlayer& kPlayer = GET_PLAYER((PlayerTypes)iPlayer);
		if (!kPlayer.isAlive())
		{
			continue;
		}
		std::fill(aiReal.begin(), aiReal.end(), 0);
		std::fill(aiDelayed.begin(), aiDelayed.end(), 0);
		int iLoop = 0;
		for (CvUnit* pUnit = kPlayer.firstUnit(&iLoop); pUnit != NULL; pUnit = kPlayer.nextUnit(&iLoop))
		{
			const int iClass = (int)pUnit->getUnitClassType();
			if (iClass >= 0 && iClass < iNumClasses)
			{
				aiReal[iClass]++;
				if (pUnit->isDelayedDeath())
				{
					aiDelayed[iClass]++;
				}
			}
		}
		for (int iClass = 0; iClass < iNumClasses; ++iClass)
		{
			if (GC.getUnitClassInfo((UnitClassTypes)iClass).getMaxPlayerInstances() <= 0)
			{
				continue;
			}
			const int iStored = kPlayer.getUnitClassCount((UnitClassTypes)iClass);
			if (iStored != aiReal[iClass])
			{
				iMismatch++;
				oracleUnitCountNote("X turn=%d player=%d class=%s max=%d stored=%d real=%d (dying %d) making=%d",
					kGame.getGameTurn(), iPlayer, GC.getUnitClassInfo((UnitClassTypes)iClass).getType(),
					GC.getUnitClassInfo((UnitClassTypes)iClass).getMaxPlayerInstances(), iStored, aiReal[iClass],
					aiDelayed[iClass], kPlayer.getUnitClassMaking((UnitClassTypes)iClass));
			}
		}
	}
	// Unit support (CvPlayer::m_iUnitSupportUsed): units that need it and are not garrisoned, plus queued orders.
	for (int iPlayer = 0; iPlayer < MAX_PLAYERS; ++iPlayer)
	{
		CvPlayer& kPlayer = GET_PLAYER((PlayerTypes)iPlayer);
		if (!kPlayer.isAlive())
		{
			continue;
		}
		std::map<int, int> mapByType;
		int iUnits = 0, iQueued = 0, iGarrisoned = 0, iDying = 0;
		int iLoop = 0;
		for (CvUnit* pUnit = kPlayer.firstUnit(&iLoop); pUnit != NULL; pUnit = kPlayer.nextUnit(&iLoop))
		{
			if (!GC.getUnitInfo(pUnit->getUnitType()).isCitySupportNeeded())
			{
				continue;
			}
			if (pUnit->isGarrision())
			{
				iGarrisoned++;
				continue;
			}
			iUnits++;
			mapByType[(int)pUnit->getUnitType()]++;
			if (pUnit->isDelayedDeath())
			{
				iDying++;
			}
		}
		for (CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
		{
			for (CLLNode<OrderData>* pNode = pCity->headOrderQueueNode(); pNode != NULL; pNode = pCity->nextOrderQueueNode(pNode))
			{
				if (pNode->m_data.eOrderType == ORDER_TRAIN && GC.getUnitInfo((UnitTypes)pNode->m_data.iData1).isCitySupportNeeded())
				{
					iQueued++;
				}
			}
		}
		const int iStored = kPlayer.getUnitSupportUsed();
		if (iStored != iUnits + iQueued || iPlayer == kGame.getActivePlayer())
		{
			CvString szTypes;
			for (std::map<int, int>::const_iterator it = mapByType.begin(); it != mapByType.end(); ++it)
			{
				szTypes += CvString::format(" %s=%d", GC.getUnitInfo((UnitTypes)it->first).getType(), it->second);
			}
			oracleUnitCountNote("%s turn=%d player=%d support stored=%d counted=%d (units %d + queued %d; garrisoned %d, dying %d) limit=%d%s",
				(iStored != iUnits + iQueued) ? "SUPPORT-MISMATCH" : "SUPPORT", kGame.getGameTurn(), iPlayer, iStored,
				iUnits + iQueued, iUnits, iQueued, iGarrisoned, iDying, kPlayer.getUnitSupportLimitTotal(), szTypes.c_str());
		}
	}
	oracleUnitCountNote("S turn=%d mismatches=%d", kGame.getGameTurn(), iMismatch);
}

void oracleLogLoad(bool bNewRandomSeedOption, unsigned long ulSavedSorenSeed)
{
	FILE* f = openLog();
	if (f == NULL)
	{
		return;
	}
	s_bHeaderWritten = false;   // a load inside the same session starts a new run
	s_bStrandedHeaderWritten = false;
	s_bIdleHeaderWritten = false;
	s_bOppHeaderWritten = false;
	s_idle.clear();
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
	idleLogTurn();
	oppLogTurn();
	unitCountLogTurn();
	coreProfWriteTurn(kGame.getGameTurn());
#ifdef PATH_COMPARE
	extern void corePathCompareWriteTurn(int iTurn);
	corePathCompareWriteTurn(kGame.getGameTurn());
#endif
}

#endif // ORACLE_LOG
