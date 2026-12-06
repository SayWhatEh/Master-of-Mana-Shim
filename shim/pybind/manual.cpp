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
