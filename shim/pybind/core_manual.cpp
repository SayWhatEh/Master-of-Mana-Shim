// Core side of the hand-written Python functions (shim/pybind/ShimPyManual.h). Compiled into MoMCore.dll.
// Same game logic as the original bodies in CyPlayer.cpp, CyCity.cpp, CyMapGenerator.cpp and
// CyMessageControl.cpp, minus Boost.Python: lists arrive as plain PyObject*, tuples are built by the shim.
#include "CvGameCoreDLL.h"
#include "CyPlayer.h"
#include "CyCity.h"
#include "CyUnit.h"
#include "CySelectionGroup.h"
#include "CyMapGenerator.h"
#include "CyMessageControl.h"
#include "CvMapGenerator.h"
#include "CvMessageControl.h"
#include "ShimPyManual.h"   // same folder (shim/pybind)

// CyPlayer::firstUnit / nextUnit (CyPlayer.cpp:1945). Units and cities come back as the plain core pointer
// (CyUnit/CyCity stand-ins hold exactly that); selection groups as a new core CySelectionGroup.
static void* __cdecl spmFirstUnit(void* p, int, int bRev, int* piOut)
{
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	int iter = 0;
	CvUnit* pObj = pPlayer ? pPlayer->firstUnit(&iter, bRev != 0) : NULL;
	*piOut = iter;
	return pObj;   // CyUnit is a wrapper: the shim wraps the CvUnit* itself
}
static void* __cdecl spmNextUnit(void* p, int iter, int bRev, int* piOut)
{
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	CvUnit* pObj = pPlayer ? pPlayer->nextUnit(&iter, bRev != 0) : NULL;
	*piOut = iter;
	return pObj;   // CyUnit is a wrapper: the shim wraps the CvUnit* itself
}
// CyPlayer::firstCity / nextCity
static void* __cdecl spmFirstCity(void* p, int, int bRev, int* piOut)
{
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	int iter = 0;
	CvCity* pObj = pPlayer ? pPlayer->firstCity(&iter, bRev != 0) : NULL;
	*piOut = iter;
	return pObj;   // CyCity is a wrapper: the shim wraps the CvCity* itself
}
static void* __cdecl spmNextCity(void* p, int iter, int bRev, int* piOut)
{
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	CvCity* pObj = pPlayer ? pPlayer->nextCity(&iter, bRev != 0) : NULL;
	*piOut = iter;
	return pObj;   // CyCity is a wrapper: the shim wraps the CvCity* itself
}
// CyPlayer::firstSelectionGroup / nextSelectionGroup
static void* __cdecl spmFirstSelectionGroup(void* p, int, int bRev, int* piOut)
{
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	int iter = 0;
	CvSelectionGroup* pObj = pPlayer ? pPlayer->firstSelectionGroup(&iter, bRev != 0) : NULL;
	*piOut = iter;
	return pObj ? new CySelectionGroup(pObj) : NULL;
}
static void* __cdecl spmNextSelectionGroup(void* p, int iter, int bRev, int* piOut)
{
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	CvSelectionGroup* pObj = pPlayer ? pPlayer->nextSelectionGroup(&iter, bRev != 0) : NULL;
	*piOut = iter;
	return pObj ? new CySelectionGroup(pObj) : NULL;
}

// CyPlayer::getCivicUpkeep (CyPlayer.cpp:1814)
static int __cdecl spmGetCivicUpkeep(void* p, void* pyList, int bIgnoreAnarchy)
{
	int* pCivics = NULL;
	gDLL->getPythonIFace()->putSeqInArray((PyObject*)pyList, &pCivics);
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	int iRet = pPlayer ? pPlayer->getCivicUpkeep((CivicTypes*)pCivics, bIgnoreAnarchy != 0) : -1;
	delete [] pCivics;
	return iRet;
}
// CyPlayer::getCivicAnarchyLength
static int __cdecl spmGetCivicAnarchyLength(void* p, void* pyList, int)
{
	int* pCivics = NULL;
	gDLL->getPythonIFace()->putSeqInArray((PyObject*)pyList, &pCivics);
	CvPlayer* pPlayer = ((CyPlayer*)p)->getPlayer();
	int iRet = pPlayer ? pPlayer->getCivicAnarchyLength((CivicTypes*)pCivics) : -1;
	delete [] pCivics;
	return iRet;
}

// CyCity::getWallOverridePoints (CyCity.cpp:2160): the pairs, flattened; the shim builds the tuple.
static int __cdecl spmGetWallOverridePoints(void* p, float* pfOut, int iMaxPairs)
{
	CvCity* pCity = ((CyCity*)p)->getCity();
	if (pCity == NULL)
	{
		return 0;
	}
	std::vector< std::pair<float, float> > pointsVec = pCity->getWallOverridePoints();
	int n = (int)pointsVec.size();
	for (int i = 0; i < n && i < iMaxPairs && pfOut != NULL; ++i)
	{
		pfOut[2 * i] = pointsVec[i].first;
		pfOut[2 * i + 1] = pointsVec[i].second;
	}
	return n;
}
// CyCity::setWallOverridePoints (CyCity.cpp:2136)
static void __cdecl spmSetWallOverridePoints(void* p, void* pySeq)
{
	CvCity* pCity = ((CyCity*)p)->getCity();
	if (!pCity)
		return;
	float* pPointsData = NULL;
	int iSeqLength = gDLL->getPythonIFace()->putSeqInArray((PyObject*)pySeq, &pPointsData);
	std::vector< std::pair<float, float> > pointsVec;
	pointsVec.reserve(iSeqLength/2);
	for (int i = 0; i < iSeqLength; i += 2)
	{
		std::pair<float, float> pr(pPointsData[i], pPointsData[i+1]);
		pointsVec.push_back(pr);
	}
	pCity->setWallOverridePoints(pointsVec);
	delete [] pPointsData;
}
// CyMapGenerator::setPlotTypes (CyMapGenerator.cpp:160)
static void __cdecl spmSetPlotTypes(void* p, void* pyList)
{
	CvMapGenerator* pGen = ((CyMapGenerator*)p)->getMapGenerator();
	if (!pGen)
	{
		return;
	}
	int* paiPlotTypes = NULL;
	gDLL->getPythonIFace()->putSeqInArray((PyObject*)pyList, &paiPlotTypes);
	pGen->setPlotTypes(paiPlotTypes);
	delete [] paiPlotTypes;
}
// CyMessageControl::sendUpdateCivics (CyMessageControl.cpp:22). The original frees the array with plain
// delete (not delete[]); kept as is.
static void __cdecl spmSendUpdateCivics(void*, void* pyList)
{
	int *PYiCivics = NULL;
	gDLL->getPythonIFace()->putSeqInArray((PyObject*)pyList, &PYiCivics);
	std::vector<CivicTypes> aiCivics;
	for (int i = 0; i < GC.getNumCivicOptionInfos(); ++i)
	{
		aiCivics.push_back((CivicTypes) PYiCivics[i]);
	}
	CvMessageControl::getInstance().sendUpdateCivics(aiCivics);
	delete PYiCivics;
}

static void* const s_spm[SPM_COUNT] = {
	(void*)&spmFirstUnit, (void*)&spmNextUnit, (void*)&spmFirstCity, (void*)&spmNextCity,
	(void*)&spmFirstSelectionGroup, (void*)&spmNextSelectionGroup,
	(void*)&spmGetCivicUpkeep, (void*)&spmGetCivicAnarchyLength,
	(void*)&spmGetWallOverridePoints,
	(void*)&spmSetWallOverridePoints, (void*)&spmSetPlotTypes, (void*)&spmSendUpdateCivics,
};

extern "C" __declspec(dllexport) int __cdecl momcore_pyManualTable(void* const** ppTable, int* piVersion)
{
	*ppTable = s_spm;
	*piVersion = SHIM_PY_MANUAL_VERSION;
	return SPM_COUNT;
}
