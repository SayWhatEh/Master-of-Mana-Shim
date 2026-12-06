// See ShimHooks.h.
#include "CvGameCoreDLL.h"
#include "CvPlot.h"
#include "ShimHooks.h"

const ShimHooks* g_pShimHooks = NULL;

// Exported through shim/generated/core_api.def (the core build behind the shim only).
extern "C" int __cdecl momcore_attachShim(const ShimHooks* pHooks, ShimCoreInfo* pInfo)
{
	if (pInfo == NULL)
	{
		return 0;
	}
	pInfo->iVersion = SHIM_CORE_ABI_VERSION;
	if (pHooks == NULL || pHooks->iVersion != SHIM_CORE_ABI_VERSION)
	{
		return 0;
	}
	g_pShimHooks = pHooks;
	for (int i = 0; i < SHIMFAM_COUNT; ++i)
	{
		pInfo->aiProxyOffset[i] = -1;
	}
	pInfo->aiProxyOffset[SHIMFAM_Plot] = CvPlot::shimProxyOffset();
	return 1;
}
