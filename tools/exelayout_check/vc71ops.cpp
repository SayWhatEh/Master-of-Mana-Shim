// VC7.1 side of the cross-compiler check: real std operations on objects the MSVC 2022 test builds and owns.
#include <string>
#include <vector>
#include <new>
typedef unsigned short wchar;
typedef std::basic_string<wchar> W;
typedef std::string A;
typedef std::vector<int> VI;
typedef std::vector<W> VW;
#define X extern "C" __declspec(dllexport)
X int  w_eq(void* o, const wchar* s) { return ((W*)o)->compare(s) == 0 && ((W*)o)->c_str()[((W*)o)->size()] == 0; }
X int  w_size(void* o) { return (int)((W*)o)->size(); }
X void w_assign(void* o, const wchar* s) { ((W*)o)->assign(s); }
X void w_append(void* o, const wchar* s) { ((W*)o)->append(s); }
X void w_construct(void* o, const wchar* s) { new (o) W(s); }
X void w_destroy(void* o) { ((W*)o)->~W(); }
X int  a_eq(void* o, const char* s) { return ((A*)o)->compare(s) == 0; }
X void a_assign(void* o, const char* s) { ((A*)o)->assign(s); }
X void a_construct(void* o, const char* s) { new (o) A(s); }
X void a_destroy(void* o) { ((A*)o)->~A(); }
X int  vi_size(void* o) { return (int)((VI*)o)->size(); }
X int  vi_at(void* o, int i) { return (*(VI*)o)[i]; }
X void vi_push(void* o, int v) { ((VI*)o)->push_back(v); }
X void vi_destroy(void* o) { ((VI*)o)->~VI(); }
X void vw_construct(void* o) { new (o) VW; }
X void vw_push(void* o, const wchar* s) { ((VW*)o)->push_back(s); }
X int  vw_eq(void* o, int i, const wchar* s) { return (*(VW*)o)[i].compare(s) == 0; }
X int  vw_size(void* o) { return (int)((VW*)o)->size(); }
X void vw_destroy(void* o) { ((VW*)o)->~VW(); }
X int  sizes(int k) { return k == 0 ? sizeof(W) : k == 1 ? sizeof(A) : k == 2 ? sizeof(VI) : sizeof(VW); }
