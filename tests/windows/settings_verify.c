/* Standalone check. Build target lives beside an isolated settings.json. */
#undef NDEBUG
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#ifdef HJ_VERIFY_BINDING
/* Also build this test with the production settings, transaction and engine
   sources. Replace only Windows registration, persistence, and tray effects. */
#include <shellapi.h>
#include <assert.h>
#include <stdio.h>
#include "settings.h"
static BOOL test_register(HWND, int, UINT, UINT);
static BOOL test_release(HWND, int);
static BOOL test_save(const Settings *);
#define RegisterHotKey test_register
#define UnregisterHotKey test_release
#define save_settings test_save
#define SetWindowTextW(h, s) TRUE
#define Shell_NotifyIconW(a, i) TRUE
#include "main.c"

static BOOL owned[2] = {TRUE, FALSE}, refuse_key, refuse_write;
static unsigned registrations, saves, releases;
static BOOL test_register(HWND window, int id, UINT mods, UINT vk) {
    assert(window == host && (id == HOTKEY_A || id == HOTKEY_B) && (mods & MOD_NOREPEAT));
    assert(vk == '8' && !owned[id-HOTKEY_A]);
    ++registrations;
    return owned[id-HOTKEY_A] = !refuse_key;
}
static BOOL test_release(HWND window, int id) {
    assert(window == host && (id == HOTKEY_A || id == HOTKEY_B) && owned[id-HOTKEY_A]);
    owned[id-HOTKEY_A] = FALSE;
    ++releases;
    return TRUE;
}
static BOOL test_save(const Settings *s) {
    assert(s->vk == '8');
    if (!paused) assert(owned[0] && owned[1]);
    ++saves;
    return !refuse_write;
}
int main(void) {
    config = (Settings){'Q', MOD_CONTROL, FALSE, FALSE};
    binding = HOTKEY_A;
    Settings next = {'8', MOD_ALT, FALSE, FALSE};
    refuse_key = TRUE;
    assert(apply_settings(&next, TRUE) == SETTINGS_KEY_UNAVAILABLE);
    assert(owned[0] && !owned[1] && config.vk == 'Q' && binding == HOTKEY_A && !saves && !releases);
    refuse_key = FALSE; refuse_write = TRUE;
    assert(apply_settings(&next, TRUE) == SETTINGS_WRITE_FAILED);
    assert(owned[0] && !owned[1] && config.vk == 'Q' && binding == HOTKEY_A && saves == 1 && releases == 1);
    refuse_write = FALSE;
    assert(apply_settings(&next, TRUE) == SETTINGS_APPLIED);
    assert(!owned[0] && owned[1] && config.vk == '8' && binding == HOTKEY_B && registrations == 3);
    wchar_t combo[48];
    shortcut_text(combo, 48);
    assert(!wcscmp(combo, L"Alt+8"));
    assert(test_release(host, binding)); binding = 0; paused = TRUE;
    next.mods = MOD_CONTROL;
    assert(apply_settings(&next, TRUE) == SETTINGS_APPLIED && registrations == 3 && !binding);
    assert(settings_hotkey_state() == 2 && saves == 3);
    puts("PASS native registration conflict, write failure rollback, successful switch, tray digit, paused settings");
    return 0;
}
#else
static int decision = IDCANCEL, prompts;
static UINT held_mods;
static HWND test_foreground, test_focus;
static SHORT test_key_state(int vk) {
    UINT bit = vk == VK_CONTROL ? MOD_CONTROL : vk == VK_MENU ? MOD_ALT :
               vk == VK_SHIFT ? MOD_SHIFT : vk == VK_LWIN ? MOD_WIN : 0;
    return held_mods & bit ? (SHORT)0x8000 : 0;
}
static int test_question(HWND h, LPCWSTR text, LPCWSTR title, UINT flags) {
    (void)h; (void)text; (void)title; (void)flags;
    ++prompts; return decision;
}
#define MessageBoxW test_question
#define GetForegroundWindow() test_foreground
#define GetFocus() test_focus
#define GetKeyState test_key_state
#define GetClipboardOwner() ((HWND)0)
#include "settings.c"
#include <assert.h>

static BOOL register_attempt;
SettingsApplyResult apply_settings(const Settings *s, BOOL apply_hotkey) {
    register_attempt = apply_hotkey;
    if (apply_hotkey && s->vk == 'X') return SETTINGS_KEY_UNAVAILABLE;
    return save_settings(s) ? SETTINGS_APPLIED : SETTINGS_WRITE_FAILED;
}
BOOL tx_busy(void) { return TRUE; }
static int hotkey_state = 1;
int settings_hotkey_state(void) { return hotkey_state; }
wchar_t *convert_text(const wchar_t *text, BOOL phrases) {
    (void)text; (void)phrases;
    return _wcsdup(L"繁体测试");
}
void converter_reset(void) {}

static void click(int id) {
    SendMessageW(panel, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)ctl(id));
}

static BOOL press(UINT message, UINT vk, UINT mods) {
    held_mods = mods;
    MSG input = {.hwnd=ctl(RECORD), .message=message, .wParam=vk};
    return settings_dialog_message(&input);
}

int main(void) {
    Settings s;
    assert(parse_settings("{\"letter\":\"F9\",\"phrases\":true}", &s));
    assert(s.vk == VK_F9 && s.mods == (MOD_CONTROL|MOD_ALT) && s.phrases);
    assert(!parse_settings("{\"letter\":\"Q\",\"modifier\":\"none\"}", &s));
    assert(!parse_settings("{\"letter\":\"F12\"}", &s));
    for (unsigned digit = '0'; digit <= '9'; ++digit) {
        Settings numeric = {digit, MOD_CONTROL | MOD_SHIFT, FALSE, TRUE}, loaded;
        assert(save_settings(&numeric) && load_settings(&loaded));
        assert(loaded.vk == digit && loaded.mods == (MOD_CONTROL | MOD_SHIFT) && loaded.copy_only);
        assert(!settings_hotkey_allowed(digit, 0));
    }
    assert(!parse_settings("{\"letter\":\"A\",}", &s));
    assert(!parse_settings("{\"copy_only\":true", &s));
    assert(!settings_hotkey_allowed('C', MOD_CONTROL) && !settings_hotkey_allowed('V', MOD_CONTROL));
    assert(settings_hotkey_allowed('C', MOD_CONTROL|MOD_SHIFT) && settings_hotkey_allowed('V', MOD_ALT));
    for (unsigned i=0; i<2; ++i) {
        wchar_t *path=settings_path();
        FILE *f=_wfopen(path, L"wb");
        free(path); assert(f);
        assert(fprintf(f,"{\"phrases\":true,\"modifier\":\"ctrl\",\"letter\":\"%c\",\"copy_only\":true}", i?'V':'C') > 0);
        assert(!fclose(f));
        assert(!load_settings(&s) && settings_reserved_fallback() && s.vk=='Q' && s.mods==MOD_CONTROL);
        assert(s.phrases && s.copy_only);
        s.vk = i?'V':'C';
        assert(!save_settings(&s));
    }
    s = (Settings){'Q', MOD_CONTROL, TRUE, FALSE};
    assert(save_settings(&s));
    Settings loaded;
    assert(load_settings(&loaded) && loaded.vk == s.vk && loaded.mods == s.mods && loaded.phrases);
    assert(!settings_reserved_fallback());

    WNDCLASSW cls = {0};
    cls.hInstance = GetModuleHandleW(NULL); cls.lpfnWndProc = panel_proc;
    cls.lpszClassName = L"HanJian.Settings.HiddenTest";
    assert(RegisterClassW(&cls));
    active = s;
    HWND h = CreateWindowW(cls.lpszClassName,L"测试",WS_OVERLAPPEDWINDOW,
                           0,0,540,535,NULL,NULL,cls.hInstance,NULL);
    assert(h && !IsWindowVisible(h) && panel == h);
    assert(SendMessageW(ctl(KEY), CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)L"C")==CB_ERR);
    assert(SendMessageW(ctl(KEY), CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)L"V")==CB_ERR);
    wchar_t label[144];
    hotkey_state = 2; settings_hotkey_changed();
    assert(GetWindowTextW(ctl(KEY_LABEL),label,COUNT(label)) && wcsstr(label,L"已暂停"));
    hotkey_state = 0; settings_hotkey_changed();
    assert(GetWindowTextW(ctl(KEY_LABEL),label,COUNT(label)) && wcsstr(label,L"未启用"));
    assert(IsWindowEnabled(ctl(APPLY)));
    hotkey_state = 1; settings_hotkey_changed();
    assert(GetWindowTextW(ctl(KEY_LABEL),label,COUNT(label)) && wcsstr(label,L"转为简体"));
    assert(!IsWindowEnabled(ctl(APPLY)) && settings_can_close() && !prompts);
    assert(SendMessageW(ctl(KEY),CB_FINDSTRINGEXACT,(WPARAM)-1,(LPARAM)L"9")!=CB_ERR);
    test_foreground = h; test_focus = ctl(RECORD);
    click(RECORD);
    assert(recording && !IsWindowEnabled(ctl(APPLY)) && IsWindowEnabled(ctl(REVERT)));
    assert(press(WM_KEYDOWN,VK_CONTROL,MOD_CONTROL) && recording);
    assert(press(WM_KEYDOWN,'C',MOD_CONTROL) && recording);
    assert(press(WM_KEYDOWN,'V',MOD_CONTROL) && recording);
    assert(GetWindowTextW(ctl(RECORD_HINT),label,COUNT(label)) && wcsstr(label,L"Ctrl+V"));
    assert(press(WM_KEYDOWN,VK_F12,0) && recording);
    assert(press(WM_KEYDOWN,'7',0) && recording);
    assert(press(WM_KEYDOWN,'S',MOD_WIN|MOD_CONTROL) && recording);
    assert(press(WM_KEYDOWN,'7',MOD_CONTROL|MOD_SHIFT) && !recording);
    assert(selected_settings().vk == '7' && selected_settings().mods == (MOD_CONTROL|MOD_SHIFT));
    assert(active.vk == 'Q' && load_settings(&loaded) && loaded.vk == 'Q');
    assert(GetWindowTextW(ctl(KEY_LABEL),label,COUNT(label)) && wcsstr(label,L"Ctrl + Q"));
    click(RECORD); assert(press(WM_KEYDOWN,VK_ESCAPE,0));
    assert(!recording && panel==h && selected_settings().vk=='7');
    click(REVERT);
    assert(!recording && selected_settings().vk=='Q' && !IsWindowEnabled(ctl(APPLY)));
    click(RECORD); assert(settings_capture_registered_key('Q',MOD_CONTROL) && !recording);
    assert(!IsWindowEnabled(ctl(APPLY)));
    click(RECORD); test_foreground = NULL;
    assert(!settings_capture_registered_key('Q',MOD_CONTROL));
    SendMessageW(h,WM_ACTIVATE,WA_INACTIVE,0); assert(!recording);
    test_foreground=h;
    click(RECORD); press(WM_KEYDOWN,VK_TAB,0); assert(!recording);
    click(RECORD); assert(press(WM_SYSKEYDOWN,'2',MOD_ALT) && !recording);
    click(APPLY); assert(active.vk=='2' && active.mods==MOD_ALT);
    assert(load_settings(&loaded) && loaded.vk=='2' && loaded.mods==MOD_ALT);
    click(RECORD); assert(press(WM_KEYDOWN,'X',MOD_CONTROL)); click(APPLY);
    assert(active.vk=='2' && selected_settings().vk=='2' && load_settings(&loaded) && loaded.vk=='2');
    assert(GetWindowTextW(ctl(KEY_LABEL),label,COUNT(label)) && wcsstr(label,L"Alt + 2"));
    assert(GetWindowTextW(ctl(RECORD_HINT),label,COUNT(label)) && wcsstr(label,L"被占用"));
    click(RECORD); assert(press(WM_KEYDOWN,VK_F8,0)); click(APPLY);
    assert(active.vk==VK_F8 && !active.mods);
    click(RECORD); assert(press(WM_KEYDOWN,'Q',MOD_CONTROL)); click(APPLY);
    assert(active.vk=='Q' && active.mods==MOD_CONTROL && !IsWindowEnabled(ctl(REVERT)));
    assert(!IsWindowEnabled(ctl(COPY_TEXT)) && !IsWindowEnabled(ctl(CONVERT)));
    SendMessageW(ctl(EDITOR), EM_REPLACESEL, TRUE, (LPARAM)L"繁體測試");
    assert(IsWindowEnabled(ctl(COPY_TEXT)) && IsWindowEnabled(ctl(CONVERT)));
    SendMessageW(h, WM_CLOSE, 0, 0);
    assert(panel == h && prompts == 1);
    decision = IDYES; assert(!settings_can_close() && prompts == 2); /* copy during tx is blocked */
    decision = IDNO; assert(settings_can_close() && prompts == 3);
    SendMessageW(ctl(EDITOR),EM_SETMODIFY,FALSE,0);
    assert(settings_can_close() && prompts == 3);
    manual_convert();
    wchar_t result[80];
    assert(GetWindowTextW(ctl(EDITOR),result,COUNT(result)) && !wcscmp(result,L"繁体测试"));
    assert(SendMessageW(ctl(EDITOR),EM_CANUNDO,0,0));
    assert(SendMessageW(ctl(EDITOR),EM_UNDO,0,0));
    assert(GetWindowTextW(ctl(EDITOR),result,COUNT(result)) && !wcscmp(result,L"繁體測試"));
    manual_copy();
    assert(GetWindowTextW(ctl(STATUS),result,COUNT(result)) && wcsstr(result,L"稍后复制"));
    CheckDlgButton(h,COPY_ONLY,BST_CHECKED);
    hotkey_state = 0; settings_hotkey_changed();
    populate_keys(MOD_CONTROL,VK_F8);
    commit(FALSE);
    assert(!register_attempt && load_settings(&loaded) && loaded.copy_only && loaded.vk=='Q');
    assert(selected_settings().vk==VK_F8 && IsWindowEnabled(ctl(APPLY)));
    assert(GetWindowTextW(ctl(STATUS),result,COUNT(result)) && wcsstr(result,L"才会生效"));
    hotkey_state = 1; settings_hotkey_changed();
    assert(GetWindowTextW(ctl(KEY_LABEL),label,COUNT(label)) && wcsstr(label,L"复制简体结果"));
    populate_keys(MOD_CONTROL,'X');
    commit(TRUE);
    assert(register_attempt);
    assert(selected_settings().vk == 'Q');
    assert(GetWindowTextW(ctl(RECORD_HINT),result,COUNT(result)) && wcsstr(result,L"被占用"));
    SetWindowPos(h,NULL,0,0,720,620,SWP_NOZORDER);
    RECT r;
    assert(GetWindowRect(ctl(EDITOR),&r) && r.right-r.left > 540);
    DestroyWindow(h);
    assert(!panel && !ui_font);
    puts("PASS settings JSON, recording, protected shortcuts, digits, Esc/Tab/cancel, focus, staged changes, registration conflicts, hidden Win32 controls, undo, resize, busy and empty copy");
    return 0;
}
#endif
