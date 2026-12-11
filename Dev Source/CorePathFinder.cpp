// Phase 5, step 2: see CorePathFinder.h.
#include "CvGameCoreDLL.h"
#include "CorePathFinder.h"
#include "CvGameCoreUtils.h"
#include "CvMap.h"
#include "CvGlobals.h"

CorePathFinder* g_pCorePathActive = 0;

namespace
{
	// Makes this finder the active one for the callbacks and restores the previous one on the way out.
	struct ActiveFinder
	{
		CorePathFinder* m_pPrev;
		explicit ActiveFinder(CorePathFinder* p) : m_pPrev(g_pCorePathActive) { g_pCorePathActive = p; }
		~ActiveFinder() { g_pCorePathActive = m_pPrev; }
	};
}

CorePathFinder::CorePathFinder() : m_iStamp(0), m_pOpen(0), m_pClosed(0), m_pBest(0), m_pStack(0), m_pData(0),
	m_iInfo(0), m_iStartX(-1), m_iStartY(-1), m_iDestX(-1), m_iDestY(-1), m_iWidth(0), m_iHeight(0),
	m_bWrapX(false), m_bWrapY(false), m_bTreeValid(false)
{
	CorePathVariant v = { false, 0, false, false, 0 };
	m_kVariant = v;
}

FAStarNode* CorePathFinder::nodeAt(int iX, int iY, bool* pbNew)
{
	int iIndex = iY * m_iWidth + iX;
	FAStarNode* pNode = &m_aNodes[iIndex];
	if (m_aiStamp[iIndex] != m_iStamp)
	{
		m_aiStamp[iIndex] = m_iStamp;
		pNode->clear();
		pNode->m_iX = iX;
		pNode->m_iY = iY;
		*pbNew = true;
	}
	else
	{
		*pbNew = false;
	}
	return pNode;
}

void CorePathFinder::addToOpen(FAStarNode* pNode)
{
	pNode->m_eFAStarListType = FASTARLIST_OPEN;
	FAStarNode* pPrev = 0;
	FAStarNode* pLoop = m_pOpen;
	while (pLoop != 0)
	{
		bool bBefore;
		if (pNode->m_iTotalCost != pLoop->m_iTotalCost)
		{
			bBefore = pNode->m_iTotalCost < pLoop->m_iTotalCost;
		}
		else if (m_kVariant.iTieH != 0 && pNode->m_iHeuristicCost != pLoop->m_iHeuristicCost)
		{
			bBefore = (m_kVariant.iTieH == 1) ? (pNode->m_iHeuristicCost < pLoop->m_iHeuristicCost)
				: (pNode->m_iHeuristicCost > pLoop->m_iHeuristicCost);
		}
		else
		{
			bBefore = !m_kVariant.bTieAfter;
		}
		if (bBefore)
		{
			break;
		}
		pPrev = pLoop;
		pLoop = pLoop->m_pNext;
	}
	pNode->m_pNext = pLoop;
	pNode->m_pPrev = pPrev;
	if (pLoop != 0)
	{
		pLoop->m_pPrev = pNode;
	}
	if (pPrev != 0)
	{
		pPrev->m_pNext = pNode;
	}
	else
	{
		m_pOpen = pNode;
	}
}

void CorePathFinder::removeFromOpen(FAStarNode* pNode)
{
	if (pNode->m_pPrev != 0)
	{
		pNode->m_pPrev->m_pNext = pNode->m_pNext;
	}
	else
	{
		m_pOpen = pNode->m_pNext;
	}
	if (pNode->m_pNext != 0)
	{
		pNode->m_pNext->m_pPrev = pNode->m_pPrev;
	}
	pNode->m_pNext = 0;
	pNode->m_pPrev = 0;
	pNode->m_eFAStarListType = NO_FASTARLIST;
}

bool CorePathFinder::generatePath(const void* pData, int iStartX, int iStartY, int iDestX, int iDestY, int iInfo,
	const CorePathVariant& kVariant, bool bReuse)
{
	CvMap& kMap = GC.getMapINLINE();
	if (m_iWidth != kMap.getGridWidthINLINE() || m_iHeight != kMap.getGridHeightINLINE())
	{
		m_iWidth = kMap.getGridWidthINLINE();
		m_iHeight = kMap.getGridHeightINLINE();
		m_aNodes.assign(m_iWidth * m_iHeight, FAStarNode());
		m_aiStamp.assign(m_iWidth * m_iHeight, 0);
		m_iStamp = 0;
		m_bTreeValid = false;
	}
	m_bWrapX = kMap.isWrapXINLINE();
	m_bWrapY = kMap.isWrapYINLINE();

	bool bContinue = bReuse && m_bTreeValid && pData == m_pData && iStartX == m_iStartX && iStartY == m_iStartY
		&& iInfo == m_iInfo;
	m_pData = pData;
	m_kVariant = kVariant;
	m_iInfo = iInfo;
	m_iStartX = iStartX;
	m_iStartY = iStartY;
	m_iDestX = iDestX;
	m_iDestY = iDestY;
	m_bTreeValid = true;

	ActiveFinder active(this);

	if (!bContinue)
	{
		if (++m_iStamp == 0)
		{
			m_aiStamp.assign(m_aiStamp.size(), 0);
			m_iStamp = 1;
		}
		m_pOpen = 0;
		m_pClosed = 0;
		m_pBest = 0;
		m_pStack = 0;
	}

	if (!pathDestValid(iDestX, iDestY, pData, finder()))
	{
		m_pBest = 0;
		if (!bContinue)
		{
			m_bTreeValid = false;   // nothing was searched: there is no tree to continue
		}
		return false;
	}

	if (bContinue)
	{
		// The destination may already be in the tree: closed means its path is final.
		int iIndex = iDestY * m_iWidth + iDestX;
		if (m_aiStamp[iIndex] == m_iStamp && m_aNodes[iIndex].m_eFAStarListType == FASTARLIST_CLOSED)
		{
			m_pBest = &m_aNodes[iIndex];
			return true;
		}
	}
	else
	{
		bool bNew;
		FAStarNode* pStart = nodeAt(iStartX, iStartY, &bNew);
		pStart->m_iKnownCost = 0;
		pStart->m_iHeuristicCost = pathHeuristic(iStartX, iStartY, iDestX, iDestY);
		pStart->m_iTotalCost = pStart->m_iHeuristicCost;
		addToOpen(pStart);
		pathAdd(0, pStart, ASNC_INITIALADD, pData, finder());
	}

	while (m_pOpen != 0)
	{
		FAStarNode* pBest = m_pOpen;
		removeFromOpen(pBest);
		pBest->m_eFAStarListType = FASTARLIST_CLOSED;
		pBest->m_pNext = m_pClosed;
		m_pClosed = pBest;
		m_pBest = pBest;

		if (pBest->m_iX == iDestX && pBest->m_iY == iDestY)
		{
			return true;
		}
		createChildren(pBest);
	}
	m_pBest = 0;
	return false;
}

void CorePathFinder::createChildren(FAStarNode* pNode)
{
	static const int aaiOrder[18][8][2] =
	{
		{ {-1,-1}, {-1,0}, {-1,1}, {0,-1}, {0,1}, {1,-1}, {1,0}, {1,1} },
		{ {-1,-1}, {0,-1}, {1,-1}, {-1,0}, {1,0}, {-1,1}, {0,1}, {1,1} },
		{ {1,1}, {1,0}, {1,-1}, {0,1}, {0,-1}, {-1,1}, {-1,0}, {-1,-1} },
		{ {1,1}, {0,1}, {-1,1}, {1,0}, {-1,0}, {1,-1}, {0,-1}, {-1,-1} },
		{ {0,1}, {1,1}, {1,0}, {1,-1}, {0,-1}, {-1,-1}, {-1,0}, {-1,1} },
		{ {0,-1}, {-1,-1}, {-1,0}, {-1,1}, {0,1}, {1,1}, {1,0}, {1,-1} },
		{ {-1,1}, {-1,0}, {-1,-1}, {0,1}, {0,-1}, {1,1}, {1,0}, {1,-1} },   // 6: dx outer ascending, dy descending
		{ {1,-1}, {1,0}, {1,1}, {0,-1}, {0,1}, {-1,-1}, {-1,0}, {-1,1} },   // 7: dx outer descending, dy ascending
		{ {1,-1}, {0,-1}, {-1,-1}, {1,0}, {-1,0}, {1,1}, {0,1}, {-1,1} },   // 8: dy outer ascending, dx descending
		{ {-1,1}, {0,1}, {1,1}, {-1,0}, {1,0}, {-1,-1}, {0,-1}, {1,-1} },   // 9: dy outer descending, dx ascending
		{ {-1,1}, {-1,0}, {-1,-1}, {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1} },   // 10: around the plot, from (-1,1)
		{ {-1,0}, {-1,-1}, {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1} },   // 11: around the plot, from (-1,0)
		{ {-1,-1}, {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0} },   // 12: around the plot, from (-1,-1)
		{ {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1} },   // 13: around the plot, from (0,-1)
		{ {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}, {0,-1} },   // 14: around the plot, from (1,-1)
		{ {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}, {0,-1}, {1,-1} },   // 15: around the plot, from (1,0)
		{ {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}, {0,-1}, {1,-1}, {1,0} },   // 16: around the plot, from (1,1)
		{ {0,1}, {-1,1}, {-1,0}, {-1,-1}, {0,-1}, {1,-1}, {1,0}, {1,1} },   // 17: around the plot, from (0,1)
	};
	for (int iI = 0; iI < 8; iI++)
	{
		int iDX = aaiOrder[m_kVariant.iOrder][iI][0];
		int iDY = aaiOrder[m_kVariant.iOrder][iI][1];
		int iX = pNode->m_iX + iDX;
		int iY = pNode->m_iY + iDY;
		if (iX < 0 || iX >= m_iWidth)
		{
			if (!m_bWrapX)
			{
				continue;
			}
			iX = (iX + m_iWidth) % m_iWidth;
		}
		if (iY < 0 || iY >= m_iHeight)
		{
			if (!m_bWrapY)
			{
				continue;
			}
			iY = (iY + m_iHeight) % m_iHeight;
		}

		FAStarNode kTemp;
		kTemp.m_iX = iX;
		kTemp.m_iY = iY;
		if (!pathValid(pNode, &kTemp, 0, m_pData, finder()))
		{
			continue;
		}
		linkChild(pNode, iX, iY);
	}
}

void CorePathFinder::linkChild(FAStarNode* pParent, int iX, int iY)
{
	FAStarNode kTemp;
	kTemp.m_iX = iX;
	kTemp.m_iY = iY;
	int iKnownCost = pParent->m_iKnownCost + pathCost(pParent, &kTemp, 0, m_pData, finder());

	bool bNew;
	FAStarNode* pCheck = nodeAt(iX, iY, &bNew);
	if (!bNew && pCheck->m_eFAStarListType == FASTARLIST_OPEN)
	{
		if (pParent->m_iNumChildren < 8)
		{
			pParent->m_apChildren[pParent->m_iNumChildren++] = pCheck;
		}
		if (iKnownCost < pCheck->m_iKnownCost || (m_kVariant.bReplaceEqual && iKnownCost == pCheck->m_iKnownCost && pCheck->m_pParent != pParent))
		{
			pCheck->m_pParent = pParent;
			pCheck->m_iKnownCost = iKnownCost;
			pCheck->m_iTotalCost = iKnownCost + pCheck->m_iHeuristicCost;
			pathAdd(pParent, pCheck, ASNC_OPENADD_UP, m_pData, finder());
			if (m_kVariant.bResortOpen)
			{
				removeFromOpen(pCheck);
				addToOpen(pCheck);
			}
		}
	}
	else if (!bNew && pCheck->m_eFAStarListType == FASTARLIST_CLOSED)
	{
		if (pParent->m_iNumChildren < 8)
		{
			pParent->m_apChildren[pParent->m_iNumChildren++] = pCheck;
		}
		if (iKnownCost < pCheck->m_iKnownCost)
		{
			pCheck->m_pParent = pParent;
			pCheck->m_iKnownCost = iKnownCost;
			pCheck->m_iTotalCost = iKnownCost + pCheck->m_iHeuristicCost;
			pathAdd(pParent, pCheck, ASNC_CLOSEDADD_UP, m_pData, finder());
			updateParents(pCheck);
		}
	}
	else
	{
		pCheck->m_pParent = pParent;
		pCheck->m_iKnownCost = iKnownCost;
		pCheck->m_iHeuristicCost = pathHeuristic(iX, iY, m_iDestX, m_iDestY);
		pCheck->m_iTotalCost = iKnownCost + pCheck->m_iHeuristicCost;
		addToOpen(pCheck);
		if (pParent->m_iNumChildren < 8)
		{
			pParent->m_apChildren[pParent->m_iNumChildren++] = pCheck;
		}
		pathAdd(pParent, pCheck, ASNC_NEWADD, m_pData, finder());
	}
}

void CorePathFinder::updateParents(FAStarNode* pNode)
{
	// A closed node got a cheaper parent: pass the improvement on to its children (and theirs), with fresh costs and
	// data from the improved parents.
	m_pStack = 0;
	FAStarNode* pParent = pNode;
	while (pParent != 0)
	{
		for (int iI = 0; iI < pParent->m_iNumChildren; iI++)
		{
			FAStarNode* pKid = pParent->m_apChildren[iI];
			int iKnownCost = pParent->m_iKnownCost + pathCost(pParent, pKid, 0, m_pData, finder());
			if (iKnownCost < pKid->m_iKnownCost)
			{
				pKid->m_iKnownCost = iKnownCost;
				pKid->m_iTotalCost = iKnownCost + pKid->m_iHeuristicCost;
				pKid->m_pParent = pParent;
				pathAdd(pParent, pKid, ASNC_PARENTADD_UP, m_pData, finder());
				if (!pKid->m_bOnStack)
				{
					pKid->m_bOnStack = true;
					pKid->m_pStack = m_pStack;
					m_pStack = pKid;
				}
			}
		}
		pParent = m_pStack;
		if (pParent != 0)
		{
			m_pStack = pParent->m_pStack;
			pParent->m_pStack = 0;
			pParent->m_bOnStack = false;
		}
	}
}
