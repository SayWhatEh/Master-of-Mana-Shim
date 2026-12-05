#include "CvGameCoreDLL.h"
#include "CvGlobals.h"
#include "CvGameCoreUtils.h"
#include "CvCityAI.h"
#include "CvGameAI.h"
#include "CvPlot.h"
#include "CvArea.h"
#include "CvPlayerAI.h"
#include "CvTeamAI.h"
#include "CyCity.h"
#include "CyArgsList.h"
#include "CvInfos.h"
#include "FProfiler.h"

#include "CvDLLPythonIFaceBase.h"
#include "CvDLLInterfaceIFaceBase.h"
#include "CvDLLFAStarIFaceBase.h"

int CvCityAI::AI_specialistValueNew(SpecialistTypes eSpecialist)
{
	PROFILE_FUNC();

	int iValue=0;

	iValue+=AI_specialistGrowthValue(eSpecialist);
	iValue+=AI_specialistProductionValue(eSpecialist);
	iValue+=AI_specialistCommerceValue(eSpecialist);
	iValue+=AI_specialistGreatPersonValue(eSpecialist);
	iValue+=AI_specialistSpecializationValue(eSpecialist);
	iValue+=AI_specialistMiscValue(eSpecialist);
	if(AI_isEmphasizeGreatPeople())
	{
		iValue*=2;
	}
/*
	int iValueGrowth=AI_specialistGrowthValue(eSpecialist);
	iValue+=iValueGrowth;
	int iValueProduction=AI_specialistProductionValue(eSpecialist);
	iValue+=iValueProduction;
	int iValueCommerce=AI_specialistCommerceValue(eSpecialist);
	iValue+=iValueCommerce;
	int iValueGreatPerson=AI_specialistGreatPersonValue(eSpecialist);
	iValue+=iValueGreatPerson;
	int iValueSpecialization=AI_specialistSpecializationValue(eSpecialist);
	iValue+=iValueSpecialization;
	int iValueMisc=AI_specialistMiscValue(eSpecialist);
	iValue+=iValueMisc;
	if(AI_isEmphasizeGreatPeople())
	{
		iValue*=2;
	}
	if(isOOSLogging())
	{
		Turn:400,Player:0,CityID:32770,Specialist:Merchant,Growth:1000,Production:0,Commerce:400,GreatPerson:36,Specialization:0,Misc:0,Emphasize:0,Total:1436
		Turn:400,Player:0,CityID:32770,Specialist:Engineer,Growth:0,Production:750,Commerce:200,GreatPerson:45,Specialization:0,Misc:0,Emphasize:0,Total:995
		Turn:400,Player:0,CityID:32770,Specialist:Citizen,Growth:0,Production:500,Commerce:100,GreatPerson:0,Specialization:0,Misc:0,Emphasize:0,Total:600
		Turn:400,Player:0,CityID:32770,Specialist:Bard,Growth:0,Production:0,Commerce:200,GreatPerson:30,Specialization:0,Misc:0,Emphasize:0,Total:230
		Turn:400,Player:0,CityID:16385,Specialist:Sage,Growth:0,Production:0,Commerce:600,GreatPerson:189,Specialization:0,Misc:0,Emphasize:0,Total:789
		Turn:1,Player:6,CityID:8192,Specialist:Yeoman,Growth:1000,Production:400,Commerce:25,GreatPerson:60,Specialization:200,Misc:0,Emphasize:0,Total:1685
		Turn:2,Player:6,CityID:8192,Specialist:Priest,Growth:0,Production:0,Commerce:400,GreatPerson:60,Specialization:0,Misc:0,Emphasize:0,Total:460
		1 Food = AI_cityValue_Food(100 )
		1 Hammer = 200
		1 Culture = AI_commerceValue(2500)
		1 Commerce = AI_commerceValue(10000)

		oosLog("AISpecialist"
			,"Turn:%d,Player:%d,CityID:%d,City:%S,Specialist:%S,Growth:%d,Production:%d,Commerce:%d,GreatPerson:%d,Specialization:%d,Misc:%d,Emphasize:%d,Total:%d"
			,GC.getGameINLINE().getElapsedGameTurns()
			,getOwnerINLINE()
			,getID()
			,getName().c_str()
			,GC.getSpecialistInfo(eSpecialist).getDescription()
			,iValueGrowth
			,iValueProduction
			,iValueCommerce
			,iValueGreatPerson
			,iValueSpecialization
			,iValueMisc
			,AI_isEmphasizeGreatPeople()
			,iValue
		);
	}
	*/

	return iValue;
}

int CvCityAI::AI_specialistGrowthValue(SpecialistTypes eSpecialist)
{
	CvSpecialistInfo& kSpecialist=GC.getSpecialistInfo(eSpecialist);
	int iValue=0;

	if(GET_PLAYER(getOwnerINLINE()).isIgnoreFood())
	{
		return 0;
	}
	if(AI_avoidGrowth())
	{
		return 0;
	}

	iValue=kSpecialist.getYieldChange(YIELD_FOOD);
	iValue+=GET_PLAYER(getOwnerINLINE()).getSpecialistExtraYield(eSpecialist,YIELD_FOOD);
	iValue*=100;
	iValue*=100+getYieldRateModifier(YIELD_FOOD);
	iValue/=100;

	return AI_cityValue_Food(iValue);
}

int CvCityAI::AI_specialistProductionValue(SpecialistTypes eSpecialist)
{
	CvSpecialistInfo& kSpecialist=GC.getSpecialistInfo(eSpecialist);
	int iValue=0;

	iValue=kSpecialist.getYieldChange(YIELD_PRODUCTION);
	iValue+=GET_PLAYER(getOwnerINLINE()).getSpecialistExtraYield(eSpecialist,YIELD_PRODUCTION);
	iValue*=200;
	iValue*=100+getYieldRateModifier(YIELD_PRODUCTION);
	iValue/=100;

	return iValue;
}

int CvCityAI::AI_specialistCommerceValue(SpecialistTypes eSpecialist)
{
	CvPlayerAI& kPlayer=GET_PLAYER(getOwnerINLINE());
	CvSpecialistInfo& kSpecialist=GC.getSpecialistInfo(eSpecialist);
	int iValue=0;

	for(int iI=0;iI<GC.getNUM_COMMERCE_TYPES();iI++)
	{
		int iTempValue = kSpecialist.getCommerceChange((CommerceTypes)iI);
		iTempValue += kPlayer.getSpecialistExtraCommerce((CommerceTypes)iI);
		iTempValue += kPlayer.getSpecialistTypeExtraCommerce(eSpecialist,(CommerceTypes)iI);

		if(iI == COMMERCE_CULTURE) {
			iTempValue *= 25;
		}
		else {
			iTempValue *= 100;	//at the moment Rate any Commerce equal
		}
		
		iValue += AI_commerceValue((CommerceTypes)iI,iTempValue);
	}

	return iValue;
}

int CvCityAI::AI_specialistGreatPersonValue(SpecialistTypes eSpecialist)
{
	CvSpecialistInfo& kSpecialist=GC.getSpecialistInfo(eSpecialist);
	int iValue=0;

	if(kSpecialist.getGreatPeopleUnitClass()==NO_UNITCLASS)
	{
		return 0;
	}
	iValue=kSpecialist.getGreatPeopleRateChange();
	iValue*=10;
	iValue*=100+getGreatPeopleUnitProgress((UnitTypes)GC.getUnitClassInfo((UnitClassTypes)kSpecialist.getGreatPeopleUnitClass()).getDefaultUnitIndex())*10+getGreatPeopleRateModifier();
	iValue/=100;

	iValue=std::min(iValue,300);

	return iValue;
}

int CvCityAI::AI_specialistSpecializationValue(SpecialistTypes eSpecialist)
{
	CvSpecialistInfo& kSpecialist=GC.getSpecialistInfo(eSpecialist);
	int iValue = 0;

	//change value based if city can grow...
	//SpyFanatic: prioritize Yeoman when enabled
	if(eSpecialist==GC.getSPECIALIST_YEOMAN())
	{
		return 200;
	}

	//SpyFanatic: use AI_getCitySpecialization
	if(eSpecialist==GC.getSPECIALIST_MERCHANT())
	{
		if(AI_getCitySpecialization() == CITYSPECIALIZATION_GOLD)
		{
			return 200;
		}
	}

	if(eSpecialist == GC.getSPECIALIST_SCIENTIST())
	{
		//if(getCommerceRate(COMMERCE_RESEARCH) || getCommerceRate(COMMERCE_ARCANE) > 30)
		{
			if(AI_getCitySpecialization() == CITYSPECIALIZATION_RESEARCH)
			{
				return 200;
			}
			if(AI_getCitySpecialization() == CITYSPECIALIZATION_ARCANE)
			{
				return 200;
			}
		}
	}

	if(eSpecialist == GC.getSPECIALIST_ARTIST())
	{
		if(AI_getCitySpecialization() == CITYSPECIALIZATION_CULTURE)
		{
			return 200;
		}
	}

	if(eSpecialist == GC.getSPECIALIST_PRIEST())
	{
		if(AI_getCitySpecialization() == CITYSPECIALIZATION_FAITH)
		{
			return 200;
		}
	}

	if(eSpecialist == GC.getSPECIALIST_ENGINEER())
	{
		if(AI_getCitySpecialization() == CITYSPECIALIZATION_MILITARY)
		{
			return 200;
		}
	}

	//disable CIty Specialization
	return iValue;
	//disable CIty Specialization

	if(eSpecialist==GC.getSPECIALIST_MERCHANT())
	{
		if(getCitySpecializationLevel(CITYSPECIALIZATION_GOLD)*10<getCommerceRate(COMMERCE_GOLD))
		{
			return 200;
		}
	}

	if(eSpecialist == GC.getSPECIALIST_SCIENTIST())
	{
		if(getCommerceRate(COMMERCE_RESEARCH) || getCommerceRate(COMMERCE_ARCANE) > 30) {
			if(getCitySpecializationLevel(CITYSPECIALIZATION_RESEARCH)*10<getCommerceRate(COMMERCE_RESEARCH))
			{
				return 200;
			}
			if(getCitySpecializationLevel(CITYSPECIALIZATION_ARCANE)*10 < getCommerceRate(COMMERCE_ARCANE))
			{
				return 200;
			}
		}
	}

	if(eSpecialist == GC.getSPECIALIST_ARTIST())
	{
		if(getCitySpecializationLevel(CITYSPECIALIZATION_CULTURE)*10<getCommerceRate(COMMERCE_CULTURE))
		{
			return 0;
		}
	}

	if(eSpecialist == GC.getSPECIALIST_PRIEST())
	{
		if(getCitySpecializationLevel(CITYSPECIALIZATION_FAITH)*10<getCommerceRate(COMMERCE_FAITH))
		{
			return 200;
		}
	}

	if(eSpecialist == GC.getSPECIALIST_ENGINEER()) {
		if(getYieldRate(YIELD_METAL) > 20
		|| getYieldRate(YIELD_LEATHER) > 20
		|| getYieldRate(YIELD_STONE) > 20
		|| getYieldRate(YIELD_LUMBER) > 20) {
			if(getCitySpecializationLevel(CITYSPECIALIZATION_METAL)*10 < getYieldRate(YIELD_METAL)) {
				return 200;
			}

			if(getCitySpecializationLevel(CITYSPECIALIZATION_LEATHER)*10 < getYieldRate(YIELD_LEATHER))  {
				return 200;
			}

			if(getCitySpecializationLevel(CITYSPECIALIZATION_STONE)*10 < getYieldRate(YIELD_STONE))  {
				return 200;
			}

			if(getCitySpecializationLevel(CITYSPECIALIZATION_LUMBER)*10 < getYieldRate(YIELD_LUMBER)) {
				return 200;
			}
		}
	}

	return iValue;
}

int CvCityAI::AI_specialistMiscValue(SpecialistTypes eSpecialist)
{
	int iValue=0;

	return iValue;
}

// PlotValue
// Should scale similar to SpecialistValue
int CvCityAI::AI_plotValue_Food(CvPlot* pPlot)
{
	int iValue=0;
	iValue+=pPlot->getYield(YIELD_FOOD);

	iValue*=100;
	iValue*=100+this->getYieldRateModifier(YIELD_FOOD);
	iValue/=100;

	return AI_cityValue_Food(iValue);
}

int CvCityAI::AI_cityValue_Food(int iFoodAmount)
{
	bool bAvoidGrowth=AI_avoidGrowth();
	bool bCanGrow=(happyLevel()>unhappyLevel() && healthRate()==0);
	int iPopulation=getPopulation();
	int iFoodPerPopulationNeeded = GC.getFOOD_CONSUMPTION_PER_POPULATION() + GET_PLAYER(getOwnerINLINE()).getFoodPerPopulationModifier();  //adjust for Sacrifice the Weak/Slavery
	int iFoodDifference=foodDifference();
	int iFoodTargetForAlreadyDistributedPopulation=-foodConsumption()+iFoodPerPopulationNeeded*(iPopulation-extraPopulation());
	if(bCanGrow)
		iFoodTargetForAlreadyDistributedPopulation+=10;

	//we REALLY need Food or else we starve...
	if(iFoodDifference<iFoodTargetForAlreadyDistributedPopulation 
		|| (getFood()<10 && iFoodDifference<0))
	{
		return iFoodAmount*10;
	}
	else if(AI_isEmphasizeYield(YIELD_FOOD) || isFoodProduction())
	{
		return iFoodAmount*4;
	}
	else if(!bAvoidGrowth)
	{
		return (iFoodAmount*5)/2;
	}
	else if(foodDifference()>0)
	{
		return 0;
	}
	else if(foodDifference()>-(iFoodPerPopulationNeeded*extraPopulation())/100)
	{
		return iFoodAmount/4;
	}

	return (iFoodAmount*3)/2;
}

int CvCityAI::AI_plotValue_Production(CvPlot* pPlot)
{
	int iValue = 0;
	iValue += pPlot->getYield(YIELD_PRODUCTION);

	iValue *= 200;
	iValue *= 100+getYieldRateModifier(YIELD_PRODUCTION);
	iValue /= 100;

	if(AI_getCitySpecialization()==CITYSPECIALIZATION_MILITARY)
		iValue *= 2;

	if(AI_isEmphasizeYield(YIELD_PRODUCTION))
	{
		iValue *= 3;
	}

	return iValue;
}

int CvCityAI::AI_plotValue_Commerce(CvPlot* pPlot)
{
	int iCommerceAmount=pPlot->getYield(YIELD_COMMERCE);
	int iValue=0;

	iCommerceAmount*=100;
	iCommerceAmount*=100+getYieldRateModifier(YIELD_COMMERCE);
	iCommerceAmount/=100;

	for(int iI=0;iI<GC.getNUM_COMMERCE_TYPES();iI++)
	{
		iValue+=AI_commerceValue((CommerceTypes)iI,getCommerceFromPercent((CommerceTypes)iI,iCommerceAmount));
	}

	if(AI_isEmphasizeYield(YIELD_COMMERCE))
	{
		iValue*=3;
	}

	return iValue;
}

int CvCityAI::AI_plotValue_Misc(CvPlot* pPlot)
{
	int iValue = 0;

	if(pPlot->getImprovementType() != NO_IMPROVEMENT)
	{
		if(GC.getImprovementInfo(pPlot->getImprovementType()).getImprovementUpgrade() != NO_IMPROVEMENT)
		{
			iValue += 400;
		}
	}

	for(int i = YIELD_COMMERCE + 1; i < NUM_YIELD_TYPES; ++i) {
		iValue += pPlot->getYield((YieldTypes)i) * 100;
	}

	return iValue;
}


int CvCityAI::AI_plotValueNew(CvPlot* pPlot)
{
	int iValue=0;
	iValue+=AI_plotValue_Food(pPlot);
	iValue+=AI_plotValue_Production(pPlot);
	iValue+=AI_plotValue_Commerce(pPlot);
	iValue+=AI_plotValue_Misc(pPlot);

	return iValue;
}

//iValue is Commerce Times 100
int CvCityAI::AI_commerceValue(CommerceTypes eCommerce, int iValue)
{
	int iTempValue=iValue;
	iTempValue*=100+getCommerceRateModifier(eCommerce);
	iTempValue/=100;

	if(eCommerce==COMMERCE_GOLD)
	{
		if(GET_PLAYER(getOwnerINLINE()).getStrikeTurns()>0)
		{
			iTempValue*=5;
		}
	}

	if(AI_getCitySpecialization()==CITYSPECIALIZATION_GOLD && eCommerce==COMMERCE_GOLD)
	{
		iTempValue*=2;
	}

	if(AI_getCitySpecialization()==CITYSPECIALIZATION_RESEARCH && eCommerce==COMMERCE_RESEARCH)
	{
		iTempValue*=2;
	}

	if(AI_getCitySpecialization()==CITYSPECIALIZATION_CULTURE && eCommerce==COMMERCE_CULTURE)
	{
		iTempValue*=2;
	}

	return iTempValue;
}
