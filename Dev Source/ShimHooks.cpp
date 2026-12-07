// See ShimHooks.h.
#include "CvGameCoreDLL.h"
#include "CvPlot.h"
#include "CvUnit.h"
#include "CvCity.h"
#include "CvMap.h"
#include "CvSelectionGroupAI.h"
#include "ShimHooks.h"
#include "../shim/generated/core_ifaces.h"   // Phase 4.2 part 1c: interface adapters

const ShimHooks* g_pShimHooks = NULL;

// Stand-in vtable slot 1: the exe calling CvDLLEntity::setup() (virtual) on a unit or city.
static void __cdecl shimEntitySetup(int iFamily, void* pCore)
{
	if (iFamily == SHIMFAM_Unit && pCore != NULL)
	{
		static_cast<CvDLLEntity*>((CvUnit*)pCore)->setup();
	}
	else if (iFamily == SHIMFAM_City && pCore != NULL)
	{
		static_cast<CvDLLEntity*>((CvCity*)pCore)->setup();
	}
}

// The exe's interface selection group, made in the core (ShimCoreAbi.h).
static void* __cdecl shimNewSelectionGroup()
{
	return new CvSelectionGroupAI;
}

static void __cdecl shimDeleteSelectionGroup(void* pCore)
{
	delete (CvSelectionGroupAI*)pCore;
}

// Map stand-in vtable slots 1-2 (ShimCoreAbi.h).
static void __cdecl shimMapSerialize(void* pCoreMap, void* pStream, int bWrite)
{
	if (bWrite)
	{
		((CvMap*)pCoreMap)->write((FDataStreamBase*)coreWrapIFace_FDataStreamBase(pStream));
	}
	else
	{
		((CvMap*)pCoreMap)->read((FDataStreamBase*)coreWrapIFace_FDataStreamBase(pStream));
	}
}

// CvDLLPythonIFaceBase::makePythonObject asks the shim first (Phase 3b.4, ShimCoreAbi.h).
PyObject* shimMakePythonObject(const char* szType, void* pObj)
{
	if (g_pShimHooks == NULL || g_pShimHooks->pfnMakePyObject == NULL)
	{
		return NULL;
	}
	return (PyObject*)g_pShimHooks->pfnMakePyObject(szType, pObj);
}

// Exported through shim/generated/core_api.def (the core build behind the shim only).
extern "C" int __cdecl momcore_attachShim(const ShimHooks* pHooks, ShimCoreInfo* pInfo)
{
	if (pInfo == NULL)
	{
		return 0;
	}
	pInfo->iVersion = SHIM_CORE_ABI_VERSION;
	if (pHooks == NULL || pHooks->iVersion != SHIM_CORE_ABI_VERSION)
	{
		return 0;
	}
	if (!coreIfaceAttach(pHooks->ppIfaceFns, pHooks->nIfaceFns, pHooks->uIfaceSig))
	{
		return 0;   // the shim's interface bridge was generated from other headers
	}
	g_pShimHooks = pHooks;
	for (int i = 0; i < SHIMFAM_COUNT; ++i)
	{
		pInfo->aiProxyOffset[i] = -1;
		pInfo->aiEntityOffset[i] = -1;
		pInfo->aiEntityBase[i] = -1;
	}
	pInfo->aiProxyOffset[SHIMFAM_Plot] = CvPlot::shimProxyOffset();
	pInfo->aiProxyOffset[SHIMFAM_Unit] = CvUnit::shimProxyOffset();
	pInfo->aiEntityOffset[SHIMFAM_Unit] = CvUnit::shimEntityOffset();
	pInfo->aiEntityBase[SHIMFAM_Unit] = CvUnit::shimEntityBase();
	pInfo->aiProxyOffset[SHIMFAM_City] = CvCity::shimProxyOffset();
	pInfo->aiEntityOffset[SHIMFAM_City] = CvCity::shimEntityOffset();
	pInfo->aiEntityBase[SHIMFAM_City] = CvCity::shimEntityBase();
	pInfo->aiProxyOffset[SHIMFAM_Map] = CvMap::shimProxyOffset();
	pInfo->pfnEntitySetup = &shimEntitySetup;
	pInfo->pfnNewSelectionGroup = &shimNewSelectionGroup;
	pInfo->pfnDeleteSelectionGroup = &shimDeleteSelectionGroup;
	pInfo->pfnMapSerialize = &shimMapSerialize;
	return 1;
}

#if !CORE_BOOST
// Without the original binding files (Phase 4.3) the core still exports DLLPublishToPython: the shim, which publishes
// the Python classes itself since 3b.4, checks that every export it may jump to exists. Never called.
DllExport void DLLPublishToPython()
{
}
#endif

// Phase 4.3: classes the exe allocates itself (it calls their exported constructors on blocks of the vanilla
// size) or reads through inline header code must keep the VC7.1 sizes, whatever compiler builds the core
// (ExeLayout.h, docs/FINDINGS.md "Phase 4.2 part 2"). Sizes from abi/layouts_vanilla.json (CvInitCore: the mod's,
// the exe never allocates it). A mismatch fails the build: "array of negative size".
#include "CvInfos.h"
#include "CvPopupInfo.h"
#include "CvPopupReturn.h"
#include "CvDiploParameters.h"
#include "CvReplayInfo.h"
#include "CvInitCore.h"
#include "CvArtFileMgr.h"
#include "CvFractal.h"
#include "CvRandom.h"
#include "CvXMLLoadUtility.h"
#define SHIM_EXE_SIZE(T, n) typedef char shimExeSize_##T[(sizeof(T) == (n)) ? 1 : -1]
SHIM_EXE_SIZE(CvMissionDefinition, 20);
SHIM_EXE_SIZE(CvAirMissionDefinition, 28);
SHIM_EXE_SIZE(CvBattleDefinition, 80);
SHIM_EXE_SIZE(CvDiploParameters, 100);
SHIM_EXE_SIZE(CvFractal, 44);
SHIM_EXE_SIZE(CvInfoBase, 320);
SHIM_EXE_SIZE(CvGameText, 404);
SHIM_EXE_SIZE(CvUnitFormationInfo, 412);
SHIM_EXE_SIZE(CvEffectInfo, 372);
SHIM_EXE_SIZE(CvAttachableInfo, 360);
SHIM_EXE_SIZE(CvPopupInfo, 160);
SHIM_EXE_SIZE(PopupReturn, 128);
SHIM_EXE_SIZE(CvRandom, 8);
SHIM_EXE_SIZE(CvReplayInfo, 336);
SHIM_EXE_SIZE(CvXMLLoadUtility, 16);
SHIM_EXE_SIZE(CvArtFileMgr, 260);
SHIM_EXE_SIZE(CvInitCore, 420);
// The exe reads info strings through code inlined from Firaxis' own headers (not the released SDK): every string
// field of the info classes keeps the VC7.1 layout. CvWaterPlaneInfo is the one that showed it (Phase 4.3).
#include "CvInfoWater.h"
SHIM_EXE_SIZE(CvWaterPlaneInfo, 428);
// Structs the shim's Boost.Python copies (events and combats reported to Python): VC7.1 sizes measured with VC7.1.
#include "CvUnit.h"
SHIM_EXE_SIZE(EventTriggeredData, 108);
SHIM_EXE_SIZE(CombatDetails, 192);
