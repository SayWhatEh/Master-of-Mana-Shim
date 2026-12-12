//  $Header: //depot/main/Civilization4/CvGameCoreDLL/CvStructs.cpp#3 $
//------------------------------------------------------------------------------------------------
//
//  ***************** CIV4 GAME ENGINE   ********************
//
//! \file		CvStructs.cpp
//! \author		Multiple
//! \brief		Implementation of basic Civ4 structures
//
//------------------------------------------------------------------------------------------------
//  Copyright (c) 2005 Firaxis Games, Inc. All rights reserved.
//------------------------------------------------------------------------------------------------

#include "CvGameCoreDLL.h"
#include "CvUnit.h"
//#include "CvStructs.h"

int EventTriggeredData::getID() const
{
	return m_iId;
}

void EventTriggeredData::setID(int iID)
{
	m_iId = iID;
}

void EventTriggeredData::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read(&m_iId);
	pStream->Read((int*)&m_eTrigger);
	pStream->Read(&m_iTurn);
	pStream->Read((int*)&m_ePlayer);
	pStream->Read(&m_iCityId);
	pStream->Read(&m_iPlotX);
	pStream->Read(&m_iPlotY);
	pStream->Read(&m_iUnitId);
	pStream->Read((int*)&m_eOtherPlayer);
	pStream->Read(&m_iOtherPlayerCityId);
	pStream->Read((int*)&m_eReligion);
	pStream->Read((int*)&m_eCorporation);
	pStream->Read((int*)&m_eBuilding);
	pStream->ReadString(exeOut(m_szText));
	pStream->ReadString(exeOut(m_szGlobalText));
}

void EventTriggeredData::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(m_iId);
	pStream->Write(m_eTrigger);
	pStream->Write(m_iTurn);
	pStream->Write(m_ePlayer);
	pStream->Write(m_iCityId);
	pStream->Write(m_iPlotX);
	pStream->Write(m_iPlotY);
	pStream->Write(m_iUnitId);
	pStream->Write(m_eOtherPlayer);
	pStream->Write(m_iOtherPlayerCityId);
	pStream->Write(m_eReligion);
	pStream->Write(m_eCorporation);
	pStream->Write(m_eBuilding);
	pStream->WriteString(exeStr(m_szText));
	pStream->WriteString(exeStr(m_szGlobalText));
}

int VoteSelectionData::getID() const
{
	return iId;
}

void VoteSelectionData::setID(int iID)
{
	iId = iID;
}

void VoteSelectionData::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read(&iId);
	pStream->Read((int*)&eVoteSource);
	int iSize;
	pStream->Read(&iSize);
	for (int i = 0; i < iSize; ++i)
	{
		VoteSelectionSubData kData;
		pStream->Read((int*)&kData.eVote);
		pStream->Read((int*)&kData.ePlayer);
		pStream->Read(&kData.iCityId);
		pStream->Read((int*)&kData.eOtherPlayer);
		pStream->ReadString(kData.szText);
		aVoteOptions.push_back(kData);
	}
}

void VoteSelectionData::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(iId);
	pStream->Write(eVoteSource);
	pStream->Write(aVoteOptions.size());
	for (std::vector<VoteSelectionSubData>::iterator it = aVoteOptions.begin(); it != aVoteOptions.end(); ++it)
	{
		pStream->Write((*it).eVote);
		pStream->Write((*it).ePlayer);
		pStream->Write((*it).iCityId);
		pStream->Write((*it).eOtherPlayer);
		pStream->WriteString((*it).szText);
	}
}

int VoteTriggeredData::getID() const
{
	return iId;
}

void VoteTriggeredData::setID(int iID)
{
	iId = iID;
}

void VoteTriggeredData::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read(&iId);
	pStream->Read((int*)&eVoteSource);
	pStream->Read((int*)&kVoteOption.eVote);
	pStream->Read((int*)&kVoteOption.ePlayer);
	pStream->Read(&kVoteOption.iCityId);
	pStream->Read((int*)&kVoteOption.eOtherPlayer);
	pStream->ReadString(kVoteOption.szText);
}

void VoteTriggeredData::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(iId);
	pStream->Write(eVoteSource);
	pStream->Write(kVoteOption.eVote);
	pStream->Write(kVoteOption.ePlayer);
	pStream->Write(kVoteOption.iCityId);
	pStream->Write(kVoteOption.eOtherPlayer);
	pStream->WriteString(kVoteOption.szText);
}

void PlotExtraYield::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read(&m_iX);
	pStream->Read(&m_iY);
	m_aeExtraYield.clear();
	for (int i = 0; i < NUM_YIELD_TYPES; ++i)
	{
		int iYield;
		pStream->Read(&iYield);
		m_aeExtraYield.push_back(iYield);
	}
}

void PlotExtraYield::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(m_iX);
	pStream->Write(m_iY);
	for (int i = 0; i < NUM_YIELD_TYPES; ++i)
	{
		pStream->Write(m_aeExtraYield[i]);
	}
}

void PlotExtraCost::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read(&m_iX);
	pStream->Read(&m_iY);
	pStream->Read(&m_iCost);
}

void PlotExtraCost::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(m_iX);
	pStream->Write(m_iY);
	pStream->Write(m_iCost);
}

void BuildingYieldChange::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read((int*)&eBuildingClass);
	pStream->Read((int*)&eYield);
	pStream->Read(&iChange);
}

void BuildingYieldChange::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(eBuildingClass);
	pStream->Write(eYield);
	pStream->Write(iChange);
}

void BuildingCommerceChange::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read((int*)&eBuildingClass);
	pStream->Read((int*)&eCommerce);
	pStream->Read(&iChange);
}

/*************************************************************************************************/
/**	Change Building Bonuses  Snarko                                   					        **/
/**																								**/
/**						                                            							**/
/*************************************************************************************************/
void BuildingBonusChange::read(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Read((int*)&eBuildingClass);
	pStream->Read((int*)&eBonus);
	pStream->Read(&iChange);
}

void BuildingBonusChange::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(eBuildingClass);
	pStream->Write(eBonus);
	pStream->Write(iChange);
}
/*************************************************************************************************/
/**	END Change Building Bonuses	                                        						**/
/*************************************************************************************************/

void BuildingCommerceChange::write(FDataStreamBase* pStream)
{
	pStream = coreStream(pStream); CoreStreamScope coreStreamScope_(pStream);   // the exe may pass its own stream (Phase 4.3)
	pStream->Write(eBuildingClass);
	pStream->Write(eCommerce);
	pStream->Write(iChange);
}

void checkBattleUnitType(BattleUnitTypes unitType)
{
	FAssertMsg((unitType >= 0) && (unitType < BATTLE_UNIT_COUNT), "[Jason] Invalid battle unit type.");
}

CvBattleRound::CvBattleRound() :
	m_iWaveSize(0),
	m_bRangedRound(false)
{
	m_aNumKilled[BATTLE_UNIT_ATTACKER] = m_aNumKilled[BATTLE_UNIT_DEFENDER] = 0;
	m_aNumAlive[BATTLE_UNIT_ATTACKER] = m_aNumAlive[BATTLE_UNIT_DEFENDER] = 0;
}

bool CvBattleRound::isValid() const
{
	bool bValid = true;

	// Valid if no more than the wave size was killed, and didn't kill more attackers than were defenders or vv.
	bValid &= (m_aNumKilled[BATTLE_UNIT_ATTACKER] + m_aNumKilled[BATTLE_UNIT_DEFENDER] <= m_iWaveSize);
	bValid &= (m_aNumKilled[BATTLE_UNIT_ATTACKER] <= m_aNumAlive[BATTLE_UNIT_DEFENDER]);
	bValid &= (m_aNumKilled[BATTLE_UNIT_DEFENDER] <= m_aNumAlive[BATTLE_UNIT_ATTACKER]);
	return bValid;
}

bool CvBattleRound::isRangedRound() const
{
	return m_bRangedRound;
}

void CvBattleRound::setRangedRound(bool value)
{
	m_bRangedRound = value;
}

int CvBattleRound::getWaveSize() const
{
	return m_iWaveSize;
}

void CvBattleRound::setWaveSize(int size)
{
	m_iWaveSize = size;
}

int CvBattleRound::getNumKilled(BattleUnitTypes unitType) const
{
	checkBattleUnitType(unitType);
	return m_aNumKilled[unitType];
}

void CvBattleRound::setNumKilled(BattleUnitTypes unitType, int value)
{
	checkBattleUnitType(unitType);
	m_aNumKilled[unitType] = value;
}

void CvBattleRound::addNumKilled(BattleUnitTypes unitType, int increment)
{
	checkBattleUnitType(unitType);
	m_aNumKilled[unitType] += increment;
}

int CvBattleRound::getNumAlive(BattleUnitTypes unitType) const
{
	checkBattleUnitType(unitType);
	return m_aNumAlive[unitType];
}

void CvBattleRound::setNumAlive(BattleUnitTypes unitType, int value)
{
	checkBattleUnitType(unitType);
	m_aNumAlive[unitType] = value;
}

//------------------------------------------------------------------------------------------------
// FUNCTION:    CvMissionDefinition::CvMissionDefinition
//! \brief      Default constructor.
//------------------------------------------------------------------------------------------------
CvMissionDefinition::CvMissionDefinition() :
	m_fMissionTime(0.0f),
	m_eMissionType(NO_MISSION),
	m_pPlot(NULL)
{
	for(int i=0;i<BATTLE_UNIT_COUNT;i++)
		m_aUnits[i] = NULL;
}

MissionTypes CvMissionDefinition::getMissionType() const
{
	return m_eMissionType;
}

void CvMissionDefinition::setMissionType(MissionTypes missionType)
{
	m_eMissionType = missionType;
}

float CvMissionDefinition::getMissionTime() const
{
	return m_fMissionTime;
}

void CvMissionDefinition::setMissionTime(float time)
{
	m_fMissionTime = time;
}

CvUnit *CvMissionDefinition::getUnit(BattleUnitTypes unitType) const
{
	checkBattleUnitType(unitType);
	return m_aUnits[unitType];
}

void CvMissionDefinition::setUnit(BattleUnitTypes unitType, CvUnit *unit)
{
	checkBattleUnitType(unitType);
	m_aUnits[unitType] = unit;
}

const CvPlot *CvMissionDefinition::getPlot() const
{
	return m_pPlot;
}

void CvMissionDefinition::setPlot(const CvPlot *plot)
{
	m_pPlot = plot;
}

//------------------------------------------------------------------------------------------------
// FUNCTION:    CvBattleDefinition::CvBattleDefinition
//! \brief      Constructor.
//------------------------------------------------------------------------------------------------
CvBattleDefinition::CvBattleDefinition() :
	m_bAdvanceSquare(false),
	CvMissionDefinition()
{
	m_fMissionTime = 0.0f;
	m_eMissionType = MISSION_BEGIN_COMBAT;
	m_iNumMeleeRounds = 0;
	m_iNumRangedRounds = 0;

	for(int i=0;i<BATTLE_UNIT_COUNT;i++)
	{
		m_aUnits[i] = NULL;
		m_aFirstStrikes[i] = 0;
		for(int j=0;j<BATTLE_TIME_COUNT;j++)
			m_aDamage[i][j] = 0;
	}
}

//------------------------------------------------------------------------------------------------
// FUNCTION:    CvBattleDefinition::CvBattleDefinition
//! \brief      Copy constructor
//! \param      kCopy The object to copy
//------------------------------------------------------------------------------------------------
CvBattleDefinition::CvBattleDefinition( const CvBattleDefinition & kCopy ) :
	m_bAdvanceSquare( kCopy.m_bAdvanceSquare )
{
	m_fMissionTime = kCopy.m_fMissionTime;
	m_eMissionType = MISSION_BEGIN_COMBAT;
	m_iNumMeleeRounds = kCopy.m_iNumMeleeRounds;
	m_iNumRangedRounds = kCopy.m_iNumRangedRounds;

	for(int i=0;i<BATTLE_UNIT_COUNT;i++)
	{
		m_aUnits[i] = kCopy.m_aUnits[i];
		m_aFirstStrikes[i] = kCopy.m_aFirstStrikes[i];
		for(int j=0;j<BATTLE_TIME_COUNT;j++)
			m_aDamage[i][j] = kCopy.m_aDamage[i][j];
	}

	m_aBattleRounds.assign(kCopy.m_aBattleRounds.begin(), kCopy.m_aBattleRounds.end());
}

int CvBattleDefinition::getDamage(BattleUnitTypes unitType, BattleTimeTypes timeType) const
{
	checkBattleUnitType(unitType);
	checkBattleTimeType(timeType);
	return m_aDamage[unitType][timeType];
}

void CvBattleDefinition::setDamage(BattleUnitTypes unitType, BattleTimeTypes timeType, int damage)
{
	checkBattleUnitType(unitType);
	checkBattleTimeType(timeType);
	m_aDamage[unitType][timeType] = damage;
}

void CvBattleDefinition::addDamage(BattleUnitTypes unitType, BattleTimeTypes timeType, int increment)
{
	checkBattleUnitType(unitType);
	checkBattleTimeType(timeType);
	m_aDamage[unitType][timeType] += increment;
}

int CvBattleDefinition::getFirstStrikes(BattleUnitTypes unitType) const
{
	checkBattleUnitType(unitType);
	return m_aFirstStrikes[unitType];
}

void CvBattleDefinition::setFirstStrikes(BattleUnitTypes unitType, int firstStrikes)
{
	checkBattleUnitType(unitType);
	m_aFirstStrikes[unitType] = firstStrikes;
}

void CvBattleDefinition::addFirstStrikes(BattleUnitTypes unitType, int increment)
{
	checkBattleUnitType(unitType);
	m_aFirstStrikes[unitType] += increment;
}

bool CvBattleDefinition::isAdvanceSquare() const
{
	return m_bAdvanceSquare;
}

void CvBattleDefinition::setAdvanceSquare(bool advanceSquare)
{
	m_bAdvanceSquare = advanceSquare;
}

int CvBattleDefinition::getNumRangedRounds() const
{
	return m_iNumRangedRounds;
}

void CvBattleDefinition::setNumRangedRounds(int count)
{
	m_iNumRangedRounds = count;
}

void CvBattleDefinition::addNumRangedRounds(int increment)
{
	m_iNumRangedRounds += increment;
}

int CvBattleDefinition::getNumMeleeRounds() const
{
	return m_iNumMeleeRounds;
}

void CvBattleDefinition::setNumMeleeRounds(int count)
{
	m_iNumMeleeRounds = count;
}

void CvBattleDefinition::addNumMeleeRounds(int increment)
{
	m_iNumMeleeRounds += increment;
}

int CvBattleDefinition::getNumBattleRounds() const
{
	return m_aBattleRounds.size();
}

void CvBattleDefinition::clearBattleRounds()
{
	m_aBattleRounds.clear();
}

CvBattleRound &CvBattleDefinition::getBattleRound(int index)
{
	checkBattleRound(index);
	return m_aBattleRounds[index];
}

const CvBattleRound &CvBattleDefinition::getBattleRound(int index) const
{
	checkBattleRound(index);
	return m_aBattleRounds[index];
}

void CvBattleDefinition::addBattleRound(const CvBattleRound &round)
{
	m_aBattleRounds.push_back(round);
}

void CvBattleDefinition::setBattleRound(int index, const CvBattleRound &round)
{
	m_aBattleRounds.assign(index, round);
}

void CvBattleDefinition::checkBattleTimeType(BattleTimeTypes timeType) const
{
	FAssertMsg((timeType >= 0) && (timeType < BATTLE_TIME_COUNT), "[Jason] Invalid battle time type.");
}

void CvBattleDefinition::checkBattleRound(int index) const
{
	FAssertMsg((index >= 0) && (index < (int)m_aBattleRounds.size()), "[Jason] Invalid battle round index.");
}

//------------------------------------------------------------------------------------------------
// FUNCTION:    CvAirMissionDefinition::CvAirMissionDefinition
//! \brief      Constructor
//------------------------------------------------------------------------------------------------
CvAirMissionDefinition::CvAirMissionDefinition() :
	CvMissionDefinition()
{
	m_fMissionTime = 0.0f;
	m_eMissionType = MISSION_AIRPATROL;
}

//------------------------------------------------------------------------------------------------
// FUNCTION:    CvAirMissionDefinition::CvAirMissionDefinition
//! \brief      Copy constructor
//! \param      kCopy The object to copy
//------------------------------------------------------------------------------------------------
CvAirMissionDefinition::CvAirMissionDefinition( const CvAirMissionDefinition & kCopy )
{
	m_fMissionTime = kCopy.m_fMissionTime;
	m_eMissionType = kCopy.m_eMissionType;
	m_pPlot = kCopy.m_pPlot;

	for(int i=0;i<BATTLE_UNIT_COUNT;i++)
	{
		m_aDamage[i] = kCopy.m_aDamage[i];
		m_aUnits[i] = kCopy.m_aUnits[i];
	}
}

int CvAirMissionDefinition::getDamage(BattleUnitTypes unitType) const
{
	checkBattleUnitType(unitType);
	return m_aDamage[unitType];
}

void CvAirMissionDefinition::setDamage(BattleUnitTypes unitType, int damage)
{
	checkBattleUnitType(unitType);
	m_aDamage[unitType] = damage;
}

bool CvAirMissionDefinition::isDead(BattleUnitTypes unitType) const
{
	checkBattleUnitType(unitType);
	FAssertMsg(getUnit(unitType) != NULL, "[Jason] Invalid battle unit type.");
	if(getDamage(unitType) >= getUnit(unitType)->maxHitPoints())
		return true;
	else
		return false;
}

PBGameSetupData::PBGameSetupData()
{
	for (int i = 0; i < NUM_GAMEOPTION_TYPES; i++)
	{
		abOptions.push_back(false);
	}
	for (int i = 0; i < NUM_MPOPTION_TYPES; i++)
	{
		abMPOptions.push_back(false);
	}
}

void TargetUnitSpellInfo::calculateSpellDamage(CvUnit* attacker, CvUnit* target, CvSpellInfo& kSpell, CvPlot* targetPlot) {
	iDmg = kSpell.getDamage() * 10 +
		(GET_PLAYER(attacker->getOwner()).getBonusSpellDamage(attacker->getMissionSpell()) > 0 ? (GET_PLAYER(attacker->getOwner()).getBonusSpellDamage(attacker->getMissionSpell()) * 10) : 0);
	totalDamage = iDmg + (kSpell.getDamageType() != DAMAGE_PHYSICAL ? attacker->getSpellDamageModify() : 0);
	resistance = (target->getUnitInfo().getTier() - 1) * 10 + target->getDamageTypeResist((DamageTypes)kSpell.getDamageType()) + target->getLevel() + target->getCityResistance();

	groupMemberAdjustment = attacker->isFlamingArrows() ? totalDamage - resistance : target->getSpellDamageGroupAdjustment((totalDamage - resistance) * 10) / 100;

	int maxDamageTotal = groupMemberAdjustment * 3;
	maxDamageTotalCap = 0;
	lowDamageCap = 0;

	if (groupMemberAdjustment + target->getDamage() > kSpell.getDamageLimit()) {
		lowDamageCap = groupMemberAdjustment + target->getDamage() - kSpell.getDamageLimit();
	}

	if (maxDamageTotal + target->getDamage() > kSpell.getDamageLimit())
		maxDamageTotalCap = maxDamageTotal + target->getDamage() - kSpell.getDamageLimit();

	int critChanceTotal = attacker->getSpellCritChance(kSpell);
	int expectedDamageTotal = std::min(kSpell.getDamageLimit(), std::max(0, (int)(groupMemberAdjustment - lowDamageCap + ((maxDamageTotal - maxDamageTotalCap - groupMemberAdjustment + lowDamageCap) * (critChanceTotal / 100.0)))));

	resistChance = target->getResistChance(attacker, (SpellTypes)attacker->getMissionSpell());

	nonAdjustedResistChance = GC.getDefineINT("SPELL_RESIST_CHANCE_BASE");
	nonAdjustedResistChance += target->getLevel() * 5;
	nonAdjustedResistChance += target->getResist();
	nonAdjustedResistChance += attacker->getResistModify();
	nonAdjustedResistChance += GC.getSpellInfo((SpellTypes)attacker->getMissionSpell()).getResistModify();
	nonAdjustedResistChance += GET_PLAYER(target->getOwnerINLINE()).getResistModify();
	nonAdjustedResistChance += GET_PLAYER(attacker->getOwnerINLINE()).getResistEnemyModify();

	CvPlot* pAdjacentPlot;
	totalUnitsAffectedBySecondaryDamage = 0;
	totalDamageExpectedInflictedBySecondaryDamage = 0;
	if (kSpell.getTriggerSecondaryPlotChance() > 0)
	{
		for (int iI = 0; iI < NUM_DIRECTION_TYPES; ++iI)
		{
			pAdjacentPlot = plotDirection(targetPlot->getX_INLINE(), targetPlot->getY_INLINE(), ((DirectionTypes)iI));

			if (pAdjacentPlot != NULL && pAdjacentPlot->isVisible(attacker->getTeam(), false) && attacker->castDamage((SpellTypes)attacker->getMissionSpell(), targetPlot, true) > 0)
			{
				CLLNode<IDInfo>* pUnitNode;
				pUnitNode = pAdjacentPlot->headUnitNode();
				CvUnit* targetAdjacent;

				while (pUnitNode != NULL)
				{
					targetAdjacent = ::getUnit(pUnitNode->m_data);
					pUnitNode = pAdjacentPlot->nextUnitNode(pUnitNode);
					if (pAdjacentPlot->getNumVisibleEnemyDefenders(attacker) > 0 && targetAdjacent->isEnemy(attacker->getTeam(), pAdjacentPlot)) {
						int iDmg = kSpell.getDamage() * 10 +
							(GET_PLAYER(attacker->getOwner()).getBonusSpellDamage(attacker->getMissionSpell()) > 0 ? (GET_PLAYER(attacker->getOwner()).getBonusSpellDamage(attacker->getMissionSpell()) * 10) : 0);
						int totalDamage = iDmg + (kSpell.getDamageType() != DAMAGE_PHYSICAL ? attacker->getSpellDamageModify() : 0);
						int iResistance = (targetAdjacent->getUnitInfo().getTier() - 1) * 10 + targetAdjacent->getDamageTypeResist((DamageTypes)kSpell.getDamageType()) + targetAdjacent->getLevel() + targetAdjacent->getCityResistance();
						int groupMemberAdjustment = attacker->isFlamingArrows() ? (totalDamage - iResistance) : targetAdjacent->getSpellDamageGroupAdjustment((totalDamage - iResistance) * 10) / 100;

						int maxDamageTotal = groupMemberAdjustment * 3;
						int maxDamageTotalCap = 0;

						if (maxDamageTotal + target->getDamage() > kSpell.getDamageLimit())
							maxDamageTotalCap = maxDamageTotal + target->getDamage() - kSpell.getDamageLimit();

						int critChanceTotal = attacker->getSpellCritChance(kSpell);
						int expectedDamageTotal = std::min(kSpell.getDamageLimit(), std::max(0, (int)(groupMemberAdjustment - lowDamageCap + ((maxDamageTotal - maxDamageTotalCap - groupMemberAdjustment) * (critChanceTotal / 100.0)))));

						totalDamageExpectedInflictedBySecondaryDamage += (kSpell.getTriggerSecondaryPlotChance() * (expectedDamageTotal));
					}
				}

				totalUnitsAffectedBySecondaryDamage += pAdjacentPlot->getNumVisibleEnemyDefenders(attacker);
			}
		}
	}
	totalDamageExpectedInflictedBySecondaryDamage /= 100;

	lowDamage = std::max(0, groupMemberAdjustment - lowDamageCap);
	expectedDamage = expectedDamageTotal;
	highDamage = std::max(0, maxDamageTotal - maxDamageTotalCap);
}
