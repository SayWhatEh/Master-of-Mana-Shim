#pragma once

#ifndef _CYMESSAGECONTROL_H
#define _CYMESSAGECONTROL_H

#if CORE_BOOST   // the shim implements these (shim/pybind/manual.cpp)
#include <boost/python/list.hpp>
#endif
#if CORE_BOOST   // the shim implements these (shim/pybind/manual.cpp)
#include <boost/python/tuple.hpp>
#endif
#if CORE_BOOST   // the shim implements these (shim/pybind/manual.cpp)
namespace python = boost::python;
#endif

class CyMessageControl
{
public:
	void sendPushOrder(int iCityID, int eOrder, int iData, bool bAlt, bool bShift, bool bCtrl);
	void sendDoTask(int iCity, int eTask, int iData1, int iData2, bool bOption, bool bAlt, bool bShift, bool bCtrl);
	void sendTurnComplete();
#if CORE_BOOST   // the shim implements these (shim/pybind/manual.cpp)
	void sendUpdateCivics(boost::python::list& iCivics);
#endif
	void sendResearch(int eTech, bool bShift);
	void sendPlayerOption (int /*PlayerOptionTypes*/ eOption, bool bValue);
	void sendEspionageSpendingWeightChange (int /*TeamTypes*/ eTargetTeam, int iChange);
	void sendAdvancedStartAction	(int /*AdvancedStartActionTypes*/ eAction, int /*PlayerTypes*/ ePlayer, int iX, int iY, int iData, bool bAdd);
	void sendModNetMessage(int iData1, int iData2, int iData3, int iData4, int iData5);
	void sendConvert( int /*ReligionTypes*/ iReligion );
	void sendEmpireSplit(int /*PlayerTypes*/ ePlayer, int iAreaId);

	//	Helper function to determine the first bad connection...
	int GetFirstBadConnection();
	int GetConnState(int iPlayer);
};

#endif // _CYMESSAGECONTROL_H
