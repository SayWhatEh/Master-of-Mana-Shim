// Types the exe's OWN Python bindings take from Python objects made by the DLL's bindings.
//
// Since 3b.4 the shim publishes the DLL's Python classes, with stand-ins renamed ShimPy_* (so they don't take the
// names of the export stubs). Boost.Python looks converters up by type name, and the exe shares the registry: its
// own CyFractal.fracInit(..., CvRandom& random, ...) asks for "class CvRandom", which nothing registered, so map
// scripts' fractals failed (custom maps came out nearly flat). The exe's type names (".?AV...@@" in its read-only
// data) show CvRandom is the only such non-Cy type; CyCity/CyPlot/CyUnit keep their names in the shim.
//
// This file must NOT include the shim's renaming headers: CvRandom here is a name-only type for type_id.
#include <boost/python/converter/registry.hpp>
#include <boost/python/type_id.hpp>

class CvRandom   // name only (".?AVCvRandom@@", as the exe's bindings ask); never instantiated here
{
public:
	virtual ~CvRandom() {}
};

extern "C" void* shimPyCoreRandom(PyObject* p);   // manual.cpp: the core CvRandom behind a CyRandom object

static void* convertCvRandom(PyObject* p)
{
	return shimPyCoreRandom(p);
}

extern "C" void shimPyRegisterExeTypes()
{
	boost::python::converter::registry::insert(&convertCvRandom, boost::python::type_id<CvRandom>());
}
