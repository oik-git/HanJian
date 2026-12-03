#ifdef HJ_PROFILE
#include "profile.h"
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

// Fixed stage names and clock values only. Defer I/O until the action finishes.
static struct {const char *stage; LARGE_INTEGER when;} marks[40];
static unsigned int count,run;
static BOOL active;
static LARGE_INTEGER freq;

void hj_profile_trace(const char *stage) {
    if (!active || count>=sizeof(marks)/sizeof(marks[0])) return;
    QueryPerformanceCounter(&marks[count].when);
    marks[count++].stage=stage;
}
void hj_profile_start(void) {
    ++run; count=0; active=TRUE;
    QueryPerformanceFrequency(&freq);
    hj_profile_trace("hotkey");
}
void hj_profile_finish(void) {
    if (!active) return;
    hj_profile_trace("end");
    active=FALSE;
    wchar_t path[32768];
    DWORD n=GetModuleFileNameW(NULL,path,32768);
    if (!n || n>=32740) return;
    wchar_t *slash=wcsrchr(path,L'\\');
    if (!slash) return;
    wcscpy(slash+1,L"HJ_PROFILE.jsonl");
    FILE *file=_wfopen(path,L"ab");
    if (!file) return;
    for(unsigned int i=0;i<count;++i)
        fprintf(file,"{\"run\":%u,\"stage\":\"%s\",\"qpc\":%lld,\"freq\":%lld}\n",
                run,marks[i].stage,(long long)marks[i].when.QuadPart,(long long)freq.QuadPart);
    fclose(file);
}
#endif
