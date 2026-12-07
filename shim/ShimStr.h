// Phase 4.2 part 1a: the shim's side of strings crossing to the core (see ShimCoreAbi.h ShimStrSink).
// kind: 0 = CvWString/std::wstring (16-bit), 1 = CvString/std::string, 2 = CvWStringBuffer.
#ifndef SHIM_STR_H
#define SHIM_STR_H
#include "ShimCoreAbi.h"

// Characters and length of the exe's string object at obj (NULL: length -1).
extern "C" void shimStrIn(int kind, const void* obj, const void** ppChars, int* pnLength);
// The sink that assigns into a string object of that kind.
extern "C" ShimStrSinkFn shimStrSinkFn(int kind);
// A shim-owned string for results returned by reference: a ring of 16 per site, so a reference the exe
// keeps stays valid while it makes up to 15 more calls to the same function.
extern "C" void* shimStrRing(int kind, int site);
// Construct an empty string of that kind at mem (a by-value result slot).
extern "C" void shimStrConstruct(int kind, void* mem);
#endif
