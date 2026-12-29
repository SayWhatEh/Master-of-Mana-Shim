# To do

Wishes and known issues, collected with the maintainer. Newest first within each section. Discuss the design with the
maintainer before starting the larger items.

## Larger work (discuss first)

- **AI defence when losing a war** (2026-12-19). The AI defends poorly: it relies on the usual garrison of about
  4 units per city. A civ that is getting beaten should turtle: reinforce the cities closest to the enemy, and only
  strike back once the attackers are worn down. Starting points: `AIGROUP_CITY_DEFENSE` / `AIGROUP_RESERVE`
  (`AI_Group.cpp`, `update_Reserve_ReinforceCities`, `update_City_Defense`), `AI_War.cpp`, and the city danger
  values (`AI_getPlotDanger`, `AI_isPlotThreatened`). The `Oracle\idle.log` and `AIWAR_TRACE=1` diagnostics
  (FINDINGS "AI: idle invasion stacks") show what AI groups do each turn.
- **Event costs and rewards** (2026-12-19). Many random events have ancient costs and rewards that make no
  difference in this mod, for example +10 culture when a city needs 20,000 for its next border growth. Go through
  them all and scale them to the mod's economy (probably relative to the game state, or as percentages). Events are
  in the mod's XML (`CIV4EventInfos.xml`, `CIV4EventTriggerInfos.xml`) and Python (`CvRandomEventInterface.py`);
  stage them from the maintainer's mod folder.

## Back pocket

- **Responsive AI turns** (2026-12-28, the maintainer's idea, parked). The framerate drops because each
  `CvGame::update` call can run a whole AI phase (turn change, one player's unit moves) before the exe draws again.
  A second AI thread is not realistic: the exe reads core objects inline while drawing, the core calls ~700 exe/Python
  services that must stay on the main thread, and Civ4's AI executes each move at once (combat, captures), so a world
  copy would have to become the real game. Plan instead: spread the AI work over frames in fixed work chunks (not
  milliseconds, so multiplayer stays in step and the oracle stays deterministic). First step: an oracle frame log
  (duration and phase of each `update` call) to find the long frames. Some stutter may be the exe's unit animations.

## Smaller issues

- **Heap fault while the mod loads** (seen 2026-12-28, also in earlier sessions with older builds). During XML loading,
  `SetGlobalClassInfoTwoPassReplacement<CvTerrainInfo>` deletes a replaced info; its destructor frees an array through
  `gDLL->delMemArray` and the heap faults (`ntdll+0x93299`, read of an unmapped address). The game catches it and plays
  on. Probably memory freed by the exe that the core allocated, or freed twice. Look at the CvTerrainInfo destructor.
- **`AI_stackAttackCity` can still pick a target it can't enter** (2026-12-28; FINDINGS "AI: endless barbarian turn").
  Left alone on purpose; the 200-update safety net ends such a loop. Check `Oracle\stuck.log` (`E` lines) if turns get slow.

- **Slow invasion stacks lose the race** (2026-12-21). A stack that picks a weak city (see FINDINGS "AI: stacks
  that never pick another target") withdraws as soon as the defender moves units within 2 tiles. Stacks with
  1-move siege units need several turns to arrive, so they rarely take anything. Options: let the fast units go
  ahead when the city is empty, or commit once adjacent.

- **Workers stuck next to their build plot** (2026-12-19). Worker AI groups stand on the plot next to their mission
  plot for 20+ turns with full moves: `CvAIGroup::update_Worker` re-issues a move order every turn to a plot they
  can't enter, and never picks another. Seen in `Oracle\idle.log` (FINDINGS "AI: idle invasion stacks").
- **Empty invasion groups every turn** (2026-12-19). Some players create a new `AIGROUP_CITY_INVASION` group with 0
  units and the same target every turn (`AI_War.cpp`, around `initAIGroup(AIGROUP_CITY_INVASION)`).
- **Culture bar icon cap** (2026-12-16). The culture bar on the main screen shows at most 10 guild techs; the spell
  bar got rows for the same problem (`mod-python/Screens/CvMainInterface.py`, `updateCultureStrings`).
- **Leftover input code in the magic screens** (2026-12-16). `CvMagicScreen.handleInput` still has code copied
  from the foreign advisor (leaderhead clicks, a +/- toggle) that does nothing.
- **Unexplained exe fault** (2026-12-16). Once, a 64K-character copy from NULL inside the exe, called from a Python
  screen through Boost.Python; the game caught it (FINDINGS "Post-release"). Look again if it ever crashes.

## Release

- **Release 2**: published 2026-12-29 (docs/RELEASES.md).
- **Release 3**: merge >TMC<'s "Master of Mana - Extended 0.9" (CivFanatics thread, page 33): he changed the DLL to
  add spells and fix epic destinies. Needs his DLL source. Until then our DLL is for Master of Mana Tweaked only.
  Checked 2026-12-29 (the maintainer's copy of the 0.9/0.91 archive): its `Source\` folder is the old 2013 Master of
  Mana source (file dates 2013), not his. His `Assets\CvGameCoreDLL.dll` (VC7.1, linked 2026-02-03, 7,041,024 bytes)
  has exactly the same strings, image size and imports as the Tweaked DLL we started from (linked 2025-09-23), so it
  is the Tweaked source with code-only edits: 58 exported-function regions changed length by a few instructions
  (e.g. `canStartMission`, `CvGame::update`, `AI_getGreeting`, popup and widget code). Too scattered to rebuild from
  the binary; ask >TMC< for his source or a diff against Tweaked, then merge it into Dev Source as a reviewable diff.