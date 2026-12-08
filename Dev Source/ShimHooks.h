// Core side of the shim contract (shim/ShimCoreAbi.h, DESIGN §4.4).
//
// When MoMCore.dll runs behind the shim, the shim calls momcore_attachShim once at load and hands over
// g_pShimHooks. Proxied classes (CvPlot so far) then ask it for a stand-in in their constructor, mirror
// the fields the exe can read inline into it, and release it in their destructor.
// Built as the monolithic CvGameCoreDLL.dll (no shim), g_pShimHooks stays NULL and none of this does
// anything.
#ifndef SHIM_HOOKS_H
#define SHIM_HOOKS_H

#include "../shim/ShimCoreAbi.h"

extern const ShimHooks* g_pShimHooks;

inline void* shimCreateProxy(int iFamily, void* pCore)
{
	return (g_pShimHooks != NULL) ? g_pShimHooks->pfnCreateProxy(iFamily, pCore) : NULL;
}

inline void shimDestroyProxy(int iFamily, void* pProxy)
{
	if (pProxy != NULL && g_pShimHooks != NULL)
	{
		g_pShimHooks->pfnDestroyProxy(iFamily, pProxy);
	}
}

// The core group for a path callback's data pointer, which may be the exe's own group block (ShimHooks.cpp).
class CvSelectionGroup;
CvSelectionGroup* coreGroupOf(const void* p);

#endif
