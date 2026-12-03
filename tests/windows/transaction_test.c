// All clipboard, window, timer, key and clock operations are test doubles.
// GlobalAlloc and OleDuplicateData use ordinary private test-process allocations.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>
#include <string.h>
#include "transaction.h"

enum { DATAOBJECT=0xc001, OLEPRIVATE, HTML, PNG, VIRTUAL, RTFTYPE, PIXPIN, ICONMIME, TIFFMIME, INVALID_MIME };
static const wchar_t *const names[]={L"DataObject",L"Ole Private Data",L"HTML Format",L"PNG",L"FileContents",L"Rich Text Format",L"PixPinData",L"image/vnd.microsoft.icon",L"image/tiff",L"image/"};
static HWND host=(HWND)1, target=(HWND)2, other=(HWND)3, owner, opener, current, desired;
static DWORD seq;
static ULONGLONG now;
static unsigned copies,pastes,clears,pixel_reads;
static unsigned block_after_read,blocked_attempts,remaining_blocks;
static BOOL held,deny_open,fail_set,alerted,defer_paste,use_edit,paste_timeout,manager_reads;
static unsigned int data_reads;
static ULONGLONG memory_available=UINT64_MAX;
static const wchar_t *last_report;
static const wchar_t *expected_paste=L"繁体";
static struct { UINT f; HANDLE h; } contents[32];
static size_t count;

static BOOL open_mock(HWND h) {
    if (opener) return FALSE;
    if (h==host && remaining_blocks) { --remaining_blocks; ++blocked_attempts; return FALSE; }
    if (deny_open) return FALSE;
    opener=h;
    return TRUE;
}
static BOOL close_mock(void) { assert(opener); opener=NULL; return TRUE; }
static BOOL empty_mock(void) {
    assert(opener);
    if (owner==host) tx_clipboard_lost();
    for (size_t i=0;i<count;i++) if(contents[i].h) {
        if (contents[i].f==CF_BITMAP) DeleteObject(contents[i].h);
        else GlobalFree(contents[i].h);
    }
    count=0; owner=opener; ++seq; ++clears; return TRUE;
}
static HANDLE put_mock(UINT f,HANDLE h) {
    assert(opener && count<32);
    for(size_t i=0;i<count;i++) if(contents[i].f==f && !contents[i].h && h) {
        contents[i].h=h; ++seq; return h;
    }
    assert(opener==owner);
    if (fail_set && f==HTML) { fail_set=FALSE; return NULL; }
    contents[count].f=f; contents[count].h=h; ++count; ++seq; return h;
}
static HANDLE get_mock(UINT f) {
    assert(opener);
    ++data_reads;
    if (block_after_read && opener==host && owner==target && f==CF_UNICODETEXT) {
        remaining_blocks=block_after_read;
        block_after_read=0;
    }
    if (f==CF_BITMAP || f==CF_DIB || f==CF_DIBV5 || f==PNG) pixel_reads++;
    for (size_t i=0;i<count;i++) if (contents[i].f==f) {
        if (!contents[i].h && owner==host && f==CF_UNICODETEXT) tx_render_format(f);
        return contents[i].h;
    }
    return NULL;
}
static UINT enum_mock(UINT f) {
    SetLastError(0);
    for(size_t i=0;i<count;i++) if (!f || (i && contents[i-1].f==f)) return contents[i].f;
    return 0;
}
static int name_mock(UINT f,wchar_t *dest,int size) {
    if (f<DATAOBJECT || f>INVALID_MIME) return 0;
    wcsncpy(dest,names[f-DATAOBJECT],size-1); return (int)wcslen(dest);
}
static BOOL focus_mock(DWORD thread,GUITHREADINFO *info) { (void)thread; info->hwndFocus=current; return TRUE; }
static DWORD pid_mock(HWND w,DWORD *p) { *p=(w==target)?11:22; return *p; }
static UINT send_mock(UINT n,LPINPUT in,int sz);
static LRESULT paste_message(HWND h,UINT msg,WPARAM w,LPARAM l,UINT f,UINT timeout,PDWORD_PTR result);
static BOOL available_mock(UINT f) {
    for(size_t i=0;i<count;i++) if(contents[i].f==f) return TRUE;
    return FALSE;
}
static int class_mock(HWND h,wchar_t *name,int cap) {
    (void)h; (void)cap; wcscpy(name,use_edit ? L"Edit" : L"WebHost"); return (int)wcslen(name);
}
#define GetOpenClipboardWindow() opener
static BOOL test_memory_status(MEMORYSTATUSEX *s) {
    s->ullAvailPhys=s->ullAvailPageFile=s->ullAvailVirtual=memory_available;
    return TRUE;
}
#define GlobalMemoryStatusEx test_memory_status
#define IsWindowVisible(h) ((h)==target || (h)==other)
#define GetAncestor(h,flag) ((void)(flag),(h))
#define GetClassNameW class_mock
#define SendMessageTimeoutW paste_message
#define IsClipboardFormatAvailable available_mock
#define OpenClipboard open_mock
#define CloseClipboard close_mock
#define EmptyClipboard empty_mock
#define SetClipboardData put_mock
#define GetClipboardData get_mock
#define EnumClipboardFormats enum_mock
#define GetClipboardFormatNameW name_mock
#define GetClipboardSequenceNumber() seq
static HWND owner_mock(void) { return owner; }
static ULONGLONG time_mock(void) { return now; }
#define GetClipboardOwner() owner_mock()
#define GetForegroundWindow() current
#define GetGUIThreadInfo focus_mock
#define GetWindowThreadProcessId pid_mock
#define GetAsyncKeyState(key) ((void)(key),held ? 0x8000 : 0)
#define GetTickCount64() time_mock()
#define SetTimer(host,id,delay,proc) ((UINT_PTR)1)
#define KillTimer(host,id) ((void)0)
#define SendInput send_mock
#include "transaction.c"

void tx_report(const wchar_t *s,BOOL alert) { last_report=s; alerted=alert; }
#ifndef BENCH_ENGINE
wchar_t *convert_text(const wchar_t *s,BOOL phrases) {
    (void)phrases;
    return _wcsdup(!wcscmp(s,L"繁體") ? L"繁体" : s);
}
#endif
static UINT send_mock(UINT n,LPINPUT in,int sz) {
    assert(sz==sizeof(INPUT) && n==4);
    if (in[1].ki.wVk=='C') { ++copies; return 4; }
    assert(in[1].ki.wVk=='V' && owner==host);
    if (defer_paste) return 4;
    if (manager_reads) {
        assert(open_mock(other)); assert(get_mock(CF_UNICODETEXT)); close_mock();
    }
    assert(open_mock(current)); wchar_t *s=read_text(); assert(s && !wcscmp(s,expected_paste));
    free(s); close_mock(); ++pastes; return 4;
}
static LRESULT paste_message(HWND h,UINT msg,WPARAM w,LPARAM l,UINT f,UINT timeout,PDWORD_PTR result) {
    (void)w;(void)l;(void)result;
    assert(h==target && msg==WM_PASTE && (f&SMTO_BLOCK) && timeout);
    if (paste_timeout) { SetLastError(ERROR_TIMEOUT); return 0; }
    assert(open_mock(target)); wchar_t *s=read_text(); assert(s && !wcscmp(s,expected_paste));
    free(s); close_mock(); ++pastes; return 1;
}
static void set_external(HWND w,const wchar_t *s) {
    assert(open_mock(w)); empty_mock(); assert(put_mock(CF_UNICODETEXT,text_block(s))); close_mock();
}
static void seed(void) {
    assert(!tx_busy()); now=1; held=FALSE; current=target; alerted=FALSE; desired=target;
    defer_paste=use_edit=paste_timeout=manager_reads=FALSE;
    set_external(other,L"original"); copies=pastes=clears=0;
}
static void expect_text(const wchar_t *s) {
    assert(open_mock(other)); wchar_t *got=read_text(); assert(got && !wcscmp(got,s)); free(got); close_mock();
}
static void seed_screenshot(UINT mixed) {
    seed();
    assert(open_mock(other)); empty_mock();
    assert(put_mock(CF_BITMAP,CreateBitmap(2,2,1,32,NULL)));
    assert(put_mock(PIXPIN,text_block(L"screen capture")));
    assert(put_mock(DATAOBJECT,text_block(L"COM marker")));
    assert(put_mock(ICONMIME,text_block(L"icon pixels")));
    assert(put_mock(TIFFMIME,text_block(L"tiff pixels")));
    contents[count++].f=CF_DIBV5; contents[count-1].h=NULL;
    if (mixed) assert(put_mock(mixed,text_block(L"preserve mixed contents")));
    close_mock(); pixel_reads=0; clears=0;
}
static void copy_result(const wchar_t *s) { set_external(desired,s); tx_tick(host); }
static void finish(void) { now+=1001; tx_tick(host); }
#ifdef BENCH_ENGINE
static int compare_double(const void *a,const void *b) {
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}
static void timings(double simulated_reply_ms) {
    LARGE_INTEGER hz,start,cur,finish_time;
    assert(QueryPerformanceFrequency(&hz));
    double samples[41];
    for (int i=0;i<41;i++) {
        seed(); assert(QueryPerformanceCounter(&start));
        tx_start(host,'Q',FALSE,FALSE);
        do { QueryPerformanceCounter(&cur); } while ((cur.QuadPart-start.QuadPart)*1000.0/hz.QuadPart<simulated_reply_ms);
        copy_result(L"這是一段繁體中文。");
        assert(QueryPerformanceCounter(&finish_time));
        assert(pastes==1);
        samples[i]=(finish_time.QuadPart-start.QuadPart)*1000.0/hz.QuadPart;
        finish(); expect_text(L"original");
    }
    double first=samples[0];
    qsort(samples+1,40,sizeof(double),compare_double);
    printf("mock clipboard/keys, real dictionary; target=%.1f ms, first=%.3f ms, median=%.3f ms, p90=%.3f ms\n",
        simulated_reply_ms,first,(samples[20]+samples[21])/2,samples[36]);
}
#endif
int main(void) {
    seed();
    assert(open_mock(other));
    assert(put_mock(DATAOBJECT,text_block(L"unsafe token")));
    assert(put_mock(OLEPRIVATE,text_block(L"unsafe token")));
    assert(put_mock(HTML,text_block(L"markup")));
    assert(put_mock(RTFTYPE,text_block(L"rtf markup")));
    size_t length=40u*1024u*1024u;
    HGLOBAL blob=GlobalAlloc(GMEM_MOVEABLE,length); assert(blob);
    unsigned char *a=GlobalLock(blob); memset(a,0x69,length); GlobalUnlock(blob);
    assert(put_mock(PNG,blob)); close_mock();
    tx_start(host,'Q',FALSE,FALSE); assert(copies==1 && clears==0);
    tx_start(host,'Q',FALSE,FALSE); assert(copies==1 && !alerted);
    copy_result(L"繁體"); assert(pastes==1 && tx_busy()); fail_set=TRUE;
    finish(); assert(tx_busy()); tx_tick(host); assert(!tx_busy());
    expect_text(L"original");
    assert(open_mock(other));
    assert(!get_mock(DATAOBJECT) && !get_mock(OLEPRIVATE) && get_mock(HTML) && get_mock(RTFTYPE));
    blob=get_mock(PNG); assert(blob && GlobalSize(blob)>=length);
    a=GlobalLock(blob); for(size_t i=0;i<length;++i) assert(a[i]==0x69); GlobalUnlock(blob);
    close_mock();

    seed(); tx_start(host,'Q',FALSE,TRUE); copy_result(L"繁體");
    assert(!tx_busy() && !pastes); expect_text(L"繁体");
    seed(); tx_start(host,'Q',FALSE,FALSE); copy_result(L"中文");
    assert(!tx_busy() && !pastes); expect_text(L"original");
    seed(); tx_start(host,'Q',FALSE,FALSE); now+=1601; tx_tick(host);
    assert(!tx_busy() && !pastes && !clears); expect_text(L"original");
    seed(); held=TRUE; tx_start(host,'Q',FALSE,FALSE); assert(!copies);
    current=other; held=FALSE; tx_tick(host); assert(!tx_busy() && !copies);
    seed(); tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    set_external(other,L"new"); finish(); expect_text(L"new");
    seed(); tx_start(host,'Q',FALSE,FALSE); desired=other; copy_result(L"外部");
    assert(!tx_busy() && !pastes); expect_text(L"外部");
    seed(); tx_start(host,'Q',FALSE,FALSE); current=other; copy_result(L"繁體");
    assert(!tx_busy() && !pastes); expect_text(L"original");
    seed(); assert(open_mock(other)); assert(put_mock(VIRTUAL,text_block(L"promised object"))); close_mock();
    data_reads=0;
    tx_start(host,'Q',FALSE,FALSE);
    assert(!tx_busy() && !copies && !clears && !data_reads); expect_text(L"original");
    seed(); memory_available=8; tx_start(host,'Q',FALSE,FALSE);
    assert(!tx_busy() && !copies && !clears); expect_text(L"original"); memory_available=UINT64_MAX;
    seed(); tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體"); deny_open=TRUE;
    finish(); assert(tx_busy()); deny_open=FALSE; tx_tick(host); expect_text(L"original");
    seed(); tx_start(host,'Q',FALSE,FALSE); set_external(target,L"繁體");
    deny_open=TRUE; now+=1650; tx_tick(host); assert(tx_busy() && !pastes);
    deny_open=FALSE; tx_tick(host); assert(!tx_busy()); expect_text(L"original");
    seed(); tx_start(host,'Q',FALSE,FALSE); block_after_read=4; blocked_attempts=0;
    copy_result(L"繁體"); assert(job.phase==PREPARED && job.prepared && !pastes);
    for(int retry=0;retry<3;retry++) { now+=10; tx_tick(host); assert(job.phase==PREPARED && !pastes); }
    now+=10; tx_tick(host); assert(blocked_attempts==4 && copies==1 && pastes==1);
    finish(); expect_text(L"original");
    seed(); tx_start(host,'Q',FALSE,FALSE); block_after_read=1;
    copy_result(L"繁體"); assert(job.phase==PREPARED && !pastes);
    set_external(other,L"newer"); tx_tick(host); assert(!tx_busy() && !pastes); expect_text(L"newer");
    seed(); tx_start(host,'Q',FALSE,FALSE); block_after_read=1;
    copy_result(L"繁體"); assert(job.phase==PREPARED); current=other; tx_tick(host);
    assert(!tx_busy() && !pastes); expect_text(L"original");
    seed(); tx_start(host,'Q',FALSE,FALSE); block_after_read=30;
    copy_result(L"繁體"); now+=1700; tx_tick(host); assert(job.phase==RESTORE && !pastes);
    remaining_blocks=0; tx_tick(host); assert(!tx_busy()); expect_text(L"original");
    seed(); assert(open_mock(other));
    assert(put_mock(CF_BITMAP,CreateBitmap(2,2,1,32,NULL)));
    contents[count++].f=CF_DIBV5; contents[count-1].h=NULL;
    assert(put_mock(CF_DIB,text_block(L"dib data"))); close_mock();
    tx_start(host,'Q',FALSE,FALSE); assert(copies==1);
    copy_result(L"繁體"); finish();
    assert(open_mock(other)); assert(get_mock(CF_BITMAP) && get_mock(CF_DIB)); close_mock();
    seed(); assert(open_mock(other)); assert(put_mock(CF_BITMAP,CreateBitmap(2,2,1,32,NULL)));
    assert(put_mock(CF_DIBV5,text_block(L"source pixel/profile bytes"))); close_mock();
    tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體"); finish();
    assert(open_mock(other)); HGLOBAL v5=get_mock(CF_DIBV5); assert(v5);
    assert(!wcscmp((const wchar_t *)GlobalLock(v5),L"source pixel/profile bytes"));
    GlobalUnlock(v5); close_mock();
    seed(); assert(open_mock(other)); contents[count++].f=CF_DIBV5; contents[count-1].h=NULL;
    close_mock(); tx_start(host,'Q',FALSE,FALSE); assert(!tx_busy() && !copies && !clears);
    seed_screenshot(0); tx_start(host,'Q',FALSE,FALSE); assert(!pixel_reads && !clears);
    copy_result(L"繁體"); finish(); assert(!tx_busy() && pastes==1); expect_text(L"繁体");
    seed_screenshot(0); tx_start(host,'Q',FALSE,TRUE); assert(!pixel_reads);
    copy_result(L"繁體"); assert(!tx_busy() && !pastes); expect_text(L"繁体");
    seed_screenshot(0); tx_start(host,'Q',FALSE,FALSE); copy_result(L"已是简体");
    assert(!tx_busy() && !pastes && !pixel_reads); expect_text(L"已是简体");
    seed_screenshot(0); tx_start(host,'Q',FALSE,FALSE); now+=1650; tx_tick(host);
    assert(!tx_busy() && !clears && !pixel_reads && owner==other && !pastes);
    seed_screenshot(0); tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    set_external(other,L"newer"); finish(); expect_text(L"newer");
    seed_screenshot(0); tx_start(host,'Q',FALSE,FALSE); current=other;
    copy_result(L"繁體"); assert(!pastes && !tx_busy()); expect_text(L"繁體");
    const UINT mixed[]={CF_UNICODETEXT,HTML,CF_HDROP,RTFTYPE,INVALID_MIME};
    for (size_t i=0;i<sizeof(mixed)/sizeof(*mixed);++i) {
        seed_screenshot(mixed[i]); tx_start(host,'Q',FALSE,FALSE); assert(pixel_reads);
        copy_result(L"繁體"); finish();
        assert(open_mock(other)); assert(get_mock(CF_BITMAP) && get_mock(mixed[i]) && get_mock(PIXPIN)); close_mock();
    }
    // The target queues Ctrl+V and first asks for CF_UNICODETEXT 2s later.
    seed(); defer_paste=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    now+=2100; tx_tick(host); assert(tx_waiting_for_paste() && !job.target_read);
    assert(open_mock(target)); wchar_t *late=read_text(); assert(late && !wcscmp(late,L"繁体")); free(late);
    assert(job.target_read);
    now+=120; tx_tick(host); assert(tx_busy()); // target still holds clipboard open
    close_mock(); tx_tick(host); assert(!tx_busy()); expect_text(L"original");
    // Another app renders the delayed format before the target. Its request
    // must not acknowledge the target's paste; the user's confirmation can.
    seed(); manager_reads=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    assert(pastes==1 && !job.target_read); now+=6500; tx_tick(host);
    assert(tx_can_abandon() && tx_waiting_for_paste() && job.warned);
    expect_text(L"繁体"); tx_continue(); assert(!tx_busy()); expect_text(L"original");
    // The manager consumed the first delayed notification. A genuine second
    // shortcut inherits the original text AND its formatting, with no tray use.
    seed(); assert(open_mock(other)); assert(put_mock(HTML,text_block(L"original HTML"))); close_mock();
    manager_reads=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    now+=40; tx_start(host,'Q',FALSE,FALSE); assert(copies==1 && pastes==1 && !alerted);
    now+=5500; tx_tick(host); assert(!alerted);
    manager_reads=FALSE; tx_start(host,'Q',FALSE,FALSE);
    assert(copies==2 && pastes==1); expect_text(L"繁体");
    copy_result(L"繁體"); assert(pastes==2 && job.target_read); finish(); expect_text(L"original");
    assert(!tx_busy() && open_mock(other)); assert(get_mock(HTML)); close_mock();
    // Repeated independent selections can keep the same original backup alive.
    seed(); manager_reads=TRUE;
    for (int paragraph=0;paragraph<4;++paragraph) {
        now+=350; manager_reads=paragraph<3;
        tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
        assert(pastes==(unsigned)paragraph+1 && job.target_read==!manager_reads);
    }
    finish(); assert(!tx_busy()); expect_text(L"original");
    // A no-selection continuation leaves the previous result and backup usable.
    seed(); manager_reads=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    now+=300; tx_start(host,'Q',FALSE,FALSE); now+=1600; tx_tick(host);
    assert(copies==2 && pastes==1 && tx_waiting_for_paste()); expect_text(L"繁体");
    tx_continue(); assert(!tx_busy()); expect_text(L"original");
    // A genuine external copy starts a fresh transaction if it precedes the
    // next shortcut, and cancels an in-flight continuation if it comes later.
    seed(); manager_reads=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    set_external(other,L"new between"); manager_reads=FALSE;
    tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體"); finish(); expect_text(L"new between");
    seed(); manager_reads=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    now+=300; tx_start(host,'Q',FALSE,FALSE); set_external(other,L"new during"); tx_tick(host);
    assert(!tx_busy() && pastes==1); expect_text(L"new during");
    // Focus moves before the key is released. The second copy must never fire.
    seed(); manager_reads=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    now+=300; held=TRUE; tx_start(host,'Q',FALSE,FALSE); current=other; held=FALSE; tx_tick(host);
    assert(copies==1 && pastes==1 && tx_waiting_for_paste());
    tx_continue(); expect_text(L"original");
    // Old delayed data can still be rendered while a new selection is pending.
    seed(); defer_paste=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體"); now+=300;
    tx_start(host,'Q',FALSE,FALSE); assert(job.phase==COPYING && previous.phase==PASTED);
    assert(open_mock(target)); wchar_t *old=read_text(); assert(old && !wcscmp(old,L"繁体")); free(old); close_mock();
    tx_tick(host); assert(job.phase==COPYING && previous.target_read);
    now+=1600; tx_tick(host); tx_tick(host); assert(job.phase==IDLE); expect_text(L"original");
    // A proven paste can recover a temporarily locked clipboard and replay
    // one fresh key. Moving focus or explicitly cancelling discards that key.
    for (int change=0;change<5;++change) {
        seed(); tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體"); now+=300;
        deny_open=TRUE; tx_start(host,'Q',FALSE,FALSE); tx_start(host,'Q',FALSE,FALSE);
        assert(job.phase==RESTORE && copies==1 && pending.host==host);
        if (change==1) current=other;
        if (change==2) tx_cancel_pending();
        if (change==3) now+=2100;
        deny_open=FALSE;
        if (change==4) set_external(other,L"new while locked");
        tx_tick(host);
        if (!change) { assert(copies==2); copy_result(L"繁體"); finish(); }
        else assert(copies==1);
        assert(!tx_busy()); expect_text(change==4 ? L"new while locked" : L"original");
    }
    // A different editor gets its own captured focus and the original backup.
    seed(); manager_reads=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    current=desired=other; manager_reads=FALSE; tx_start(host,'Q',FALSE,FALSE);
    assert(copies==2); copy_result(L"繁體"); assert(job.target_read && pastes==2);
    finish(); assert(!tx_busy()); expect_text(L"original");
    seed(); defer_paste=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    deny_open=TRUE; tx_abandon(); assert(!tx_busy() && delayed_text);
    assert(!tx_render_all(host)); deny_open=FALSE;
    assert(tx_render_all(host) && !delayed_text); expect_text(L"繁体");
    seed(); use_edit=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    assert(pastes==1 && !delayed_text); tx_tick(host); assert(!tx_busy()); expect_text(L"original");
    seed(); use_edit=TRUE; paste_timeout=TRUE; tx_start(host,'Q',FALSE,FALSE); copy_result(L"繁體");
    now+=5500; tx_tick(host); assert(!pastes && tx_waiting_for_paste()); expect_text(L"繁体");
    tx_continue(); assert(!tx_busy()); expect_text(L"original");
    puts("PASS: restore 40 MiB, HTML + RTF + OLE markers, partial retry, repeat, copy-only, unchanged, timeout, focus change, intervening copy, unsupported virtual format and lock contention.");
#ifdef BENCH_ENGINE
    expected_paste=L"这是一段繁体中文。";
    timings(0.0);
    timings(3.0);
#endif
    return 0;
}
