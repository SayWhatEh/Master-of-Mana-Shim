# Mod Python changes

Files here mirror the mod's `Assets\Python\` folder (Master of Mana Tweaked). They are the files this project
changed; the first commit of each file is the mod's original, so `git log -p` shows the changes.

To install: copy them over the same paths in `Mods\Master of Mana Tweaked\Assets\Python\` (back up first).
In multiplayer every player needs the same files.

| File | Change |
|---|---|
| `Screens/CvMainInterface.py` | Spell bar: rows of 10 as needed, fourth "All spells" mode, hidden spells left out; culture bar moves below it; "Empire Culture" opens the Guilds tab, "New Trait" the Traits tab |
| `Screens/CvMagicScreen.py` | Summoning/terraforming/enchantment/miracle lists are tables with a Bar column (X shown, O hidden; click the row's Bar cell to switch) |
| `MagicQuickBar.py` (new) | Stores each player's hidden spells in the game's script data (sdToolKit format), so they are saved with the game |
| `Contrib/TechWindow.py` | Spell research splash (detailed tech window): the spell's name shows the spell research screen's hover help and opens that screen on the spell's school tab |
| `CvGameUtils.py` | Hover help for that name (`WIDGET_PYTHON` 7712) |
