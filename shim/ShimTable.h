// Shared between the generated stubs and the loader.
#ifndef SHIM_TABLE_H
#define SHIM_TABLE_H

extern "C" void* g_shimTable[];   // filled by ShimMain.cpp before the exe calls any export; used by generated/stubs.s

#endif
