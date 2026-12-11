// Phase 5 profiler: see CoreProfile.h.
#include "CvGameCoreDLL.h"
#include "CoreProfile.h"

#ifdef ORACLE_LOG
#include "CvGlobals.h"
#include "CvDLLUtilityIFaceBase.h"
#include <stdio.h>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

namespace
{
	struct Slot
	{
		std::string name;
		int calls;
		__int64 incl;
		__int64 excl;
		int depth;   // > 0 while running: recursive entries add to exclusive time only
	};

	std::vector<Slot>& slots() { static std::vector<Slot> v; return v; }
	std::map<std::string, int>& byName() { static std::map<std::string, int> m; return m; }

	// The running scopes' child-time accumulators, innermost last.
	std::vector<__int64*>& stack() { static std::vector<__int64*> v; return v; }

	__int64 now()
	{
		LARGE_INTEGER t;
		QueryPerformanceCounter(&t);
		return t.QuadPart;
	}

	double toMs(__int64 t)
	{
		static double dFreq = 0.0;
		if (dFreq == 0.0)
		{
			LARGE_INTEGER f;
			QueryPerformanceFrequency(&f);
			dFreq = (double)f.QuadPart;
		}
		return (double)t * 1000.0 / dFreq;
	}

	struct Lock
	{
		CRITICAL_SECTION cs;
		Lock() { InitializeCriticalSection(&cs); }
	};
	CRITICAL_SECTION& lock() { static Lock l; return l.cs; }

	volatile DWORD s_dwMainThread = 0;

	bool byIncl(const Slot* a, const Slot* b) { return a->incl > b->incl || (a->incl == b->incl && a->name < b->name); }
}

void coreProfSetMainThread()
{
	s_dwMainThread = GetCurrentThreadId();
}

int coreProfSlot(const char* szName)
{
	EnterCriticalSection(&lock());
	int iSlot;
	std::map<std::string, int>::const_iterator it = byName().find(szName);
	if (it != byName().end())
	{
		iSlot = it->second;
	}
	else
	{
		Slot s = { szName, 0, 0, 0, 0 };
		slots().push_back(s);
		iSlot = (int)slots().size() - 1;
		byName()[szName] = iSlot;
	}
	LeaveCriticalSection(&lock());
	return iSlot;
}

int coreProfSlot2(const char* szA, const char* szB)
{
	// Python calls are keyed by the (module, function) pointers of the call site first, so the common case is one
	// pointer-pair lookup, not a string build.
	// Only the main thread gets here with timing on; other threads are turned away before the cache.
	if (s_dwMainThread == 0 || GetCurrentThreadId() != s_dwMainThread)
	{
		return 0;
	}
	static std::map<std::pair<const void*, const void*>, int> s_cache;
	std::pair<const void*, const void*> key(szA, szB);
	std::map<std::pair<const void*, const void*>, int>::const_iterator it = s_cache.find(key);
	if (it != s_cache.end())
	{
		return it->second;
	}
	std::string name = "py ";
	name += szA ? szA : "?";
	name += ".";
	name += szB ? szB : "?";
	int iSlot = coreProfSlot(name.c_str());
	s_cache[key] = iSlot;
	return iSlot;
}

bool coreProfEnter(int iSlot, __int64* piStart, __int64* piChildren)
{
	if (s_dwMainThread == 0 || GetCurrentThreadId() != s_dwMainThread)
	{
		return false;
	}
	*piChildren = 0;
	slots()[iSlot].depth++;
	stack().push_back(piChildren);
	*piStart = now();
	return true;
}

void coreProfLeave(int iSlot, __int64 iStart, __int64 iChildren)
{
	__int64 iTotal = now() - iStart;
	Slot& s = slots()[iSlot];
	s.calls++;
	s.depth--;
	if (s.depth == 0)
	{
		s.incl += iTotal;   // the outermost entry only, so recursion isn't counted twice
	}
	s.excl += iTotal - iChildren;
	stack().pop_back();
	if (!stack().empty())
	{
		*stack().back() += iTotal;
	}
}

void coreProfWriteTurn(int iTurn)
{
	CvString szDir = gDLL->getModName(true);
	if (szDir.empty())
	{
		return;
	}
	szDir += "Oracle";
	CreateDirectoryA(szDir.c_str(), NULL);
	CvString szFile = szDir + "\\profile.log";
	FILE* f = fopen(szFile.c_str(), "a");
	if (f == NULL)
	{
		return;
	}

	std::vector<Slot*> used;
	for (size_t i = 0; i < slots().size(); i++)
	{
		if (slots()[i].calls > 0)
		{
			used.push_back(&slots()[i]);
		}
	}
	std::sort(used.begin(), used.end(), byIncl);

	fprintf(f, "T %d\n", iTurn);
	for (size_t i = 0; i < used.size(); i++)
	{
		fprintf(f, "  %.1f %.1f %d %s\n", toMs(used[i]->incl), toMs(used[i]->excl), used[i]->calls, used[i]->name.c_str());
	}
	fclose(f);

	for (size_t i = 0; i < slots().size(); i++)
	{
		slots()[i].calls = 0;
		slots()[i].incl = 0;
		slots()[i].excl = 0;
	}
}

#endif
