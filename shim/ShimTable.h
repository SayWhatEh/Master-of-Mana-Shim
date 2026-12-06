// Shared between the generated code and the loader.
#ifndef SHIM_TABLE_H
#define SHIM_TABLE_H

// Jump target per export, used by generated/stubs.s. Filled by ShimMain.cpp before the exe calls any export:
//   FWD exports -> the typed forwarder in generated/forwarders.cpp (g_shimFwd[i])
//   RAW exports -> the same mangled export in MoMCore.dll
extern "C" void* g_shimTable[];

// Core C entry point per export (momcore_<i>), called by the FWD forwarders. NULL for RAW exports.
extern "C" void* g_coreFn[];

// Generated: the forwarder per export, or 0 for RAW.
extern "C" void* const g_shimFwd[];

#endif
