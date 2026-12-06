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
}

#endif // ORACLE_LOG
