#define WIN32_LEAN_AND_MEAN
#include "transaction.h"
#include "profile.h"
#include <ole2.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

extern wchar_t *convert_text(const wchar_t *text, BOOL phrases);
extern void tx_report(const wchar_t *message, BOOL alert);

typedef struct { UINT format; HANDLE data; } SavedFormat;
enum Phase { IDLE, RELEASE, COPYING, PREPARED, PASTED, RESTORE };
typedef struct {
    enum Phase phase;
    HWND host, foreground, control, restore_owner;
    DWORD target_pid, control_pid, seq;
    UINT vk;
    BOOL phrases, copy_only, in_tick, restore_started, warned, replace_screenshot;
    BOOL target_read, paste_requested, budget_exceeded;
    ULONGLONG deadline, paste_time;
    SavedFormat *saved;
    HGLOBAL prepared;
    size_t count;
    const wchar_t *result;
    BOOL error;
} Transaction;

static Transaction job, previous;
typedef struct {
    HWND host, foreground, control;
    UINT vk;
    BOOL phrases, copy_only;
    DWORD seq;
    ULONGLONG expires;
} Request;
static Request pending;

// WM_RENDERFORMAT can occur after the user chose to keep the result and the
// transaction was discarded. This block belongs to the clipboard publication.
static HGLOBAL delayed_text;
static HWND delayed_owner;

static UINT storage_type(UINT format) {
    if (format == CF_DSPBITMAP) return CF_BITMAP;
    if (format == CF_DSPMETAFILEPICT) return CF_METAFILEPICT;
    if (format == CF_DSPENHMETAFILE) return CF_ENHMETAFILE;
    return format;
}

static void free_format(SavedFormat entry) {
    if (!entry.data) return;
    switch (storage_type(entry.format)) {
    case CF_BITMAP: case CF_PALETTE: DeleteObject(entry.data); return;
    case CF_ENHMETAFILE: DeleteEnhMetaFile((HENHMETAFILE)entry.data); return;
    case CF_METAFILEPICT: {
        METAFILEPICT *p=GlobalLock(entry.data);
        if (p) { DeleteMetaFile(p->hMF); GlobalUnlock(entry.data); }
        break;
    }
    }
    GlobalFree(entry.data);
}

static BOOL supported_format(UINT format) {
    if (format==CF_OWNERDISPLAY || (format>=CF_PRIVATEFIRST && format<=CF_GDIOBJLAST)) return FALSE;
    if (format>=0xc000) {
        wchar_t name[260];
        if (!GetClipboardFormatNameW(format,name,260)) return FALSE;
        if (!wcscmp(name,L"FileContents") || !wcscmp(name,L"ObjectLink") ||
            !wcscmp(name,L"OwnerLink") || !wcscmp(name,L"Link Source") ||
            !wcscmp(name,L"Embedded Object") || !wcscmp(name,L"Embed Source") ||
            !wcscmp(name,L"Link Source Descriptor")) return FALSE;
    }
    return TRUE;
}

static HANDLE duplicate(UINT format, HANDLE data) {
    if (!data) return NULL;
    UINT type=storage_type(format);
    if (type==CF_ENHMETAFILE) return CopyEnhMetaFileW((HENHMETAFILE)data,NULL);
    if (type==CF_BITMAP || type==CF_PALETTE || type==CF_METAFILEPICT)
        return OleDuplicateData(data,(CLIPFORMAT)type,GMEM_MOVEABLE);
    SIZE_T size=GlobalSize(data);
    if (!size) return NULL;
    const void *source=GlobalLock(data);
    if (!source) return NULL;
    HGLOBAL copy=GlobalAlloc(GMEM_MOVEABLE,size);
    void *dest=copy ? GlobalLock(copy) : NULL;
    if (dest) { memcpy(dest,source,size); GlobalUnlock(copy); }
    GlobalUnlock(data);
    if (!dest && copy) { GlobalFree(copy); copy=NULL; }
    return copy;
}

// PixPin identifies its own screenshot. Inspect only format names so a large
// bitmap does not get rendered merely to decide whether it may be replaced.
static BOOL pixpin_image_only(void) {
    BOOL pixpin=FALSE, image=FALSE;
    UINT fmt=0;
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        fmt=EnumClipboardFormats(fmt);
        if (!fmt) return GetLastError()==ERROR_SUCCESS && pixpin && image;
        if (fmt==CF_BITMAP || fmt==CF_DIB || fmt==CF_DIBV5) { image=TRUE; continue; }
        if (fmt==CF_PALETTE) continue;
        wchar_t name[260];
        if (fmt<0xc000 || !GetClipboardFormatNameW(fmt,name,260)) return FALSE;
        if (!wcscmp(name,L"PixPinData")) { pixpin=TRUE; continue; }
        if (!wcscmp(name,L"DataObject") || !wcscmp(name,L"Ole Private Data")) continue;
        BOOL mime_image=!_wcsnicmp(name,L"image/",6) && name[6];
        for (const wchar_t *p=name+(mime_image ? 6 : 0);mime_image && *p;++p) {
            wchar_t c=*p;
            if (!((c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z') ||
                  (c>=L'0' && c<=L'9') || c==L'-' || c==L'+' || c==L'.' || c==L'_'))
                mime_image=FALSE;
        }
        if (mime_image || !_wcsicmp(name,L"PNG") || !_wcsicmp(name,L"JFIF")) {
            image=TRUE; continue;
        }
        return FALSE;
    }
}

// Caller holds the clipboard lock for the entire enumeration.
static BOOL snapshot(void) {
    UINT fmt=0;
    size_t capacity=0;
    BOOL ole_marker=FALSE;
    BOOL have_image=FALSE;
    MEMORYSTATUSEX memory={0};
    memory.dwLength=sizeof(memory);
    ULONGLONG remaining=UINT64_MAX;
    if (GlobalMemoryStatusEx(&memory)) {
        remaining=memory.ullAvailPhys;
        if (remaining>memory.ullAvailPageFile) remaining=memory.ullAvailPageFile;
        if (remaining>memory.ullAvailVirtual) remaining=memory.ullAvailVirtual;
        remaining/=2;
    }
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        fmt=EnumClipboardFormats(fmt);
        if (!fmt) { if (GetLastError()!=ERROR_SUCCESS) return FALSE; break; }
        if (!supported_format(fmt)) return FALSE;
    }
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        fmt=EnumClipboardFormats(fmt);
        if (!fmt) return GetLastError()==ERROR_SUCCESS && (!ole_marker || job.count!=0);
        if (fmt>=0xc000) {
            wchar_t name[260];
            if (!GetClipboardFormatNameW(fmt,name,260)) return FALSE;
            // OLE publishes these transports alongside the actual text, HTML,
            // images, etc. Never re-publish a stale marshalled COM interface.
            if (!wcscmp(name,L"DataObject") || !wcscmp(name,L"Ole Private Data")) {
                ole_marker=TRUE;
                continue;
            }
        }
        HANDLE source=GetClipboardData(fmt);
        // Windows enumerates synthesizable image variants after their source.
        // Keep every materialized version, especially DIBV5 profiles/alpha.
        // Some screenshot tools advertise a synthesized DIB that renders NULL.
        if (!source && have_image && (fmt==CF_DIB || fmt==CF_DIBV5)) continue;
        ULONGLONG bytes=0;
        UINT kind=storage_type(fmt);
        if (source && kind==CF_BITMAP) {
            BITMAP bitmap={0};
            if (GetObjectW(source,sizeof(bitmap),&bitmap)==sizeof(bitmap))
                bytes=(ULONGLONG)bitmap.bmWidthBytes*(ULONGLONG)llabs((long long)bitmap.bmHeight)*bitmap.bmPlanes;
        } else if (source && kind!=CF_PALETTE && kind!=CF_ENHMETAFILE && kind!=CF_METAFILEPICT) {
            bytes=GlobalSize(source);
        }
        if (bytes>remaining) { job.budget_exceeded=TRUE; return FALSE; }
        remaining-=bytes;
        if (job.count==capacity) {
            capacity=capacity ? capacity*2 : 8;
            SavedFormat *p=realloc(job.saved,capacity*sizeof(*p));
            if (!p) return FALSE;
            job.saved=p;
        }
        HANDLE copy=duplicate(fmt,source);
        if (!copy) return FALSE;
        job.saved[job.count++]=(SavedFormat){fmt,copy};
        if (fmt==CF_BITMAP || fmt==CF_DIB || fmt==CF_DIBV5) have_image=TRUE;
    }
}

static BOOL location(HWND *foreground,HWND *control) {
    GUITHREADINFO info={0};
    info.cbSize=sizeof(info);
    *foreground=GetForegroundWindow();
    if (!*foreground || !GetGUIThreadInfo(0,&info) || *foreground!=GetForegroundWindow())
        return FALSE;
    *control=info.hwndFocus;
    return TRUE;
}

static BOOL same_location(void) {
    HWND top,control;
    return location(&top,&control) && top==job.foreground && control==job.control;
}

static BOOL released(void) {
    int keys[]={VK_CONTROL,VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN,(int)job.vk};
    for (size_t i=0;i<sizeof(keys)/sizeof(*keys);++i)
        if (GetAsyncKeyState(keys[i]) & 0x8000) return FALSE;
    return TRUE;
}

static BOOL send_chord(WORD key) {
    INPUT inputs[4]={0};
    for (int i=0;i<4;++i) {
        inputs[i].type=INPUT_KEYBOARD;
        inputs[i].ki.wVk=(i==0 || i==3) ? VK_CONTROL : key;
        inputs[i].ki.dwFlags=i>=2 ? KEYEVENTF_KEYUP : 0;
    }
    UINT sent=SendInput(4,inputs,sizeof(INPUT));
    if (sent>0 && sent<4) {
        if (sent==1 || sent==3) SendInput(1,inputs+3,sizeof(INPUT));
        if (sent==2) SendInput(2,inputs+2,sizeof(INPUT));
    }
    return sent==4;
}

static void discard(Transaction *t) {
    for (size_t i=0;i<t->count;++i) free_format(t->saved[i]);
    if (t->prepared) GlobalFree(t->prepared);
    free(t->saved);
    memset(t,0,sizeof(*t));
}

static void done(const wchar_t *message,BOOL alert) {
    KillTimer(job.host,HANJIAN_TX_TIMER);
    discard(&job);
    if (previous.phase==PASTED && GetClipboardOwner()==previous.host) {
        // No new selection was copied. The earlier paste and its original
        // backup are still valid, including a still-delayed clipboard block.
        job=previous;
        memset(&previous,0,sizeof(previous));
        job.seq=GetClipboardSequenceNumber();
        if (!job.warned || job.target_read) SetTimer(job.host,HANJIAN_TX_TIMER,100,NULL);
    } else discard(&previous);
    tx_report(message,alert);
}

// Only a verified copy by the new target consumes the previous publication.
static void adopt_backup(void) {
    if (previous.phase!=PASTED) return;
    job.saved=previous.saved;
    job.count=previous.count;
    job.replace_screenshot=previous.replace_screenshot;
    memset(&previous,0,sizeof(previous));
}

static void restore(const wchar_t *message,BOOL alert) {
    // Ctrl+C already published the selection, or we published its conversion.
    // Keep that clipboard item; an intervening copy also stays untouched.
    if (job.replace_screenshot) { done(message,alert); return; }
    job.phase=RESTORE;
    job.result=message;
    job.error=alert;
    job.warned=FALSE;
    job.deadline=GetTickCount64()+4000;
    SetTimer(job.host,HANJIAN_TX_TIMER,25,NULL);
}

// An embedded/renderer process may perform copy for a top-level browser.
// Compare both the exact executable and the parent/child relationship, only
// on the slow path when neither window belongs to the clipboard owner PID.
static BOOL related_process(DWORD owner,DWORD target) {
    if (!owner || !target) return FALSE;
    HANDLE list=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if (list==INVALID_HANDLE_VALUE) return FALSE;
    PROCESSENTRY32W entry={0}; entry.dwSize=sizeof(entry);
    BOOL related=FALSE;
    if (Process32FirstW(list,&entry)) do {
        if ((entry.th32ProcessID==owner && entry.th32ParentProcessID==target) ||
            (entry.th32ProcessID==target && entry.th32ParentProcessID==owner)) {
            related=TRUE;
            break;
        }
    } while (Process32NextW(list,&entry));
    CloseHandle(list);
    if (!related) return FALSE;
    HANDLE a=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,owner);
    HANDLE b=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,target);
    wchar_t one[1024],two[1024];
    DWORD n=1024,m=1024;
    BOOL same=a && b && QueryFullProcessImageNameW(a,0,one,&n) &&
              QueryFullProcessImageNameW(b,0,two,&m) && !_wcsicmp(one,two);
    if (a) CloseHandle(a);
    if (b) CloseHandle(b);
    return same;
}

static BOOL copy_from_target(void) {
    HWND owner=GetClipboardOwner();
    DWORD pid=0;
    if (owner) GetWindowThreadProcessId(owner,&pid);
    return pid && (pid==job.target_pid || pid==job.control_pid ||
                   related_process(pid,job.target_pid));
}

static BOOL native_edit(void) {
    wchar_t name[128];
    if (!job.control || !GetClassNameW(job.control,name,128)) return FALSE;
    return !_wcsicmp(name,L"Edit") || !_wcsicmp(name,L"RichEdit") ||
           !_wcsicmp(name,L"RichEdit20A") || !_wcsicmp(name,L"RichEdit20W") ||
           !_wcsicmp(name,L"RichEdit50W");
}

void tx_clipboard_lost(void) {
    if (delayed_text) GlobalFree(delayed_text);
    delayed_text=NULL;
    delayed_owner=NULL;
}

static BOOL materialize(void) {
    if (!delayed_text) return TRUE;
    if (!SetClipboardData(CF_UNICODETEXT,delayed_text)) return FALSE;
    HJ_TRACE("format_rendered");
    delayed_text=NULL;
    delayed_owner=NULL;
    return TRUE;
}

void tx_render_format(UINT format) {
    if (format!=CF_UNICODETEXT || !delayed_text || GetClipboardOwner()!=delayed_owner) return;
    HWND reader=GetOpenClipboardWindow();
    DWORD pid=0;
    if (reader) GetWindowThreadProcessId(reader,&pid);
    Transaction *paste=previous.phase==PASTED ? &previous : &job;
    HWND top,control;
    BOOL from_target=paste->phase==PASTED && paste->paste_requested && pid &&
        location(&top,&control) && top==paste->foreground && control==paste->control &&
        (pid==paste->target_pid || pid==paste->control_pid || related_process(pid,paste->target_pid));
    if (from_target && IsWindowVisible(reader)) {
        // Don't acknowledge a different visible document window in the same
        // process. Hidden OLE clipboard transfer windows can serve the target.
        HWND root=GetAncestor(reader,GA_ROOT);
        from_target=root==paste->foreground || reader==paste->control;
    }
    // In WM_RENDERFORMAT the requester already holds the clipboard lock.
    if (materialize() && from_target) {
        HJ_TRACE("target_read");
        paste->target_read=TRUE;
        paste->deadline=GetTickCount64()+100;
        if (paste==&job) SetTimer(job.host,HANJIAN_TX_TIMER,100,NULL);
    }
}

BOOL tx_render_all(HWND host) {
    if (!delayed_text) return TRUE;
    if (GetClipboardOwner()!=delayed_owner) { tx_clipboard_lost(); return TRUE; }
    if (!OpenClipboard(host)) return FALSE;
    BOOL ok=TRUE;
    if (GetClipboardOwner()!=delayed_owner) tx_clipboard_lost();
    else ok=materialize();
    CloseClipboard();
    return ok;
}

// Make an independent, NUL-terminated UTF-16 copy before closing the clipboard.
static wchar_t *read_text(void) {
    HANDLE h=GetClipboardData(CF_UNICODETEXT);
    if (!h) return NULL;
    size_t limit=GlobalSize(h)/sizeof(wchar_t);
    const wchar_t *src=GlobalLock(h);
    if (!src) return NULL;
    size_t n=0;
    while (n<limit && src[n]) ++n;
    wchar_t *s=NULL;
    if (n && n<limit) {
        s=malloc((n+1)*sizeof(*s));
        if (s) memcpy(s,src,(n+1)*sizeof(*s));
    }
    GlobalUnlock(h);
    return s;
}

static HGLOBAL text_block(const wchar_t *s) {
    size_t size=(wcslen(s)+1)*sizeof(*s);
    HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,size);
    if (!h) return NULL;
    void *p=GlobalLock(h);
    if (!p) { GlobalFree(h); return NULL; }
    memcpy(p,s,size); GlobalUnlock(h); return h;
}

static void begin_copy(void) {
    if (!same_location()) { done(L"输入位置已改变，已取消。",TRUE); return; }
    if (previous.phase==PASTED) {
        if (GetClipboardOwner()!=job.host) { done(L"已保留新复制的内容。",FALSE); return; }
        job.seq=GetClipboardSequenceNumber();
    }
    if (GetClipboardSequenceNumber()!=job.seq) { done(L"剪贴板已更新，已取消。",TRUE); return; }
    if (!released() || !OpenClipboard(job.host)) {
        if (GetTickCount64()>=job.deadline) done(L"未能开始转换，请松开快捷键并重试。",TRUE);
        return;
    }
    BOOL unchanged=GetClipboardSequenceNumber()==job.seq;
    HJ_TRACE("snapshot_begin");
    BOOL inherit=previous.phase==PASTED;
    if (inherit && GetClipboardOwner()!=job.host) unchanged=FALSE;
    if (!inherit) job.replace_screenshot=unchanged && pixpin_image_only();
    BOOL ok=unchanged && (inherit || job.replace_screenshot || snapshot());
    HJ_TRACE("snapshot_end");
    // Rendering delayed formats while holding the lock can advance the sequence.
    job.seq=GetClipboardSequenceNumber();
    CloseClipboard();
    if (!ok) { done(job.budget_exceeded ? L"可用内存不足以备份剪贴板，可从托盘打开手动转换。"
                    : unchanged ? L"当前剪贴板格式无法完整备份，可从托盘打开手动转换。"
                              : L"剪贴板已更新，已取消。",TRUE); return; }
    if (!same_location() || GetClipboardSequenceNumber()!=job.seq) {
        done(L"输入位置或剪贴板已改变，已取消。",TRUE); return;
    }
    job.phase=COPYING;
    job.deadline=GetTickCount64()+1500;
    HJ_TRACE("copy_send");
    if (!send_chord('C')) done(L"目标窗口未接受复制快捷键。",TRUE);
}

static void check_copy(void) {
    if (previous.phase==PASTED && GetClipboardOwner()==job.host) job.seq=GetClipboardSequenceNumber();
    if (GetClipboardSequenceNumber()==job.seq) {
        if (!same_location()) done(L"输入位置已改变，已取消。",TRUE);
        else if (GetTickCount64()>=job.deadline) done(L"未取得选中文字，请先选中要转换的文字。",TRUE);
        return;
    }
    if (!OpenClipboard(job.host)) {
        if (GetTickCount64()>=job.deadline) {
            DWORD candidate=GetClipboardSequenceNumber();
            if (copy_from_target() && candidate==GetClipboardSequenceNumber()) {
                adopt_backup();
                job.restore_owner=GetClipboardOwner();
                job.seq=candidate;
                restore(L"剪贴板被占用，本次转换已取消。",TRUE);
            } else done(L"剪贴板已更新，已取消。",TRUE);
        }
        return;
    }
    if (!copy_from_target()) { CloseClipboard(); done(L"剪贴板已被其他程序更新，已取消。",TRUE); return; }
    adopt_backup();
    BOOL focused=same_location();
    job.restore_owner=GetClipboardOwner();
    wchar_t *src=focused ? read_text() : NULL;
    HJ_TRACE("source_read");
    job.seq=GetClipboardSequenceNumber();
    CloseClipboard();
    if (!focused || !src) {
        restore(focused ? L"没有取得选区中的文字。" : L"输入位置已改变，已取消。",TRUE);
        return;
    }
    wchar_t *out=convert_text(src,job.phrases);
    HJ_TRACE("converted");
    if (!out) { free(src); restore(L"转换失败，已取消。",TRUE); return; }
    BOOL same=!wcscmp(src,out);
    free(src);
    if (same && !job.copy_only) { free(out); restore(L"选区已经是简体。",FALSE); return; }
    job.prepared=text_block(out);
    free(out);
    if (!job.prepared) { restore(L"当前内存不足，已取消。",TRUE); return; }
    job.phase=PREPARED;
    job.deadline=GetTickCount64()+1500;
}

static void publish(void) {
    // Chromium and clipboard managers may briefly reopen the clipboard just
    // after selection data is read. Retain the result across message-loop ticks.
    if (GetClipboardSequenceNumber()!=job.seq) {
        done(L"剪贴板已被其他操作更新，已取消。",TRUE); return;
    }
    if (!same_location()) { restore(L"输入位置已改变，已取消。",TRUE); return; }
    if (!OpenClipboard(job.host)) {
        if (GetTickCount64()>=job.deadline) restore(L"剪贴板持续被占用，本次转换已取消。",TRUE);
        return;
    }
    if (GetClipboardSequenceNumber()!=job.seq || !copy_from_target()) {
        CloseClipboard(); done(L"剪贴板已被其他操作更新，已取消。",TRUE); return;
    }
    if (!same_location()) { CloseClipboard(); restore(L"输入位置已改变，已取消。",TRUE); return; }
    if (!EmptyClipboard()) {
        CloseClipboard();
        if (GetTickCount64()>=job.deadline) restore(L"无法写入剪贴板，本次转换已取消。",TRUE);
        return;
    }
    BOOL native=!job.copy_only && native_edit();
    job.restore_owner=job.host;
    BOOL delayed=!native && !job.copy_only && !job.replace_screenshot;
    BOOL published;
    if (delayed) {
        SetClipboardData(CF_UNICODETEXT,NULL);
        published=IsClipboardFormatAvailable(CF_UNICODETEXT);
        if (published) {
            delayed_owner=job.host;
            delayed_text=job.prepared;
            job.prepared=NULL;
        }
    } else {
        published=SetClipboardData(CF_UNICODETEXT,job.prepared)!=NULL;
        if (published) job.prepared=NULL;
    }
    CloseClipboard();
    job.seq=GetClipboardSequenceNumber();
    if (GetClipboardOwner()!=job.host) { done(L"剪贴板已更新，已取消。",TRUE); return; }
    if (!published) { restore(L"无法写入转换结果。",TRUE); return; }
    if (job.copy_only) { done(L"转换结果已复制。",FALSE); return; }
    if (!same_location()) { restore(L"目标位置已改变，已取消粘贴。",TRUE); return; }
    job.phase=PASTED;
    job.paste_requested=TRUE;
    job.paste_time=GetTickCount64();
    job.deadline=job.paste_time+4000;
    HJ_TRACE("paste_send");
    if (native) {
        // Publish eagerly for WM_PASTE so the target will never need to reenter
        // this blocked sender through WM_RENDERFORMAT.
        DWORD_PTR ignored=0;
        SetLastError(ERROR_SUCCESS);
        if (SendMessageTimeoutW(job.control,WM_PASTE,0,0,SMTO_BLOCK|SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,
                                300,&ignored)) {
            HJ_TRACE("target_read");
            job.target_read=TRUE;
            job.deadline=GetTickCount64();
            restore(L"目标编辑框已处理粘贴。",FALSE);
        } else if (GetLastError()==ERROR_ACCESS_DENIED) {
            restore(L"目标窗口不允许粘贴。",TRUE);
        }
        // A timed-out message might still be handled. Never send another paste.
    } else if (!send_chord('V')) {
        restore(L"未能发送粘贴。",TRUE);
    }
    if (job.replace_screenshot && job.phase==PASTED) job.deadline=GetTickCount64()+1000;
    if (job.phase==PASTED) SetTimer(job.host,HANJIAN_TX_TIMER,
        job.target_read ? 100 : job.replace_screenshot ? 1000 : 250,NULL);
}

static void try_restore(void) {
    if (GetClipboardSequenceNumber()!=job.seq || (job.restore_owner && GetClipboardOwner()!=job.restore_owner)) {
        done(L"已保留新复制的内容。",FALSE); return;
    }
    if (OpenClipboard(job.host)) {
        if (GetClipboardSequenceNumber()!=job.seq || (job.restore_owner && GetClipboardOwner()!=job.restore_owner)) {
            CloseClipboard(); done(L"已保留新复制的内容。",FALSE); return;
        }
        if (!job.restore_started) job.restore_started=EmptyClipboard();
        if (job.restore_started) job.restore_owner=job.host;
        BOOL complete=job.restore_started;
        for (size_t i=0;job.restore_started && i<job.count;++i) {
            SavedFormat *saved=&job.saved[i];
            if (saved->data) {
                if (SetClipboardData(saved->format,saved->data)) saved->data=NULL;
                else { complete=FALSE; break; }
            }
        }
        CloseClipboard();
        if (complete) { HJ_TRACE("restored"); done(job.result,job.error); return; }
        if (job.restore_started) {
            if (GetClipboardOwner()!=job.host) { done(L"已保留新复制的内容。",FALSE); return; }
            job.seq=GetClipboardSequenceNumber();
        }
    }
    if (!job.warned && GetTickCount64()>=job.deadline) {
        job.warned=TRUE;
        tx_report(L"正在等待恢复剪贴板。",FALSE);
        SetTimer(job.host,HANJIAN_TX_TIMER,500,NULL);
    }
}

BOOL tx_busy(void) { return job.phase!=IDLE; }
BOOL tx_waiting_for_paste(void) { return job.phase==PASTED && !job.replace_screenshot; }
BOOL tx_can_abandon(void) { return job.phase==RESTORE || tx_waiting_for_paste(); }

void tx_abandon(void) {
    if (!tx_can_abandon() || job.in_tick) return;
    pending.host=NULL;
    BOOL partial=job.restore_started;
    // If another application temporarily holds the lock, delayed_text remains
    // independently renderable until a read, replacement, or orderly shutdown.
    tx_render_all(job.host);
    done(partial ? L"已停止恢复；剪贴板保留已恢复的格式。" : L"已保留当前剪贴板并结束等待。",FALSE);
}

void tx_continue(void) {
    if (!tx_can_abandon() || job.in_tick) return;
    if (job.phase==PASTED) {
        if (GetClipboardOwner()!=job.host) { done(L"已保留新复制的内容。",FALSE); return; }
        job.seq=GetClipboardSequenceNumber();
        restore(L"已按确认恢复剪贴板。",FALSE);
    }
    tx_tick(job.host);
}

void tx_cancel_pending(void) { pending.host=NULL; }

static void start_request(Request r) {
    job.foreground=r.foreground; job.control=r.control;
    GetWindowThreadProcessId(job.foreground,&job.target_pid);
    if (job.control) GetWindowThreadProcessId(job.control,&job.control_pid);
    job.host=r.host; job.vk=r.vk; job.phrases=r.phrases; job.copy_only=r.copy_only;
    job.seq=GetClipboardSequenceNumber(); job.phase=RELEASE;
    job.deadline=GetTickCount64()+2000;
    if (!SetTimer(r.host,HANJIAN_TX_TIMER,10,NULL)) { done(L"无法启动快捷转换。",TRUE); return; }
    tx_tick(r.host);
}

static void run_pending(void) {
    if (!pending.host || tx_busy()) return;
    Request r=pending;
    pending.host=NULL;
    HWND top,control;
    if (GetTickCount64()<=r.expires && location(&top,&control) &&
        r.foreground==top && r.control==control &&
        (GetClipboardSequenceNumber()==r.seq || GetClipboardOwner()==r.host))
        start_request(r);
}

void tx_tick(HWND host) {
    if (!tx_busy() || host!=job.host || job.in_tick) return;
    job.in_tick=TRUE;
    switch (job.phase) {
    case RELEASE: begin_copy(); break;
    case COPYING: check_copy(); break;
    case PASTED:
        if (GetClipboardOwner()!=job.host) { done(L"已保留新复制的内容。",FALSE); break; }
        job.seq=GetClipboardSequenceNumber();
        if (GetTickCount64()>=job.deadline) {
            if (job.target_read || job.replace_screenshot) restore(L"已发送简体替换。",FALSE);
            else if (!job.warned) {
                job.warned=TRUE;
                tx_report(L"可继续选中下一段转换，或在托盘恢复原剪贴板。",FALSE);
                KillTimer(job.host,HANJIAN_TX_TIMER);
            }
        }
        break;
    default: break;
    }
    if (job.phase==PREPARED) publish();
    if (job.phase==RESTORE) try_restore();
    job.in_tick=FALSE;
    run_pending();
}

void tx_start(HWND host,UINT vk,BOOL phrases,BOOL copy_only) {
    ULONGLONG now=GetTickCount64();
    Request r={.host=host,.vk=vk,.phrases=phrases,.copy_only=copy_only,
               .seq=GetClipboardSequenceNumber(),.expires=now+2000};
    if (!location(&r.foreground,&r.control)) {
        if (!tx_busy()) tx_report(L"未取得当前输入位置。",TRUE);
        return;
    }
    if (tx_busy()) {
        BOOL same=r.foreground==job.foreground && r.control==job.control;
        if (job.phase!=PASTED || job.in_tick) {
            // Before Ctrl+V, a second press at the same location is the same
            // request. A different location may proceed only while still focused.
            if (!same || (job.phase==RESTORE && (!job.paste_requested || now-job.paste_time>=180))) pending=r;
            return;
        }
        pending.host=NULL;
        if (GetClipboardOwner()!=host) done(L"已保留新复制的内容。",FALSE);
        else {
            if (same && now-job.paste_time<180) return;
            if (job.target_read) {
                pending=r;
                job.seq=GetClipboardSequenceNumber();
                restore(L"已发送简体替换。",FALSE);
                if (tx_busy()) tx_tick(host); else run_pending();
                return;
            }
            // A genuine new shortcut supersedes the unresolved paste. Leave
            // its result readable until Ctrl+C in the new selection succeeds.
            previous=job;
            memset(&job,0,sizeof(job));
        }
    }
    start_request(r);
}
