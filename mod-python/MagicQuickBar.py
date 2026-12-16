## MagicQuickBar.py
## Which spells each player has hidden from the main screen's spell bar (summons, enchantments, terraforming).
##
## Stored in the game's script data, so it is saved with the game and each hotseat player keeps their own list.
## The format is the one sdToolKit uses (SdToolKitCustom.py): a pickled dict on CyGame().getScriptData() with one
## pickled entry per mod, so it lives alongside any other sdToolKit data. Nothing in the game rules reads it.

from CvPythonExtensions import *
import cPickle as pickle

MOD_ID = "MoMQuickBar"

_szCachedRaw = None
_dCachedHidden = {}


def _loadTable():
	"Returns (game table, this mod's table)."
	try:
		cyTable = pickle.loads(CyGame().getScriptData())
	except:
		cyTable = {}
	try:
		mTable = pickle.loads(cyTable[MOD_ID])
	except:
		mTable = {}
	return cyTable, mTable


def _hiddenTable():
	"This mod's table {player: [project, ...]}, re-read only when the game's script data changed."
	global _szCachedRaw, _dCachedHidden
	szRaw = CyGame().getScriptData()
	if szRaw != _szCachedRaw:
		cyTable, mTable = _loadTable()
		_dCachedHidden = mTable
		_szCachedRaw = szRaw
	return _dCachedHidden


def getHidden(ePlayer):
	"The projects player ePlayer has hidden, as a dict {project: True}."
	dResult = {}
	for iProject in _hiddenTable().get(ePlayer, []):
		dResult[iProject] = True
	return dResult


def isHidden(ePlayer, iProject):
	return iProject in _hiddenTable().get(ePlayer, [])


def toggle(ePlayer, iProject):
	"Hides a shown spell or shows a hidden one; returns True when it is now hidden."
	global _szCachedRaw
	cyTable, mTable = _loadTable()
	lHidden = list(mTable.get(ePlayer, []))
	if iProject in lHidden:
		lHidden.remove(iProject)
		bHidden = False
	else:
		lHidden.append(iProject)
		bHidden = True
	mTable[ePlayer] = lHidden
	cyTable[MOD_ID] = pickle.dumps(mTable)
	CyGame().setScriptData(pickle.dumps(cyTable))
	_szCachedRaw = None
	return bHidden
