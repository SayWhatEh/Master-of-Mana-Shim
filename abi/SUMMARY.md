# Exe -> DLL ABI surface

- DLL exports: 2549
- Resolved by the exe: 1207
- Touching VC7.1 STL: 46
- Touching CvString/CvWString: 73
- Virtual: 5
- Data symbols: 0

## Types the exe constructs (layout frozen)

`CvAirMissionDefinition`, `CvBattleDefinition`, `CvDiploParameters`, `CvFractal`, `CvGameText`, `CvGlobeLayerData`, `CvPlotIndicatorData`, `CvPopupInfo`, `CvRandom`, `CvReplayInfo`, `CvSelectionGroupAI`, `CvTalkingHeadMessage`, `CvUnitFormationInfo`, `CvXMLLoadUtility`, `CyCity`, `CyPlot`, `CyUnit`, `PopupReturn`

## Symbols per class

| Class | Count |
|---|---|
| CvGlobals | 220 |
| CvInitCore | 108 |
| CvGame | 103 |
| CvPlayer | 74 |
| CvUnit | 60 |
| CvPlot | 56 |
| CvGameTextMgr | 39 |
| CvCity | 36 |
| CvPopupInfo | 33 |
| CvDiploParameters | 23 |
| CvSelectionGroup | 23 |
| CvMap | 23 |
| CvArtInfoUnit | 22 |
| CvEventReporter | 20 |
| CvTalkingHeadMessage | 19 |
| CvDeal | 17 |
| CvXMLLoadUtility | 16 |
| CvTeam | 14 |
| CvMapGenerator | 12 |
| CvActionInfo | 12 |
| CvTerrainPlaneInfo | 11 |
| CvBattleDefinition | 10 |
| CvWorldPickerInfo | 10 |
| CvLandscapeInfo | 10 |
| <free> | 9 |
| CvArtFileMgr | 9 |
| CvPlayerRecord | 9 |
| CvUnitFormationInfo | 8 |
| CvSpaceShipInfo | 8 |
| CyArgsList | 7 |
| CvCivilizationInfo | 7 |
| CvRouteModelInfo | 7 |
| CvBattleRound | 7 |
| CvReplayInfo | 6 |
| CvInfoBase | 6 |
| CvDLLWidgetData | 6 |
| CvArtInfoTerrain | 6 |
| CvWaterPlaneInfo | 6 |
| CvRiverModelInfo | 6 |
| CvMessageControl | 6 |
| CvArtInfoFeature | 6 |
| CvFractal | 5 |
| CvRandom | 5 |
| CvThroneRoomInfo | 5 |
| CvMainMenuInfo | 5 |
| CvMissionDefinition | 4 |
| CvAnimationPathInfo | 4 |
| CvAirMissionDefinition | 3 |
| CvGameText | 3 |
| CvGlobeLayerData | 3 |
| CvPlotIndicatorData | 3 |
| PopupReturn | 3 |
| CvPlayerAI | 3 |
| CvDLLButtonPopup | 3 |
| CvImprovementInfo | 3 |
| CvThroneRoomStyleInfo | 3 |
| CvCameraOverlayInfo | 3 |
| CvInterfaceModeInfo | 3 |
| CvMissionInfo | 3 |
| CvSlideShowInfo | 3 |
| CvDllTranslator | 3 |
| CvSelectionGroupAI | 2 |
| CyPlot | 2 |
| CvMessageData | 2 |
| CvEntityEventInfo | 2 |
| CvArtInfoLeaderhead | 2 |
| CvAnimationCategoryInfo | 2 |
| CvPlayerColorInfo | 2 |
| CvGameOptionInfo | 2 |
| CvBuildInfo | 2 |
| CvScalableInfo | 2 |
| CvArtInfoAsset | 2 |
| CyCity | 1 |
| CyUnit | 1 |
| CvFlyoutMenuData | 1 |
| CvWBData | 1 |
| CvDLLEntity | 1 |
| CvTerrainInfo | 1 |
| CvBonusInfo | 1 |
| CvFeatureInfo | 1 |
| CvLeaderHeadInfo | 1 |
| CvColorInfo | 1 |
| CvGraphicOptionInfo | 1 |
| CvPlayerOptionInfo | 1 |
| CvWorldInfo | 1 |
| CvThroneRoomCamera | 1 |
| CvArtInfoBuilding | 1 |
| CvAssetInfoBase | 1 |
| CvAttachableInfo | 1 |
| CvCursorInfo | 1 |
| CvEffectInfo | 1 |
| CvSlideShowRandomInfo | 1 |
| CvStatistics | 1 |
| CvArtInfoBonus | 1 |
| CvArtInfoImprovement | 1 |
| CvTeamAI | 1 |
| CvVictoryInfo | 1 |

## STL / string-touching symbols

- `public: void __thiscall CvEventReporter::chat(class CvWString)`
- `public: class CvString & __thiscall CvGlobals::getArtStyleTypes(enum ArtStyleTypes)`
- `public: class std::vector<struct std::pair<int, int>, class std::allocator<struct std::pair<int, int>>> & __thiscall CvArtInfoTerrain::getBlendList(int)`
- `public: void __thiscall CvGameTextMgr::getBonusDataForWB(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvCity::getBuildQueue(class std::vector<class std::basic_string<char, struct std::char_traits<char>, class std::allocator<char>>, class std::allocator<class std::basic_string<char, struct std::char_traits<char>, class std::allocator<char>>>> &) const`
- `public: void __thiscall CvGameTextMgr::getBuildingDataForWB(bool, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getCityBillboardFoodbarColors(class CvCity *, class std::vector<class NiColorA, class std::allocator<class NiColorA>> &)`
- `public: void __thiscall CvGameTextMgr::getCityBillboardProductionbarColors(class CvCity *, class std::vector<class NiColorA, class std::allocator<class NiColorA>> &)`
- `public: void __thiscall CvGameTextMgr::getCityDataForAS(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: class CvWString const & __thiscall CvInitCore::getCivAdjective(enum PlayerTypes, unsigned int) const`
- `public: class CvWString const & __thiscall CvInitCore::getCivAdjectiveKey(enum PlayerTypes) const`
- `public: class CvWString const & __thiscall CvInitCore::getCivDescription(enum PlayerTypes, unsigned int) const`
- `public: class CvWString const & __thiscall CvInitCore::getCivDescriptionKey(enum PlayerTypes) const`
- `public: class CvWString const & __thiscall CvInitCore::getCivPassword(enum PlayerTypes) const`
- `public: class CvWString const & __thiscall CvInitCore::getCivShortDesc(enum PlayerTypes, unsigned int) const`
- `public: class CvWString const & __thiscall CvInitCore::getCivShortDescKey(enum PlayerTypes) const`
- `public: class CvWString const & __thiscall CvInitCore::getClimateKey(class CvWString &) const`
- `public: void __thiscall CvTeam::getCompletedSpaceshipProjects(class std::map<enum ProjectTypes, int, struct std::less<enum ProjectTypes>, class std::allocator<struct std::pair<enum ProjectTypes const, int>>> &) const`
- `public: void __thiscall CvGameTextMgr::getCorporationDataForWB(bool, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: class std::list<class CvDiploParameters *, class std::allocator<class CvDiploParameters *>> const & __thiscall CvPlayer::getDiplomacy(void) const`
- `public: class CvString const & __thiscall CvInitCore::getEmail(enum PlayerTypes) const`
- `public: class CvWString const & __thiscall CvInitCore::getEraKey(class CvWString &) const`
- `public: class std::vector<enum EntityEventTypes, class std::allocator<enum EntityEventTypes>> const & __thiscall CvUnitFormationInfo::getEventTypes(void) const`
- `public: class CvWString const & __thiscall CvInitCore::getFlagDecal(enum PlayerTypes) const`
- `public: class CvWString __thiscall CvPlayer::getFlagDecal(void) const`
- `public: void __thiscall CvGameTextMgr::getFontSymbols(class std::vector<class std::vector<unsigned short, class std::allocator<unsigned short>>, class std::allocator<class std::vector<unsigned short, class std::allocator<unsigned short>>>> &, class std::vector<int, class std::allocator<int>> &)`
- `public: bool __thiscall CvCity::getFoodBarPercentages(class std::vector<float, class std::allocator<float>> &) const`
- `public: class CvString & __thiscall CvGlobals::getFootstepAudioTags(int)`
- `public: class std::list<class CvTalkingHeadMessage, class std::allocator<class CvTalkingHeadMessage>> const & __thiscall CvPlayer::getGameMessages(void) const`
- `public: class CvWString const & __thiscall CvInitCore::getGameSpeedKey(class CvWString &) const`
- `public: void __thiscall CvEventReporter::getGameStatistics(class std::vector<struct CvStatBase *, class std::allocator<struct CvStatBase *>> &)`
- `public: void __thiscall CvPlayer::getGlobeLayerColors(enum GlobeLayerTypes, int, class std::vector<class NiColorA, class std::allocator<class NiColorA>> &, class std::vector<struct CvPlotIndicatorData, class std::allocator<struct CvPlotIndicatorData>> &) const`
- `public: void __thiscall CvGameTextMgr::getGlobeLayerName(enum GlobeLayerTypes, int, class CvWString &)`
- `public: void __thiscall CvGame::getGlobeLayers(class std::vector<struct CvGlobeLayerData, class std::allocator<struct CvGlobeLayerData>> &) const`
- `public: bool __thiscall CvPlayer::getHeadingTradeString(enum PlayerTypes, enum TradeableItems, class CvWString &, class CvString &) const`
- `public: class CvString const & __thiscall CvTalkingHeadMessage::getIcon(void) const`
- `public: void __thiscall CvGameTextMgr::getImprovementDataForAS(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getImprovementDataForWB(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getInterfaceCenterText(class CvWString &)`
- `public: class std::vector<class CvInterfaceModeInfo *, class std::allocator<class CvInterfaceModeInfo *>> & __thiscall CvGlobals::getInterfaceModeInfo(void)`
- `public: bool __thiscall CvPlayer::getItemTradeString(enum PlayerTypes, bool, bool, struct TradeData const &, class CvWString &, class CvString &) const`
- `public: void __thiscall CvUnit::getLayerAnimationPaths(class std::vector<enum AnimationPathTypes, class std::allocator<enum AnimationPathTypes>> &) const`
- `public: class CvWString const & __thiscall CvInitCore::getLeaderName(enum PlayerTypes, unsigned int) const`
- `public: class CvWString const & __thiscall CvInitCore::getLeaderNameKey(enum PlayerTypes) const`
- `public: class std::basic_string<char, struct std::char_traits<char>, class std::allocator<char>> __thiscall CvMainMenuInfo::getLoading(void) const`
- `public: class std::basic_string<char, struct std::char_traits<char>, class std::allocator<char>> __thiscall CvMainMenuInfo::getLoadingSlideshow(void) const`
- `public: class CvWString __thiscall CvInitCore::getMapScriptName(void) const`
- `public: class CvWString const __thiscall CvCity::getName(unsigned int) const`
- `public: class CvWString const & __thiscall CvGame::getName(void)`
- `public: class CvWString const __thiscall CvUnit::getName(unsigned int) const`
- `public: class CvString const & __thiscall CvPopupInfo::getOnClickedPythonCallback(void) const`
- `public: class CvString const & __thiscall CvPopupInfo::getOnFocusPythonCallback(void) const`
- `public: class std::vector<struct std::pair<int, float>, class std::allocator<struct std::pair<int, float>>> * __thiscall CvAnimationPathInfo::getPath(void)`
- `public: class CvString const __thiscall CvPlayer::getPbemEmailAddress(void) const`
- `public: void __thiscall CvEventReporter::getPlayerStatistics(enum PlayerTypes, class std::vector<struct CvStatBase *, class std::allocator<struct CvStatBase *>> &)`
- `public: void __thiscall CvGame::getPlotUnits(class CvPlot const *, class std::vector<class CvUnit *, class std::allocator<class CvUnit *>> &) const`
- `public: class std::list<class CvPopupInfo *, class std::allocator<class CvPopupInfo *>> const & __thiscall CvPlayer::getPopups(void) const`
- `public: bool __thiscall CvCity::getProductionBarPercentages(class std::vector<float, class std::allocator<float>> &) const`
- `public: void __thiscall CvGameTextMgr::getPromotionDataForWB(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: class CvString const & __thiscall CvPopupInfo::getPythonButtonArt(int) const`
- `public: class CvWString const & __thiscall CvPopupInfo::getPythonButtonText(int) const`
- `public: class CvString const & __thiscall CvInitCore::getPythonCheck(enum PlayerTypes) const`
- `public: class CvString const & __thiscall CvPopupInfo::getPythonModule(void) const`
- `public: void __thiscall CvGameTextMgr::getReligionDataForWB(bool, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: class std::basic_string<char, struct std::char_traits<char>, class std::allocator<char>> __thiscall CvMainMenuInfo::getScene(void) const`
- `public: class std::basic_string<char, struct std::char_traits<char>, class std::allocator<char>> __thiscall CvMainMenuInfo::getSceneNoShader(void) const`
- `public: class CvWString const & __thiscall CvInitCore::getSeaLevelKey(class CvWString &) const`
- `public: class CvString const & __thiscall CvInitCore::getSmtpHost(enum PlayerTypes) const`
- `public: class CvString const __thiscall CvPlayer::getSmtpHost(void) const`
- `public: class CvString const & __thiscall CvTalkingHeadMessage::getSound(void) const`
- `public: class std::basic_string<char, struct std::char_traits<char>, class std::allocator<char>> __thiscall CvMainMenuInfo::getSoundtrack(void) const`
- `public: void __thiscall CvGameTextMgr::getTechDataForAS(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getTechDataForWB(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getTerrainDataForWB(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &, class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getTerritoryDataForWB(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: class CvWString const & __thiscall CvPopupInfo::getText(void) const`
- `public: void __thiscall CvGameTextMgr::getTradeScreenHeader(class CvWString &, enum PlayerTypes, enum PlayerTypes, bool)`
- `public: void __thiscall CvGameTextMgr::getTradeScreenIcons(class std::vector<struct std::pair<class CvString, struct CvWidgetDataStruct>, class std::allocator<struct std::pair<class CvString, struct CvWidgetDataStruct>>> &, enum PlayerTypes)`
- `public: void __thiscall CvGameTextMgr::getTradeScreenTitleIcon(class CvString &, struct CvWidgetDataStruct &, enum PlayerTypes)`
- `public: void __thiscall CvGameTextMgr::getTurnTimerText(class CvWString &)`
- `public: void __thiscall CvGameTextMgr::getUnitDataForAS(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getUnitDataForWB(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvGameTextMgr::getVisibilityDataForAS(class std::vector<struct CvWBData, class std::allocator<struct CvWBData>> &)`
- `public: void __thiscall CvCity::getVisibleBuildings(class std::list<enum BuildingTypes, class std::allocator<enum BuildingTypes>> &, int &)`
- `public: void __thiscall CvCity::getVisibleEffects(enum ZoomLevelTypes, class std::vector<char const *, class std::allocator<char const *>> &)`
- `public: class std::vector<struct std::pair<float, float>, class std::allocator<struct std::pair<float, float>>> const & __thiscall CvCity::getWallOverridePoints(void) const`
- `public: class CvWString const & __thiscall CvInitCore::getWorldSizeKey(class CvWString &) const`
- `public: class CvString const & __thiscall CvInitCore::getXMLCheck(enum PlayerTypes) const`
- `public: static void __cdecl CvDllTranslator::initializeTags(class CvWString &, class CvWString &, class CvWString &, class CvWString &, class CvWString &, class CvWString &, class CvWString &, class std::map<class std::basic_string<unsigned short, struct std::char_traits<unsigned short>, class std::allocator<unsigned short>>, class CvWString, struct std::less<class std::basic_string<unsigned short, struct std::char_traits<unsigned short>, class std::allocator<unsigned short>>>, class std::allocator<struct std::pair<class std::basic_string<unsigned short, struct std::char_traits<unsigned short>, class std::allocator<unsigned short>> const, class CvWString>>> &, class std::map<class std::basic_string<unsigned short, struct std::char_traits<unsigned short>, class std::allocator<unsigned short>>, class CvWString, struct std::less<class std::basic_string<unsigned short, struct std::char_traits<unsigned short>, class std::allocator<unsigned short>>>, class std::allocator<struct std::pair<class std::basic_string<unsigned short, struct std::char_traits<unsigned short>, class std::allocator<unsigned short>> const, class CvWString>>> &)`
- `public: bool __thiscall CvDeal::isCancelable(enum PlayerTypes, class CvWString *)`
- `public: bool __thiscall CvGame::isSoundtrackOverride(class CvString &) const`
- `public: void __thiscall CvGame::loadBuildQueue(class CvString const &) const`
- `public: static bool __cdecl CvDllTranslator::replaceCt(class CvWString const &, int, class CvWString &)`
- `public: static bool __cdecl CvDllTranslator::replaceOur(class CvWString const &, int, class CvWString &)`
- `public: void __thiscall CvInitCore::setAdminPassword(class CvWString const &, bool)`
- `public: void __thiscall CvInitCore::setCivAdjective(enum PlayerTypes, class CvWString const &)`
- `public: void __thiscall CvInitCore::setCivDescription(enum PlayerTypes, class CvWString const &)`
- `public: void __thiscall CvInitCore::setCivPassword(enum PlayerTypes, class CvWString const &, bool)`
- `public: void __thiscall CvInitCore::setCivShortDesc(enum PlayerTypes, class CvWString const &)`
- `public: void __thiscall CvInitCore::setClimate(class CvWString const &)`
- `public: void __thiscall CvInitCore::setEmail(enum PlayerTypes, class CvString const &)`
- `public: void __thiscall CvInitCore::setEra(class CvWString const &)`
- `public: void __thiscall CvInitCore::setFlagDecal(enum PlayerTypes, class CvWString const &)`
- `public: void __thiscall CvInitCore::setGameName(class CvWString const &)`
- `public: void __thiscall CvInitCore::setGamePassword(class CvWString const &)`
- `public: void __thiscall CvInitCore::setGameSpeed(class CvWString const &)`
- `public: void __thiscall CvInitCore::setLeaderName(enum PlayerTypes, class CvWString const &)`
- `public: void __thiscall CvInitCore::setMapScriptName(class CvWString const &)`
- `public: void __thiscall CvGameTextMgr::setMinimizePopupHelp(class CvWString &, class CvPopupInfo const &)`
- `public: void __thiscall CvInitCore::setPythonCheck(enum PlayerTypes, class CvString const &)`
- `public: void __thiscall CvInitCore::setSeaLevel(class CvWString const &)`
- `public: void __thiscall CvInitCore::setSmtpHost(enum PlayerTypes, class CvString const &)`
- `public: void __thiscall CvGameTextMgr::setTimeStr(class CvWString &, int, bool)`
- `public: void __thiscall CvInitCore::setType(class CvWString const &)`
- `public: void __thiscall CvInitCore::setWorldSize(class CvWString const &)`
- `public: void __thiscall CvInitCore::setXMLCheck(enum PlayerTypes, class CvString const &)`
- `public: void __thiscall CvGame::startFlyoutMenu(class CvPlot const *, class std::vector<struct CvFlyoutMenuData, class std::allocator<struct CvFlyoutMenuData>> &) const`

## Virtual and data symbols

- [dtor, virtual] `public: virtual __thiscall CvInfoBase::~CvInfoBase(void)`
- [dtor, virtual] `public: virtual __thiscall CvPopupInfo::~CvPopupInfo(void)`
- [dtor, virtual] `public: virtual __thiscall CvRandom::~CvRandom(void)`
- [dtor, virtual] `public: virtual __thiscall CvSelectionGroupAI::~CvSelectionGroupAI(void)`
- [dtor, virtual] `public: virtual __thiscall CvTalkingHeadMessage::~CvTalkingHeadMessage(void)`
