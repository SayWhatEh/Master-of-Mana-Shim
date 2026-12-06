// Game-object pointer translation at the shim boundary (Phase 3b.3, DESIGN §4.4).
//
// Every game-object pointer that crosses the boundary goes through one of these:
//   shimToExe(family, p, site)   core pointer -> what the exe sees  (export returns, interface params)
//   shimToCore(family, p, site)  exe pointer  -> core pointer       (exported `this`, export params,
//                                                                    interface returns)
// 3b.3a: identity mapping plus a provenance check. Every pointer handed to the exe is recorded. A pointer
// coming back that was never handed out means the exe got it through a path the generators don't
// translate. That's logged with the site name to <Assets>\shim_audit.log, and becomes a crash once real
// proxies are on (3b.3b).
#ifndef SHIM_XLATE_H
#define SHIM_XLATE_H

// Must match FAMILIES in tools/shimtypes.py (sorted).
enum ShimFamily
{
	SHIMFAM_Area, SHIMFAM_City, SHIMFAM_Deal, SHIMFAM_Game, SHIMFAM_Globals, SHIMFAM_Group, SHIMFAM_Map,
	SHIMFAM_Player, SHIMFAM_Plot, SHIMFAM_PlotGroup, SHIMFAM_Team, SHIMFAM_Unit,
	SHIMFAM_COUNT
};

// site = (table << 16) | index; table 0 = export forwarders, 1 = interface wrappers.
#define SHIM_SITE_FWD(i)   ((0 << 16) | (i))
#define SHIM_SITE_IFACE(i) ((1 << 16) | (i))

extern "C" void* shimToExe(int family, void* p, int site);
extern "C" void* shimToCore(int family, void* p, int site);
extern "C" void shimXlateInit(const char* szDir);   // called from DllMain with the shim's folder
extern "C" void shimXlateReport();                 // called at DLL_PROCESS_DETACH

#endif
