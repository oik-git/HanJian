#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <wchar.h>
#include <stdlib.h>
#include "convert.h"
#include "transaction.h"
#include "settings.h"
#include "profile.h"

enum { HOTKEY_A=104, HOTKEY_B, MENU_OPEN=201, MENU_PAUSE, MENU_EXIT,
       MENU_RESTORE, MENU_ABANDON,
       TRAY_EVENT=WM_APP+1, OPEN_SETTINGS, DEFER_CLOSE };
#ifdef HJ_PROFILE
static const wchar_t appclass[]=L"HanJian.Native.Profile.1";
static const wchar_t mutexname[]=L"Local\\HanJian.Native.Profile.1";
#else
static const wchar_t appclass[]=L"HanJian.Native.Portable.1";
static const wchar_t mutexname[]=L"Local\\HanJian.Native.Portable.1";
#endif
static HWND host;
static Settings config;
static int binding;
static BOOL paused, closing, want_settings, confirming_exit;
static UINT shell_ready;
static NOTIFYICONDATAW icon;
static wchar_t last[176]=L"就绪";
int settings_hotkey_state(void) { return paused ? 2 : binding ? 1 : 0; }

static void shortcut_text(wchar_t *s, size_t size) {
    wchar_t key[8];
    if (config.vk >= VK_F1 && config.vk <= VK_F11)
        swprintf(key,8,L"F%u",config.vk - VK_F1 + 1);
    else swprintf(key,8,L"%lc",(wchar_t)config.vk);
    swprintf(s,size,L"%ls%ls%ls%ls",config.mods & MOD_CONTROL ? L"Ctrl+" : L"",
        config.mods & MOD_ALT ? L"Alt+" : L"",config.mods & MOD_SHIFT ? L"Shift+" : L"",key);
}
static void tray_icon(DWORD action) {
    wchar_t combo[48];
    shortcut_text(combo,48);
    icon.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
    swprintf(icon.szTip,128,L"简键便携版 · %ls\n%.75ls",combo,
        paused ? L"已暂停" : !binding ? L"快捷键尚未注册" : last);
    Shell_NotifyIconW(action,&icon);
}
void tx_report(const wchar_t *message, BOOL alert) {
    lstrcpynW(last,message,176);
    SetWindowTextW(host,last);
    tray_icon(NIM_MODIFY);
    if (alert || wcsstr(message,L"已是简体") || wcsstr(message,L"已经是简体") || wcsstr(message,L"已复制")) {
        icon.uFlags=NIF_INFO;
        lstrcpynW(icon.szInfoTitle,L"简键便携版",64);
        lstrcpynW(icon.szInfo,message,256);
        icon.dwInfoFlags=NIIF_INFO|NIIF_NOSOUND;
        Shell_NotifyIconW(NIM_MODIFY,&icon);
    }
}
static int bind_shortcut(const Settings *s) {
    if (!settings_hotkey_allowed(s->vk,s->mods)) return 0;
    int next=binding==HOTKEY_A ? HOTKEY_B : HOTKEY_A;
    return RegisterHotKey(host,next,s->mods|MOD_NOREPEAT,s->vk) ? next : 0;
}
SettingsApplyResult apply_settings(const Settings *s, BOOL apply_hotkey) {
    int next=0;
    if (!settings_hotkey_allowed(s->vk,s->mods)) return SETTINGS_KEY_UNAVAILABLE;
    if (apply_hotkey && !paused && (!binding || s->vk!=config.vk || s->mods!=config.mods)) {
        next=bind_shortcut(s);
        if (!next) return SETTINGS_KEY_UNAVAILABLE;
    }
    if (!save_settings(s)) {
        if (next) UnregisterHotKey(host,next);
        return SETTINGS_WRITE_FAILED;
    }
    if (next) {
        if (binding) UnregisterHotKey(host,binding);
        binding=next;
    }
    config=*s;
    tx_report(L"设置已保存",FALSE);
    return SETTINGS_APPLIED;
}
static void pause_resume(void) {
    tx_cancel_pending();
    if (binding) { UnregisterHotKey(host,binding); binding=0; paused=TRUE; }
    else {
        binding=bind_shortcut(&config); paused=FALSE;
        if (!binding) { settings_hotkey_changed(); tx_report(L"快捷键已被占用。请退出旧版，或在设置中选择其他组合。",TRUE); return; }
    }
    tx_report(paused ? L"已暂停" : L"就绪",FALSE);
    settings_hotkey_changed();
}
static void open_settings(void) {
    tx_cancel_pending();
    if (tx_busy() && !tx_can_abandon()) want_settings=TRUE;
    else show_settings(host,&config);
}
static void dispatch_tick(void) {
    tx_tick(host);
    if (!tx_busy()) {
        hj_profile_finish();
        if (closing) PostMessageW(host,DEFER_CLOSE,0,0);
        else if (want_settings) { want_settings=FALSE; open_settings(); }
    } else if (tx_can_abandon()) {
        if (closing) { closing=FALSE; PostMessageW(host,WM_CLOSE,0,0); }
        else if (want_settings) { want_settings=FALSE; open_settings(); }
    }
}
static LRESULT CALLBACK wndproc(HWND h,UINT m,WPARAM w,LPARAM l) {
    switch(m) {
    case WM_HOTKEY:
        if (binding && w==(WPARAM)binding && !closing) {
            if (settings_capture_registered_key(config.vk,config.mods)) return 0;
            if (!tx_busy()) hj_profile_start();
            tx_start(host,config.vk,config.phrases,config.copy_only);
            if (!tx_busy()) hj_profile_finish();
        }
        return 0;
    case WM_RENDERFORMAT: tx_render_format((UINT)w); return 0;
    case WM_RENDERALLFORMATS: tx_render_all(h); return 0;
    case WM_DESTROYCLIPBOARD: tx_clipboard_lost(); return 0;
    case WM_TIMER:
        if (w==HANJIAN_TX_TIMER) dispatch_tick();
        return 0;
    case WM_CLIPBOARDUPDATE: if(tx_busy()) dispatch_tick(); return 0;
    case OPEN_SETTINGS: open_settings(); return 0;
    case TRAY_EVENT:
        if(l==WM_LBUTTONDBLCLK) open_settings();
        if(l==WM_RBUTTONUP || l==WM_CONTEXTMENU) {
            HMENU menu=CreatePopupMenu(); POINT p;
            AppendMenuW(menu,MF_STRING|MF_GRAYED,0,last);
            AppendMenuW(menu,MF_SEPARATOR,0,NULL);
            if(tx_can_abandon()) {
                AppendMenuW(menu,MF_STRING,MENU_RESTORE,tx_waiting_for_paste() ? L"文字已粘贴，恢复原剪贴板" : L"重试恢复剪贴板");
                AppendMenuW(menu,MF_STRING,MENU_ABANDON,L"放弃本次恢复，结束等待");
                AppendMenuW(menu,MF_SEPARATOR,0,NULL);
            }
            AppendMenuW(menu,MF_STRING,MENU_OPEN,L"设置与手动转换");
            AppendMenuW(menu,MF_STRING,MENU_PAUSE,paused ? L"恢复快捷键" : binding ? L"暂停快捷键" : L"重新注册快捷键");
            AppendMenuW(menu,MF_STRING,MENU_EXIT,L"退出");
            GetCursorPos(&p); SetForegroundWindow(h);
            UINT cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,p.x,p.y,0,h,NULL);
            DestroyMenu(menu); PostMessageW(h,WM_NULL,0,0);
            if(cmd) PostMessageW(h,WM_COMMAND,cmd,0);
        }
        return 0;
    case WM_COMMAND:
        if(w==MENU_OPEN) open_settings();
        else if(w==MENU_RESTORE && tx_can_abandon()) { tx_continue(); dispatch_tick(); }
        else if(w==MENU_ABANDON && tx_can_abandon()) { tx_abandon(); dispatch_tick(); }
        else if(w==MENU_PAUSE) pause_resume();
        else if(w==MENU_EXIT) PostMessageW(h,WM_CLOSE,0,0);
        return 0;
    case WM_CLOSE: case DEFER_CLOSE:
        tx_cancel_pending();
        if(confirming_exit) return 0;
        confirming_exit=TRUE;
        if(!closing && !settings_can_close()) { confirming_exit=FALSE; return 0; }
        if(tx_can_abandon()) {
            int choice=MessageBoxW(h,L"原剪贴板尚未恢复。选择“是”放弃这次恢复并退出；选择“否”继续等待。",
                L"退出简键",MB_ICONQUESTION|MB_YESNO|MB_DEFBUTTON2);
            if(choice!=IDYES) { closing=FALSE; confirming_exit=FALSE; return 0; }
            tx_abandon(); hj_profile_finish();
        }
        closing=TRUE;
        if(!tx_busy()) {
            if (!tx_render_all(h) && MessageBoxW(h,L"剪贴板仍被占用，待粘贴文字可能无法保留。仍要退出吗？",
                  L"退出简键",MB_ICONQUESTION|MB_YESNO|MB_DEFBUTTON2)!=IDYES) {
                closing=FALSE; confirming_exit=FALSE; return 0;
            }
            DestroyWindow(h);
        }
        confirming_exit=FALSE; return 0;
    case WM_DESTROY:
        if(binding) UnregisterHotKey(h,binding);
        RemoveClipboardFormatListener(h);
        Shell_NotifyIconW(NIM_DELETE,&icon);
        PostQuitMessage(0); return 0;
    default:
        if(shell_ready && m==shell_ready) tray_icon(NIM_ADD);
        return DefWindowProcW(h,m,w,l);
    }
}
int WINAPI wWinMain(HINSTANCE app,HINSTANCE prev,PWSTR command,int show) {
    (void)prev; (void)show;
    if (!wcscmp(command,L"--self-test")) {
        wchar_t *a=convert_text(L"頭髮乾了",FALSE), *b=convert_text(L"滑鼠與軟體",TRUE);
        int result=(!a || !b || wcscmp(a,L"头发干了") || wcscmp(b,L"鼠标与软件")) ? 1 : 0;
        free(a); free(b); converter_reset(); return result;
    }
    HANDLE mutex=CreateMutexW(NULL,FALSE,mutexname);
    if (!mutex) return 2;
    if(GetLastError()==ERROR_ALREADY_EXISTS) {
        HWND other=FindWindowW(appclass,NULL);
        if(other) { DWORD pid; GetWindowThreadProcessId(other,&pid); AllowSetForegroundWindow(pid); PostMessageW(other,OPEN_SETTINGS,0,0); }
        CloseHandle(mutex); return 0;
    }
    HRESULT ole=OleInitialize(NULL);
    WNDCLASSW wc={0}; wc.hInstance=app; wc.lpfnWndProc=wndproc; wc.lpszClassName=appclass;
    if(!RegisterClassW(&wc)) return 2;
    host=CreateWindowExW(WS_EX_TOOLWINDOW,appclass,L"简键便携版",WS_POPUP,0,0,0,0,NULL,NULL,app,NULL);
    if(!host) return 2;
    BOOL config_ok=load_settings(&config);
    BOOL migrated=settings_reserved_fallback() && save_settings(&config);
    icon.cbSize=sizeof(icon); icon.hWnd=host; icon.uID=1; icon.uCallbackMessage=TRAY_EVENT;
    icon.hIcon=LoadIconW(app,MAKEINTRESOURCEW(1)); shell_ready=RegisterWindowMessageW(L"TaskbarCreated");
    AddClipboardFormatListener(host);
    binding=bind_shortcut(&config); tray_icon(NIM_ADD);
    if(settings_reserved_fallback() && !binding) tx_report(L"原快捷键与复制或粘贴冲突，备用 Ctrl+Q 也已被占用。请在设置中更换组合。",TRUE);
    else if(!binding) tx_report(L"快捷键已被占用。请退出旧版后点托盘的“重新注册快捷键”，或打开设置更换组合。",TRUE);
    else if(settings_reserved_fallback()) tx_report(migrated ? L"原快捷键与复制或粘贴冲突，已改用 Ctrl+Q。" : L"本次已改用 Ctrl+Q。设置文件无法更新。",TRUE);
    else if(!config_ok) tx_report(L"已使用默认快捷键 Ctrl+Q。",FALSE);
    MSG msg;
    while(GetMessageW(&msg,NULL,0,0)>0) {
        if(settings_dialog_message(&msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    converter_reset(); if(SUCCEEDED(ole)) OleUninitialize(); CloseHandle(mutex);
    return 0;
}
