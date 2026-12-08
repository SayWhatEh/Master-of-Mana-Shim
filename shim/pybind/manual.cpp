// Hand-written parts of the shim's Python stand-ins (Phase 3b.4). See tools/gen_pybind.py.
#include "CvGameCoreDLL.h"   // the shim's version (shim/pybind/generated/hdr)

// PBGameSetupData is a plain struct the bindings register by value (CyStructsInterface1.cpp), so Python
// can construct one. Its constructor lives in the core's CvStructs.cpp:575; same body here.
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

// ---- the 12 hand-written bound functions (ShimPyManual.h) ----
// Boost.Python part exactly as in the original Cy*.cpp bodies; the game part is in the core
// (shim/pybind/core_manual.cpp), reached through the table the core hands over at attach.
#include "ShimPyManual.h"

void* g_shimPyManual[SPM_COUNT];
extern "C" void** shimPyManualTable() { return g_shimPyManual; }

// CyPlayer.cpp:1945 and following: make_tuple(new Cy* or NULL, iterator); the Cy* is copied into the
// Python object (deep copy, NULL -> None), then the temporary is deleted.
template <class T>
static python::tuple spmIterate(int iId, void* pCyPlayer, int iIter, bool bRev)
{
	int iOut = 0;
	void* r = ((ShimPyIterFn)g_shimPyManual[iId])(pCyPlayer, iIter, bRev ? 1 : 0, &iOut);
	T* pyObj = r ? new T(ShimAdopt(), r) : NULL;
	python::tuple tup = python::make_tuple(pyObj, iOut);
	delete pyObj;
	return tup;
}
python::tuple CyPlayer::firstUnit(bool p0) { return spmIterate<CyUnit>(SPM_FirstUnit, m_shim_CyPlayer, 0, p0); }
python::tuple CyPlayer::nextUnit(int p0, bool p1) { return spmIterate<CyUnit>(SPM_NextUnit, m_shim_CyPlayer, p0, p1); }
python::tuple CyPlayer::firstCity(bool p0) { return spmIterate<CyCity>(SPM_FirstCity, m_shim_CyPlayer, 0, p0); }
python::tuple CyPlayer::nextCity(int p0, bool p1) { return spmIterate<CyCity>(SPM_NextCity, m_shim_CyPlayer, p0, p1); }
python::tuple CyPlayer::firstSelectionGroup(bool p0)
{
	return spmIterate<CySelectionGroup>(SPM_FirstSelectionGroup, m_shim_CyPlayer, 0, p0);
}
python::tuple CyPlayer::nextSelectionGroup(int p0, bool p1)
{
	return spmIterate<CySelectionGroup>(SPM_NextSelectionGroup, m_shim_CyPlayer, p0, p1);
}

// CyPlayer.cpp:1814: the list goes to the core as a plain PyObject* (putSeqInArray there).
int CyPlayer::getCivicUpkeep(boost::python::list& p0, bool p1)
{
	return ((ShimPyCivicsFn)g_shimPyManual[SPM_GetCivicUpkeep])(m_shim_CyPlayer, p0.ptr(), p1 ? 1 : 0);
}
int CyPlayer::getCivicAnarchyLength(boost::python::list& p0)
{
	return ((ShimPyCivicsFn)g_shimPyManual[SPM_GetCivicAnarchyLength])(m_shim_CyPlayer, p0.ptr(), 0);
}

// CyCity stand-ins have the vanilla layout and are valid core CyCity objects: pass `this`.
// CyCity.cpp:2160: tup += make_tuple(x, y) per pair, i.e. one flat tuple (x1, y1, x2, y2, ...).
python::tuple CyCity::getWallOverridePoints() const
{
	python::tuple tup = python::make_tuple();
	ShimPyWallGetFn pfn = (ShimPyWallGetFn)g_shimPyManual[SPM_GetWallOverridePoints];
	int n = pfn((void*)this, NULL, 0);
	if (n > 0)
	{
		std::vector<float> v(2 * n);
		n = pfn((void*)this, &v[0], n);
		for (int i = 0; i < n; i++)
		{
			tup += python::make_tuple(v[2 * i], v[2 * i + 1]);
		}
	}
	return tup;
}
void CyCity::setWallOverridePoints(const python::tuple& p0)
{
	((ShimPySeqFn)g_shimPyManual[SPM_SetWallOverridePoints])((void*)this, p0.ptr());
}
void CyMapGenerator::setPlotTypes(boost::python::list& p0)
{
	((ShimPySeqFn)g_shimPyManual[SPM_SetPlotTypes])(m_shim_CyMapGenerator, p0.ptr());
}
void CyMessageControl::sendUpdateCivics(boost::python::list& p0)
{
	((ShimPySeqFn)g_shimPyManual[SPM_SendUpdateCivics])(m_shim_CyMessageControl, p0.ptr());
}

// ---- Python publishing (Phase 3b.4 step C) ----
// The exe calls the DLLPublishToPython export once at startup to register the Python module
// CvPythonExtensions. It now runs the core's original CvDLLPython.cpp, compiled in the shim against the
// stand-ins (renamed shimPyPublish by tools/build_pybind.sh), so the classes Python sees are the shim's.
void shimPyPublish();
extern "C" void shimPyRegisterExeTypes();   // exetypes.cpp
extern "C" void __cdecl shimPublishToPython()
{
	shimPyPublish();
	shimPyRegisterExeTypes();
}

// The core CvRandom behind a Python CyRandom object (the shim's stand-in; CvRandom is ShimPy_CvRandom here), for the
// exe's own bindings that take a CvRandom& (exetypes.cpp). NULL if it isn't one (Boost then reports a type error).
extern "C" void* shimPyCoreRandom(PyObject* p)
{
	void* v = boost::python::converter::get_lvalue_from_python(p, boost::python::converter::registered<CvRandom>::converters);
	return v ? ((CvRandom*)v)->m_shim_CvRandom : 0;
}
