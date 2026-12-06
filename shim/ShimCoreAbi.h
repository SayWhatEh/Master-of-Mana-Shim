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

#define SHIM_CORE_ABI_VERSION 1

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

// Shim -> core: services the core calls.
struct ShimHooks
{
	int iVersion;                                              // SHIM_CORE_ABI_VERSION
	void* (__cdecl* pfnCreateProxy)(int iFamily, void* pCore); // returns the stand-in (never NULL)
	void (__cdecl* pfnDestroyProxy)(int iFamily, void* pProxy);
};

// Core -> shim: what the core tells the shim at attach time.
struct ShimCoreInfo
{
	int iVersion;                        // SHIM_CORE_ABI_VERSION
	int aiProxyOffset[SHIMFAM_COUNT];    // offset of the stand-in pointer in the core object; -1: not proxied
};

// Exported by MoMCore.dll. Returns 1 on success. Called once from the shim's DllMain, before any export.
typedef int (__cdecl* ShimAttachFn)(const ShimHooks* pHooks, ShimCoreInfo* pInfo);
#define SHIM_ATTACH_EXPORT "momcore_attachShim"

#endif
