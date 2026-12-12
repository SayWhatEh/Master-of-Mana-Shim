#pragma once
// Phase 5, step 2 (FINDINGS): an A* path finder in the core, so unit path searches no longer run in the exe and
// call back across the shim for every plot. It drives the same callbacks as the exe's FAStar (pathDestValid,
// pathHeuristic, pathCost, pathValid, pathAdd) on FAStarNode records, following "A* Explorer" (J. Matthews,
// AI Game Programming Wisdom), which Firaxis' FAStar is based on, with Civ4's notify codes (ASNC_*).
//
// Details FAStar's header doesn't show are variant switches; a comparison build (PATH_COMPARE) runs the variants
// next to the exe's search on every CvSelectionGroup::generatePath and logs where they differ.
#ifndef COREPATHFINDER_H
#define COREPATHFINDER_H

#include "FAStarNode.h"
#include <vector>

class FAStar;

struct CorePathVariant
{
	bool bTieAfter;      // open list: a new node goes after open nodes of equal f (else before them)
	int iOrder;          // children order: 0 dx outer, dy inner, ascending; 1 dy outer ascending; 2 as 0 descending;
	                     // 3 as 1 descending; 4 Civ4 directions N, NE, E, SE, S, SW, W, NW; 5 as 4 from S;
	                     // 6-9 mixed: one axis ascending, the other descending; 10-17 around the plot (CorePathFinder.cpp)
	bool bResortOpen;    // an open node whose cost improves is moved to its new place in the open list
	bool bReplaceEqual;  // a new parent of equal cost replaces the old one
	int iTieH;           // open nodes of equal f: 0 by age only, 1 smaller h first, 2 larger h first
};

class CorePathFinder
{
public:
	CorePathFinder();

	// As FAStar GeneratePath with the path callbacks: true if the destination was reached.
	// bReuse (as FAStar's): continue from the previous search's tree if it was for the same data, start and info.
	bool generatePath(const void* pData, int iStartX, int iStartY, int iDestX, int iDestY, int iInfo,
		const CorePathVariant& kVariant, bool bReuse = false);
	FAStarNode* getLastNode() const { return m_pBest; }
	int getExpanded() const { return m_iExpanded; }   // nodes expanded by the last generatePath call (diagnostics)
	void forceReset() { m_bTreeValid = false; }
	void markFailed() { m_pBest = 0; m_bTreeValid = false; }   // a search answered "no path" without running
	// The node of the last search at a plot, or NULL if that search never reached it (diagnostics).
	const FAStarNode* nodeIfSearched(int iX, int iY) const
	{
		int iIndex = iY * m_iWidth + iX;
		return (iIndex >= 0 && iIndex < (int)m_aiStamp.size() && m_aiStamp[iIndex] == m_iStamp) ? &m_aNodes[iIndex] : 0;
	}   // as FAStar ForceReset: the next search starts fresh

	// For the core-side FAStar interface adapters: the callbacks get this finder's address.
	FAStar* finder() const { return (FAStar*)this; }
	int getInfo() const { return m_iInfo; }
	int getStartX() const { return m_iStartX; }
	int getStartY() const { return m_iStartY; }
	int getDestX() const { return m_iDestX; }
	int getDestY() const { return m_iDestY; }

	// Per-search memo for pathValid: whether the group can move through (or attack into) a plot. pathValid tests the
	// plot moved FROM, so without it the same answer is computed once per child of every expanded plot. Cleared at
	// the start of every generatePath call (not kept with a reused tree), so the answers are always the check's own.
	// Returns -1 if not known yet.
	int plotMemo(int iX, int iY) const
	{
		int iIndex = iY * m_iWidth + iX;
		return (m_aiMemoStamp[iIndex] == m_iMemoStamp) ? m_aiMemo[iIndex] : -1;
	}
	void setPlotMemo(int iX, int iY, int iValue)
	{
		int iIndex = iY * m_iWidth + iX;
		m_aiMemoStamp[iIndex] = m_iMemoStamp;
		m_aiMemo[iIndex] = iValue;
	}

private:
	FAStarNode* nodeAt(int iX, int iY, bool* pbNew);
	void addToOpen(FAStarNode* pNode);
	void removeFromOpen(FAStarNode* pNode);
	void createChildren(FAStarNode* pNode);
	void linkChild(FAStarNode* pParent, int iX, int iY);
	void updateParents(FAStarNode* pNode);

	// The open list is a binary heap of (f, insertion number) entries: smallest f first and, among equal f, the newest
	// first unless bTieAfter. That is the same order A* Explorer's sorted list gives (it inserts before the first node
	// of equal or larger f), at O(log n) instead of O(n). A node that is re-inserted gets a new number; entries whose
	// number no longer matches the node's (or whose node left the open list) are skipped when popped.
	struct OpenEntry
	{
		int iTotalCost;
		int iHeuristicCost;
		unsigned int uSeq;
		FAStarNode* pNode;
	};
	struct OpenAfter
	{
		const CorePathVariant* pVariant;
		bool operator()(const OpenEntry& a, const OpenEntry& b) const;   // a comes after b
	};
	std::vector<OpenEntry> m_aOpen;
	std::vector<unsigned int> m_auSeq;   // per plot: the insertion number of its live open entry
	unsigned int m_uNextSeq;
	FAStarNode* popOpen();

	std::vector<int> m_aiMemo;
	std::vector<int> m_aiMemoStamp;
	int m_iMemoStamp;
	int m_iExpanded;

	std::vector<FAStarNode> m_aNodes;   // one per plot
	std::vector<int> m_aiStamp;         // m_aNodes[i] belongs to the current search if m_aiStamp[i] == m_iStamp
	int m_iStamp;
	FAStarNode* m_pOpen;                // sorted by m_iTotalCost
	FAStarNode* m_pClosed;
	FAStarNode* m_pBest;
	FAStarNode* m_pStack;
	const void* m_pData;
	CorePathVariant m_kVariant;
	int m_iInfo;
	int m_iStartX, m_iStartY, m_iDestX, m_iDestY;
	int m_iWidth, m_iHeight;
	bool m_bTreeValid;   // the lists hold a finished search's tree (for bReuse)
	bool m_bWrapX, m_bWrapY;
};

// The core's path finder whose search is running, if any (the FAStar adapters answer for it).
extern CorePathFinder* g_pCorePathActive;
inline bool corePathOwns(const FAStar* pFinder) { return g_pCorePathActive != 0 && pFinder == g_pCorePathActive->finder(); }

#endif
