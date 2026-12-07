// The C-level contract between the shim (CvGameCoreDLL.dll, VC7.1) and the core (MoMCore.dll).
// Included by both sides. Plain C types only, so the core can later be built with another compiler
// (DESIGN §4.1, §4.4).
//
// Header proxies (Phase 3b.3b): for a proxied family, the exe never sees a core object. It sees a small
// stand-in owned by the shim, laid out like the front of the vanilla class (the fields and vtable slots
// the exe can read inline, FINDINGS "What the exe might still read directly"), plus a link to the core
// object. The core asks the shim for a stand-in when it constructs the object, keeps it in a member,
// mirrors the inline-readable fields into it when they change, and releases it when it destructs.
// The shim translates stand-in <-> core object at every boundary crossing (shim/ShimXlate.cpp), in O(1):
// core -> stand-in by reading that member (its offset is reported by the core at attach time),
// stand-in -> core through the link.
#ifndef SHIM_CORE_ABI_H
#define SHIM_CORE_ABI_H

#define SHIM_CORE_ABI_VERSION 8

// Game-object families. Must match FAMILIES in tools/shimtypes.py (sorted).
enum ShimFamily
{
	SHIMFAM_Area, SHIMFAM_City, SHIMFAM_Deal, SHIMFAM_Game, SHIMFAM_Globals, SHIMFAM_Group, SHIMFAM_Map,
	SHIMFAM_Player, SHIMFAM_Plot, SHIMFAM_PlotGroup, SHIMFAM_Team, SHIMFAM_Unit,
	SHIMFAM_COUNT
};

// CvPlot as the exe can see it: vtable slot 0 (destructor), short m_iX @4, short m_iY @6.
struct ShimPlotProxy
{
	const void* pVtbl;   // the shim's trap vtable; also identifies a stand-in
	short iX;            // mirrored by the core (CvPlot::reset, CvPlot::read)
	short iY;
	void* pCore;         // the core CvPlot
};

// CvUnit as the exe can see it: vtable slots 0 (destructor) and 1 (CvDLLEntity::setup), CvDLLEntity's
// m_pEntity @4, int m_iX @20, int m_iY @24.
// The entity pointer is written by the exe (it creates the entity in createUnitEntity and stores it with
// the inline CvDLLEntity::setEntity; destroyEntity clears it through a reference). For a unit with a
// stand-in, the stand-in's pEntity is the authoritative copy: the core destroys entities through it, pulls
// it into CvDLLEntity::m_pEntity after creating one, and the shim copies it over whenever a stand-in comes
// back from the exe and the two differ (logged as ENTITY).
struct ShimUnitProxy
{
	const void* pVtbl;
	void* pEntity;       // CvEntity*
	int aiUnused[3];     // vanilla m_iID, m_iGroupID, m_iHotKeyNumber: not read inline by the exe
	int iX;              // mirrored by the core (CvUnit::reset, setXY, read)
	int iY;
	void* pCore;         // the core CvUnit
};

// CvCity as the exe can see it: vtable slots 0-8 (destructor, CvDLLEntity::setup, AI_init ...
// AI_specialistValue: MoM left these in place, so the exe may call any of them), m_pEntity @4,
// int m_iX @12, int m_iY @16. Entity handling as for units.
struct ShimCityProxy
{
	const void* pVtbl;
	void* pEntity;       // CvEntity*
	int iUnused;         // vanilla m_iID: not read inline by the exe
	int iX;              // mirrored by the core (CvCity::reset, read)
	int iY;
	void* pCore;         // the core CvCity
};

// CvMap as the exe can see it: vtable slots 0-2 (destructor, read, write), m_iGridWidth @4,
// m_iGridHeight @8 (vanilla getGridWidthINLINE/getGridHeightINLINE).
struct ShimMapProxy
{
	const void* pVtbl;
	int iGridWidth;      // mirrored by the core (CvMap::reset, read)
	int iGridHeight;
	void* pCore;         // the core CvMap
};

// Phase 4.2 part 1a: strings cross the export boundary as (characters, length), never as C++ objects.
// Results (and in/out parameters) come back through a sink: the core calls fn(ctx, chars, length) and the
// shim assigns them into the exe's own string object. Characters are char (CvString) or 16-bit (CvWString).
typedef void (__cdecl* ShimStrSinkFn)(void* ctx, const void* pChars, int nLength);
struct ShimStrSink
{
	ShimStrSinkFn fn;
	void* ctx;
};

// Shim -> core: services the core calls.
struct ShimHooks
{
	int iVersion;                                              // SHIM_CORE_ABI_VERSION
	void* (__cdecl* pfnCreateProxy)(int iFamily, void* pCore); // returns the stand-in (never NULL)
	void (__cdecl* pfnDestroyProxy)(int iFamily, void* pProxy);
	// Phase 3b.4: the core's CvDLLPythonIFaceBase::makePythonObject(T*) asks here first, with typeid(T).name().
	// Returns a new reference (PyObject*), or NULL for a type the shim doesn't register (the core then does
	// what it did before). NULL until the shim owns the Python bindings.
	void* (__cdecl* pfnMakePyObject)(const char* szType, void* pObj);
	// Phase 4.2 part 1c: the shim's C entry points for every exe interface virtual (generated/ifaces.cpp). The
	// core's adapters (generated/core_ifaces.cpp) call through these; count and fingerprint must match.
	void* const* ppIfaceFns;
	int nIfaceFns;
	unsigned uIfaceSig;
};

// Core -> shim: what the core tells the shim at attach time.
struct ShimCoreInfo
{
	int iVersion;                        // SHIM_CORE_ABI_VERSION
	int aiProxyOffset[SHIMFAM_COUNT];    // offset of the stand-in pointer in the core object; -1: not proxied
	int aiEntityOffset[SHIMFAM_COUNT];   // offset of CvDLLEntity::m_pEntity in the core object; -1: none
	int aiEntityBase[SHIMFAM_COUNT];     // offset of the CvDLLEntity base in the core object; -1: none
	// Calls the core object's virtual CvDLLEntity::setup() (stand-in vtable slot 1; units and cities).
	void (__cdecl* pfnEntitySetup)(int iFamily, void* pCore);
	// The exe's own interface selection group (DESIGN §11): the exe allocates 116 bytes and calls the
	// exported constructor/destructor on them. The shim makes that block a stand-in and asks the core for
	// a real CvSelectionGroupAI of the core's size on the core's heap.
	void* (__cdecl* pfnNewSelectionGroup)();
	void (__cdecl* pfnDeleteSelectionGroup)(void* pCore);
	// Map stand-in vtable slots 1-2: the core map's virtual read/write with the (wrapped) exe stream.
	void (__cdecl* pfnMapSerialize)(void* pCoreMap, void* pStream, int bWrite);
};

// Exported by MoMCore.dll. Returns 1 on success. Called once from the shim's DllMain, before any export.
typedef int (__cdecl* ShimAttachFn)(const ShimHooks* pHooks, ShimCoreInfo* pInfo);
#define SHIM_ATTACH_EXPORT "momcore_attachShim"

#endif
