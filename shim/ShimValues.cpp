// Phase 4.2 part 1b: value classes the exe builds, keeps and destroys itself are SHIM-NATIVE.
//
// The exe constructs CvGlobeLayerData, CvPlotIndicatorData and CvTalkingHeadMessage objects in its own memory,
// destroys elements of its vectors of CvWBData/CvFlyoutMenuData/..., and calls CvTalkingHeadMessage's
// accessors on objects it holds. All of that touches the VC7.1 layout, so it is done here, by the shim's own
// compiler, instead of by the core. The core keeps its own copies; the two meet only as serialized images
// (ShimSer.h): CvPlayer::addMessage, CvGame::applyFlyoutMenu, and the vectors/lists in generated/sercalls.cpp.
//
// Messages in a mirror of CvPlayer::getGameMessages() stand for core messages: the exe's setShown() & co. on
// such an element are passed on to the core message too (the core saves m_bShown).
//
// Compiled with the shim's private copy of the game headers (DllExport empty): see tools/build_shim.sh.
#include "CvGameCoreDLL.h"
#include "CvTalkingHeadMessage.h"
#include <new>
#include <map>
#define SHIM_SER_THM_LINK
#include "ShimSer.h"

extern "C" void* shimCoreFnByName(const char* szMangled);

// ---- mirror element -> core message ----
static std::map<const void*, const void*>& thmLinks()
{
	static std::map<const void*, const void*> s;
	return s;
}
void ShimSerT<CvTalkingHeadMessage>::placed(CvTalkingHeadMessage* p) { thmLinks()[p] = lastSource(); }
void ShimSerT<CvTalkingHeadMessage>::unplaced(CvTalkingHeadMessage* p) { thmLinks().erase(p); }

static void* thmCore(const void* self)
{
	std::map<const void*, const void*>::const_iterator it = thmLinks().find(self);
	return it == thmLinks().end() ? NULL : (void*)it->second;
}

// ---- CvTalkingHeadMessage ----
extern "C" void* __fastcall shimNat_THM_ctor(void* self, int, int iTurn, int iLen, const wchar* pszDesc,
	const char* pszSound, int eType, const char* pszIcon, int eColor, int iX, int iY, int bOff, int bOn)
{
	return new (self) CvTalkingHeadMessage(iTurn, iLen, pszDesc, pszSound, (InterfaceMessageTypes)eType, pszIcon,
		(ColorTypes)eColor, iX, iY, (bOff & 0xff) != 0, (bOn & 0xff) != 0);
}
extern "C" void __fastcall shimNat_THM_dtor(CvTalkingHeadMessage* self, int) { self->CvTalkingHeadMessage::~CvTalkingHeadMessage(); }
extern "C" const wchar* __fastcall shimNat_THM_getDescription(const CvTalkingHeadMessage* self, int) { return self->getDescription(); }
extern "C" const CvString* __fastcall shimNat_THM_getSound(const CvTalkingHeadMessage* self, int) { return &self->getSound(); }
extern "C" const CvString* __fastcall shimNat_THM_getIcon(const CvTalkingHeadMessage* self, int) { return &self->getIcon(); }
extern "C" int __fastcall shimNat_THM_getLength(const CvTalkingHeadMessage* self, int) { return self->getLength(); }
extern "C" int __fastcall shimNat_THM_getFlashColor(const CvTalkingHeadMessage* self, int) { return self->getFlashColor(); }
extern "C" int __fastcall shimNat_THM_getX(const CvTalkingHeadMessage* self, int) { return self->getX(); }
extern "C" int __fastcall shimNat_THM_getY(const CvTalkingHeadMessage* self, int) { return self->getY(); }
extern "C" bool __fastcall shimNat_THM_getOffScreenArrows(const CvTalkingHeadMessage* self, int) { return self->getOffScreenArrows(); }
extern "C" bool __fastcall shimNat_THM_getOnScreenArrows(const CvTalkingHeadMessage* self, int) { return self->getOnScreenArrows(); }
extern "C" int __fastcall shimNat_THM_getTurn(const CvTalkingHeadMessage* self, int) { return self->getTurn(); }
extern "C" int __fastcall shimNat_THM_getMessageType(const CvTalkingHeadMessage* self, int) { return self->getMessageType(); }
extern "C" int __fastcall shimNat_THM_getFromPlayer(const CvTalkingHeadMessage* self, int) { return self->getFromPlayer(); }
extern "C" int __fastcall shimNat_THM_getTarget(const CvTalkingHeadMessage* self, int) { return self->getTarget(); }

static void thmSet(void* c, const char* mangled, int v)
{
	void* p = shimCoreFnByName(mangled);   // the core's own exported member (__thiscall)
	if (p) ((void (__fastcall*)(void*, int, int))p)(c, 0, v);
}
extern "C" void __fastcall shimNat_THM_setLength(CvTalkingHeadMessage* self, int, int v)
{
	self->setLength(v);
	if (void* c = thmCore(self)) thmSet(c, "?setLength@CvTalkingHeadMessage@@QAEXH@Z", v);
}
extern "C" void __fastcall shimNat_THM_setShown(CvTalkingHeadMessage* self, int, int v)
{
	self->setShown((v & 0xff) != 0);
	if (void* c = thmCore(self)) thmSet(c, "?setShown@CvTalkingHeadMessage@@QAEX_N@Z", v & 0xff);
}
extern "C" void __fastcall shimNat_THM_setTarget(CvTalkingHeadMessage* self, int, int v)
{
	self->setTarget((ChatTargetTypes)v);
	if (void* c = thmCore(self)) thmSet(c, "?setTarget@CvTalkingHeadMessage@@QAEXW4ChatTargetTypes@@@Z", v);
}
extern "C" void __fastcall shimNat_THM_setFromPlayer(CvTalkingHeadMessage* self, int, int v)
{
	self->setFromPlayer((PlayerTypes)v);
	if (void* c = thmCore(self)) thmSet(c, "?setFromPlayer@CvTalkingHeadMessage@@QAEXW4PlayerTypes@@@Z", v);
}

// ---- CvStructs.h records ----
extern "C" void* __fastcall shimNat_GLD_ctor(void* self, int, int eType) { return new (self) CvGlobeLayerData((GlobeLayerTypes)eType); }
extern "C" void* __fastcall shimNat_GLD_copy(void* self, int, const CvGlobeLayerData* o) { return new (self) CvGlobeLayerData(*o); }
extern "C" void __fastcall shimNat_GLD_dtor(CvGlobeLayerData* self, int) { self->~CvGlobeLayerData(); }
extern "C" void* __fastcall shimNat_PID_ctor(void* self, int) { return new (self) CvPlotIndicatorData(); }
extern "C" void* __fastcall shimNat_PID_copy(void* self, int, const CvPlotIndicatorData* o) { return new (self) CvPlotIndicatorData(*o); }
extern "C" void __fastcall shimNat_PID_dtor(CvPlotIndicatorData* self, int) { self->~CvPlotIndicatorData(); }
extern "C" void __fastcall shimNat_FMD_dtor(CvFlyoutMenuData* self, int) { self->~CvFlyoutMenuData(); }
extern "C" void __fastcall shimNat_WBD_dtor(CvWBData* self, int) { self->~CvWBData(); }
