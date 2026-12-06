// Hand-written Python functions (Phase 3b.4): the 12 bound functions that build or read Python
// tuples/lists. The shim side (shim/pybind/manual.cpp) does the Boost.Python part exactly as the original
// Cy*.cpp did; the core side (shim/pybind/core_manual.cpp, compiled into MoMCore.dll) does the game part
// with plain types and the plain Python C API. Shared by both; plain C types only.
//
// The core hands the shim a table of these entries at attach time (momcore_pyManualTable), checked by
// count and SHIM_PY_MANUAL_VERSION.
#ifndef SHIM_PY_MANUAL_H
#define SHIM_PY_MANUAL_H

#define SHIM_PY_MANUAL_VERSION 2

enum ShimPyManualId
{
	// CyPlayer iteration: the core returns the object (or NULL) and the iterator: CvUnit*/CvCity* for units and
	// cities (their stand-ins wrap exactly that), a new core CySelectionGroup* for groups.
	//   void* (__cdecl*)(void* pCyPlayer, int iIter, int bRev, int* piIterOut)   (first*: iIter is ignored)
	SPM_FirstUnit, SPM_NextUnit, SPM_FirstCity, SPM_NextCity, SPM_FirstSelectionGroup, SPM_NextSelectionGroup,
	// CyPlayer civics from a Python list:   int (__cdecl*)(void* pCyPlayer, void* pPyList, int bIgnoreAnarchy)
	SPM_GetCivicUpkeep, SPM_GetCivicAnarchyLength,
	// CyCity wall points:  int (__cdecl*)(void* pCyCity, float* pfOut, int iMaxPairs) -> number of pairs
	SPM_GetWallOverridePoints,
	// From a Python sequence:   void (__cdecl*)(void* pCyObject, void* pPySeq)
	SPM_SetWallOverridePoints, SPM_SetPlotTypes, SPM_SendUpdateCivics,
	SPM_COUNT
};

typedef void* (__cdecl* ShimPyIterFn)(void* pCyPlayer, int iIter, int bRev, int* piIterOut);
typedef int (__cdecl* ShimPyCivicsFn)(void* pCyPlayer, void* pPyList, int bIgnoreAnarchy);
typedef int (__cdecl* ShimPyWallGetFn)(void* pCyCity, float* pfOut, int iMaxPairs);
typedef void (__cdecl* ShimPySeqFn)(void* pCyObject, void* pPySeq);

#endif
