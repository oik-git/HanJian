#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#include "settings.h"
#include "convert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <limits.h>

extern BOOL tx_busy(void);

typedef struct {
    const char *key;
    const wchar_t *label;
    UINT mods;
} Modifier;

static const Modifier modifiers[] = {
    {"none", L"单键", 0}, {"ctrl", L"Ctrl", MOD_CONTROL}, {"alt", L"Alt", MOD_ALT},
    {"ctrl_shift", L"Ctrl + Shift", MOD_CONTROL | MOD_SHIFT},
    {"alt_shift", L"Alt + Shift", MOD_ALT | MOD_SHIFT},
    {"ctrl_alt", L"Ctrl + Alt", MOD_CONTROL | MOD_ALT},
    {"ctrl_alt_shift", L"Ctrl + Alt + Shift", MOD_CONTROL | MOD_ALT | MOD_SHIFT}
};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static int modifier_index(UINT bits) {
    for (size_t i = 0; i < COUNT(modifiers); ++i)
        if (modifiers[i].mods == bits) return (int)i;
    return -1;
}

static BOOL copy_or_paste(UINT vk, UINT mods) {
    return mods == MOD_CONTROL && (vk == 'C' || vk == 'V');
}

BOOL settings_hotkey_allowed(UINT vk, UINT mods) {
    return !copy_or_paste(vk, mods) && modifier_index(mods) >= 0 &&
        ((vk >= VK_F1 && vk <= VK_F11) || (mods && ((vk >= 'A' && vk <= 'Z') ||
                                                    (vk >= '0' && vk <= '9'))));
}

static BOOL reserved_fallback;

BOOL settings_reserved_fallback(void) {
    return reserved_fallback;
}

static wchar_t *settings_path(void) {
    const DWORD capacity = 32768;
    wchar_t *path = malloc(capacity * sizeof(*path));
    if (!path) return NULL;
    DWORD len = GetModuleFileNameW(NULL, path, capacity);
    wchar_t *slash = len && len < capacity ? wcsrchr(path, L'\\') : NULL;
    if (!slash || (size_t)(slash - path) + COUNT(L"\\settings.json") > capacity) {
        free(path);
        return NULL;
    }
    wcscpy(slash, L"\\settings.json");
    return path;
}

static const char *space(const char *p) {
    return p + strspn(p, " \t\r\n");
}

/* The settings writer only emits flat scalar values. Also accept unknown flat
   keys written by older editions; never apply a partially parsed binding. */
static BOOL string_token(const char **cursor, const char **start, size_t *length) {
    const char *p = *cursor;
    if (*p != '"') return FALSE;
    *start = ++p;
    while (*p && *p != '"') {
        if ((unsigned char)*p < 0x20) return FALSE;
        if (*p == '\\' && *++p == 0) return FALSE;
        ++p;
    }
    if (*p != '"') return FALSE;
    *length = (size_t)(p - *start);
    *cursor = p + 1;
    return TRUE;
}

static BOOL matches(const char *p, size_t len, const char *literal) {
    return len == strlen(literal) && !memcmp(p, literal, len);
}

static BOOL parse_settings(const char *p, Settings *out) {
    /* Existing files predating "modifier" use Ctrl+Alt+letter. */
    Settings result = {'S', MOD_CONTROL | MOD_ALT, FALSE, FALSE};
    p = space(p);
    if (*p++ != '{') return FALSE;
    p = space(p);
    while (*p != '}') {
        const char *name, *value;
        size_t nlen, vlen;
        if (!string_token(&p, &name, &nlen)) return FALSE;
        p = space(p);
        if (*p++ != ':') return FALSE;
        p = space(p);
        BOOL quoted = *p == '"';
        if (quoted) {
            if (!string_token(&p, &value, &vlen)) return FALSE;
        } else {
            value = p;
            p += strcspn(p, ",} \r\n\t");
            vlen = (size_t)(p - value);
            if (!vlen) return FALSE;
        }
        if (matches(name, nlen, "letter")) {
            if (!quoted) return FALSE;
            if (vlen == 1 && ((*value >= 'A' && *value <= 'Z') || (*value >= '0' && *value <= '9')))
                result.vk = (UINT)*value;
            else {
                UINT vk = 0;
                for (unsigned i = 1; i <= 11; ++i) {
                    char label[8]; snprintf(label, sizeof(label), "F%u", i);
                    if (matches(value, vlen, label)) vk = VK_F1 + i - 1;
                }
                if (!vk) return FALSE;
                result.vk = vk;
            }
        } else if (matches(name, nlen, "modifier")) {
            size_t i = 0;
            while (i < COUNT(modifiers) && !matches(value, vlen, modifiers[i].key)) ++i;
            if (!quoted || i == COUNT(modifiers)) return FALSE;
            result.mods = modifiers[i].mods;
        } else if (matches(name, nlen, "phrases") || matches(name, nlen, "copy_only")) {
            BOOL on = matches(value, vlen, "true");
            if (quoted || (!on && !matches(value, vlen, "false"))) return FALSE;
            if (matches(name, nlen, "phrases")) result.phrases = on;
            else result.copy_only = on;
        }
        p = space(p);
        if (*p == '}') break;
        if (*p++ != ',') return FALSE;
        p = space(p);
        if (*p == '}') return FALSE;
    }
    if (*space(p + 1)) return FALSE;
    if (copy_or_paste(result.vk, result.mods)) {
        result.vk = 'Q';
        *out = result;
        reserved_fallback = TRUE;
        return FALSE;
    }
    if (!settings_hotkey_allowed(result.vk, result.mods)) return FALSE;
    *out = result;
    return TRUE;
}

BOOL load_settings(Settings *settings) {
    reserved_fallback = FALSE;
    *settings = (Settings){'Q', MOD_CONTROL, FALSE, FALSE};
    wchar_t *path = settings_path();
    if (!path) return FALSE;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD error = GetLastError();
    free(path);
    if (h == INVALID_HANDLE_VALUE) return error == ERROR_FILE_NOT_FOUND;
    char bytes[8193];
    DWORD got = 0;
    BOOL ok = ReadFile(h, bytes, sizeof(bytes), &got, NULL);
    CloseHandle(h);
    if (!ok || got >= sizeof(bytes) || memchr(bytes, 0, got)) return FALSE;
    bytes[got] = 0;
    return parse_settings(bytes + (got >= 3 && !memcmp(bytes, "\xef\xbb\xbf", 3) ? 3 : 0), settings);
}

BOOL save_settings(const Settings *settings) {
    if (!settings_hotkey_allowed(settings->vk, settings->mods)) return FALSE;
    wchar_t *dest = settings_path();
    if (!dest) return FALSE;
    size_t cap = wcslen(dest) + 80;
    wchar_t *temp = malloc(cap * sizeof(wchar_t));
    if (!temp) { free(dest); return FALSE; }
    swprintf(temp, cap, L"%ls.%lu.%llu.tmp", dest, GetCurrentProcessId(),
             (unsigned long long)GetTickCount64());
    char key[8], data[160];
    if (settings->vk >= VK_F1) snprintf(key, sizeof(key), "F%u", settings->vk - VK_F1 + 1);
    else snprintf(key, sizeof(key), "%c", (char)settings->vk);
    int n = snprintf(data, sizeof(data), "{\n  \"letter\": \"%s\",\n  \"modifier\": \"%s\",\n"
        "  \"phrases\": %s,\n  \"copy_only\": %s\n}\n", key,
        modifiers[modifier_index(settings->mods)].key, settings->phrases ? "true" : "false",
        settings->copy_only ? "true" : "false");
    HANDLE h = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    BOOL ok = FALSE;
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        ok = n > 0 && n < (int)sizeof(data) &&
             WriteFile(h, data, (DWORD)n, &written, NULL) && written == (DWORD)n && FlushFileBuffers(h);
        if (!CloseHandle(h)) ok = FALSE;
        if (ok) ok = MoveFileExW(temp, dest, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!ok) DeleteFileW(temp);
    }
    free(temp); free(dest);
    return ok;
}

enum {
    KEY_LABEL = 100, MODS, KEY, APPLY, PHRASES, COPY_ONLY, MANUAL_LABEL, EDITOR,
    CONVERT, COPY_TEXT, STATUS, RECORD, REVERT, RECORD_HINT
};
static HWND panel;
static HFONT ui_font;
static Settings active;
static UINT dpi = 96;
static BOOL recording;

static int px(int logical) { return MulDiv(logical, dpi, 96); }
static HWND ctl(int id) { return GetDlgItem(panel, id); }
static void status(const wchar_t *text) { SetWindowTextW(ctl(STATUS), text); }

static void key_name(UINT vk, wchar_t text[10]) {
    if (vk >= VK_F1) swprintf(text, 10, L"F%u", vk - VK_F1 + 1);
    else { text[0] = (wchar_t)vk; text[1] = 0; }
}

static void update_apply(void);

void settings_hotkey_changed(void) {
    if (!panel) return;
    wchar_t key[10], combo[72], text[136];
    key_name(active.vk, key);
    if (active.mods)
        swprintf(combo, COUNT(combo), L"%ls + %ls", modifiers[modifier_index(active.mods)].label, key);
    else wcscpy(combo, key);
    const int state = settings_hotkey_state();
    if (state == 2) swprintf(text, COUNT(text), L"已暂停 · %ls　可从托盘恢复快捷键", combo);
    else if (!state) swprintf(text, COUNT(text), L"%ls 未启用　请选择其他组合，或重新注册", combo);
    else swprintf(text, COUNT(text), active.copy_only ? L"选中文字后按 %ls 复制简体结果" :
                  L"选中文字后按 %ls 转为简体", combo);
    SetWindowTextW(ctl(KEY_LABEL), text);
    update_apply();
}

static void populate_keys(UINT modifiers_bits, UINT selected) {
    HWND list = ctl(KEY);
    SendMessageW(list, CB_RESETCONTENT, 0, 0);
    int choice = -1;
    for (unsigned vk = '0'; vk <= VK_F11; ++vk) {
        if (!settings_hotkey_allowed(vk, modifiers_bits)) continue;
        wchar_t label[10];
        key_name(vk, label);
        LRESULT index = SendMessageW(list, CB_ADDSTRING, 0, (LPARAM)label);
        SendMessageW(list, CB_SETITEMDATA, index, vk);
        if (vk == selected || (choice < 0 && vk == VK_F8)) choice = (int)index;
    }
    SendMessageW(list, CB_SETCURSEL, choice < 0 ? 0 : choice, 0);
}

static Settings selected_settings(void) {
    Settings s = active;
    LRESULT mod = SendMessageW(ctl(MODS), CB_GETCURSEL, 0, 0);
    LRESULT key = SendMessageW(ctl(KEY), CB_GETCURSEL, 0, 0);
    if (mod >= 0 && mod < (LRESULT)COUNT(modifiers)) s.mods = modifiers[mod].mods;
    if (key >= 0) s.vk = (UINT)SendMessageW(ctl(KEY), CB_GETITEMDATA, key, 0);
    s.phrases = IsDlgButtonChecked(panel, PHRASES) == BST_CHECKED;
    s.copy_only = IsDlgButtonChecked(panel, COPY_ONLY) == BST_CHECKED;
    return s;
}

static void controls_to_active(void) {
    SendMessageW(ctl(MODS), CB_SETCURSEL, modifier_index(active.mods), 0);
    populate_keys(active.mods, active.vk);
    CheckDlgButton(panel, PHRASES, active.phrases ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(panel, COPY_ONLY, active.copy_only ? BST_CHECKED : BST_UNCHECKED);
}

static void update_apply(void) {
    Settings pending = selected_settings();
    BOOL changed = pending.vk != active.vk || pending.mods != active.mods;
    EnableWindow(ctl(APPLY), !recording && (changed || !settings_hotkey_state()));
    EnableWindow(ctl(REVERT), changed || recording);
}

static void recording_state(BOOL listening, const wchar_t *hint) {
    recording = listening;
    SetWindowTextW(ctl(RECORD), listening ? L"取消录制" : L"录制新快捷键");
    SetWindowTextW(ctl(RECORD_HINT), hint);
    update_apply();
}

static void finish_capture(UINT vk, UINT mods) {
    if (copy_or_paste(vk, mods)) {
        SetWindowTextW(ctl(RECORD_HINT), L"Ctrl+C 和 Ctrl+V 用于复制粘贴，请换一组。");
        return;
    }
    if (!settings_hotkey_allowed(vk, mods)) {
        SetWindowTextW(ctl(RECORD_HINT), vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9 ?
            L"请使用键盘顶部的 0–9，或从下拉框选择。" : L"请用 Ctrl 或 Alt 配字母、数字，或选 F1–F11。");
        return;
    }
    SendMessageW(ctl(MODS), CB_SETCURSEL, modifier_index(mods), 0);
    populate_keys(mods, vk);
    recording_state(FALSE, vk == active.vk && mods == active.mods ?
                    L"与当前设置相同。" : L"按“应用快捷键”保存这组按键。");
}

BOOL settings_capture_registered_key(UINT vk, UINT mods) {
    if (!panel || GetForegroundWindow() != panel || GetFocus() != ctl(RECORD)) return FALSE;
    // A registered combination comes to the host as WM_HOTKEY, even while
    // the record button has focus. Never convert a selection in that button.
    if (recording) finish_capture(vk, mods);
    return TRUE;
}

static void revert_shortcut(void) {
    SendMessageW(ctl(MODS), CB_SETCURSEL, modifier_index(active.mods), 0);
    populate_keys(active.mods, active.vk);
    recording_state(FALSE, L"已保留当前快捷键。");
}

static void commit(BOOL change_binding) {
    Settings s = selected_settings();
    BOOL pending_key = s.vk != active.vk || s.mods != active.mods;
    if (!change_binding) {
        s.vk = active.vk;
        s.mods = active.mods;
    }
    SettingsApplyResult applied = apply_settings(&s, change_binding);
    if (applied == SETTINGS_APPLIED) {
        active = s;
        if (change_binding) {
            SetWindowTextW(ctl(RECORD_HINT), settings_hotkey_state() == 2 ?
                           L"快捷键已保存，从托盘恢复后生效。" : L"快捷键已保存。");
            status(L"");
        }
        else if (pending_key) status(L"转换选项已保存。新快捷键需点“应用快捷键”才会生效。");
        else status(L"转换选项已保存。");
    } else {
        if (change_binding) controls_to_active();
        else {
            CheckDlgButton(panel, PHRASES, active.phrases ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(panel, COPY_ONLY, active.copy_only ? BST_CHECKED : BST_UNCHECKED);
        }
        if (change_binding) {
            SetWindowTextW(ctl(RECORD_HINT), applied == SETTINGS_KEY_UNAVAILABLE ?
                L"新快捷键无法注册，可能已被占用。已保留原设置。" : L"快捷键未保存。请检查程序目录是否可写。");
            status(L"");
        } else status(L"设置未保存。请检查程序目录是否可写。");
    }
    update_apply();
    settings_hotkey_changed();
}

static wchar_t *editor_text(void) {
    HWND editor = ctl(EDITOR);
    int length = GetWindowTextLengthW(editor);
    if (length <= 0 || length == INT_MAX) return NULL;
    wchar_t *text = malloc(((size_t)length + 1) * sizeof(wchar_t));
    if (text && !GetWindowTextW(editor, text, length + 1)) { free(text); return NULL; }
    return text;
}

static void manual_convert(void) {
    wchar_t *input = editor_text();
    if (!input) { status(L"未取得文字。"); return; }
    wchar_t *result = convert_text(input, active.phrases);
    converter_reset();
    if (!result) status(L"转换未完成，原文已保留。");
    else if (!wcscmp(input, result)) status(L"文字已经是简体。");
    else {
        HWND editor = ctl(EDITOR);
        DWORD first, last;
        SendMessageW(editor, EM_GETSEL, (WPARAM)&first, (LPARAM)&last);
        SendMessageW(editor, EM_SETSEL, 0, -1);
        SendMessageW(editor, EM_REPLACESEL, TRUE, (LPARAM)result);
        SendMessageW(editor, EM_SETSEL, first, last);
        SetFocus(editor);
        status(L"已转换。按 Ctrl+Z 可恢复原文。");
    }
    free(result); free(input);
}

static BOOL manual_copy(void) {
    if (tx_busy()) { status(L"快捷转换正在使用剪贴板，请稍后复制。"); return FALSE; }
    wchar_t *input = editor_text();
    if (!input) { status(L"没有可复制的文字。"); return FALSE; }
    size_t bytes = (wcslen(input) + 1) * sizeof(wchar_t);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);
    void *ptr = data ? GlobalLock(data) : NULL;
    if (ptr) { memcpy(ptr, input, bytes); GlobalUnlock(data); }
    free(input);
    BOOL ok = FALSE;
    if (ptr && OpenClipboard(panel)) {
        ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data) != NULL;
        CloseClipboard();
    }
    if (!ok && data) GlobalFree(data);
    if (ok) SendMessageW(ctl(EDITOR), EM_SETMODIFY, FALSE, 0);
    status(ok ? L"文字已复制。" : L"未能复制文字，请稍后重试。");
    return ok;
}

/* A full-text copy performed via the edit control's own Ctrl+C/context menu
   is also a saved copy. Only inspect data the control itself published. */
static BOOL editor_copied_all(void) {
    HWND edit = ctl(EDITOR);
    if (GetClipboardOwner() != edit || !OpenClipboard(panel)) return FALSE;
    BOOL match = FALSE;
    if (GetClipboardOwner() == edit) {
        HGLOBAL h = GetClipboardData(CF_UNICODETEXT);
        const wchar_t *data = h ? GlobalLock(h) : NULL;
        if (data) {
            wchar_t *draft = editor_text();
            if (draft) {
                size_t size = (wcslen(draft) + 1) * sizeof(*draft);
                match = size <= GlobalSize(h) && !memcmp(draft, data, size);
                free(draft);
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return match;
}

BOOL settings_can_close(void) {
    if (!panel || !GetWindowTextLengthW(ctl(EDITOR)) || !SendMessageW(ctl(EDITOR), EM_GETMODIFY, 0, 0))
        return TRUE;
    if (editor_copied_all()) return TRUE;
    int choice = MessageBoxW(panel, L"关闭后，手动区的文字会清空。要先复制全部文字吗？\n\n"
        L"选“是”复制后关闭，选“否”直接关闭，选“取消”继续编辑。", L"关闭手动草稿",
        MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    return choice == IDNO || (choice == IDYES && manual_copy());
}

static HWND control(const wchar_t *class_name, const wchar_t *text, DWORD style, DWORD ex, int id) {
    return CreateWindowExW(ex, class_name, text, WS_VISIBLE | WS_CHILD | style, 0, 0, 1, 1,
        panel, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
}

static void font_update(void) {
    HFONT next = CreateFontW(-px(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    if (!next) return;
    for (int id = KEY_LABEL; id <= RECORD_HINT; ++id) SendMessageW(ctl(id), WM_SETFONT, (WPARAM)next, TRUE);
    if (ui_font) DeleteObject(ui_font);
    ui_font = next;
}

static void move(int id, int x, int y, int w, int h) {
    MoveWindow(ctl(id), px(x), px(y), px(w), px(h), TRUE);
}

static void layout(void) {
    RECT r;
    GetClientRect(panel, &r);
    int w = MulDiv(r.right, 96, dpi), h = MulDiv(r.bottom, 96, dpi);
    int textw = w - 40, edit_height = h - 319;
    if (edit_height < 40) edit_height = 40;
    move(KEY_LABEL, 20, 14, textw, 23);
    move(RECORD, 20, 40, 126, 31);
    move(RECORD_HINT, 156, 40, w - 176, 42);
    move(MODS, 20, 87, 144, 220); move(KEY, 170, 87, 63, 220);
    move(APPLY, 239, 85, 101, 29); move(REVERT, 346, 85, 78, 29);
    move(PHRASES, 20, 131, textw, 24); move(COPY_ONLY, 20, 159, textw, 24);
    move(MANUAL_LABEL, 20, 200, textw, 22);
    move(EDITOR, 20, 229, textw, edit_height);
    move(CONVERT, 20, h - 77, 110, 30); move(COPY_TEXT, 140, h - 77, 100, 30);
    move(STATUS, 20, h - 36, textw, 28);
}

static LRESULT CALLBACK panel_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        panel = h;
        { HDC dc = GetDC(h); if (dc) { dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(h, dc); } }
        control(L"STATIC", L"选中文字后，使用这个快捷键转换", 0, 0, KEY_LABEL);
        control(L"BUTTON", L"录制新快捷键", BS_NOTIFY | WS_TABSTOP, 0, RECORD);
        control(L"STATIC", L"", SS_NOPREFIX, 0, RECORD_HINT);
        control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, MODS);
        control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, KEY);
        control(L"BUTTON", L"应用快捷键", WS_TABSTOP, 0, APPLY);
        control(L"BUTTON", L"取消更改", WS_TABSTOP, 0, REVERT);
        control(L"BUTTON", L"转换台湾地区用词（如「軟體」→「软件」）", BS_AUTOCHECKBOX | WS_TABSTOP, 0, PHRASES);
        control(L"BUTTON", L"快捷键只复制结果，保留原文（适用于只读网页）", BS_AUTOCHECKBOX | WS_TABSTOP, 0, COPY_ONLY);
        control(L"STATIC", L"手动转换（关窗后会清空这里的文字）", 0, 0, MANUAL_LABEL);
        control(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP,
                WS_EX_CLIENTEDGE, EDITOR);
        SendMessageW(ctl(EDITOR), EM_SETLIMITTEXT, INT_MAX - 1, 0);
        control(L"BUTTON", L"转为简体", WS_TABSTOP, 0, CONVERT);
        control(L"BUTTON", L"复制文字", WS_TABSTOP, 0, COPY_TEXT);
        control(L"STATIC", L"", SS_NOPREFIX, 0, STATUS);
        for (size_t i = 0; i < COUNT(modifiers); ++i)
            SendMessageW(ctl(MODS), CB_ADDSTRING, 0, (LPARAM)modifiers[i].label);
        controls_to_active();
        update_apply();
        EnableWindow(ctl(CONVERT), FALSE); EnableWindow(ctl(COPY_TEXT), FALSE);
        font_update(); layout(); settings_hotkey_changed(); SetFocus(ctl(RECORD));
        return 0;
    case WM_SIZE: layout(); return 0;
    case WM_DPICHANGED: {
        dpi = HIWORD(wp);
        RECT *r = (RECT *)lp;
        SetWindowPos(h, NULL, r->left,r->top,r->right-r->left,r->bottom-r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        font_update(); layout();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *s = (MINMAXINFO *)lp;
        s->ptMinTrackSize.x = px(460); s->ptMinTrackSize.y = px(459);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), action = HIWORD(wp);
        if (id == RECORD && action == BN_CLICKED) {
            if (recording) recording_state(FALSE, L"已取消录制。");
            else {
                SetFocus(ctl(RECORD));
                recording_state(TRUE, L"按下新快捷键，Esc 取消。没反应时可用下拉框。");
            }
        } else if (id == RECORD && action == BN_KILLFOCUS && recording)
            recording_state(FALSE, L"已取消录制。");
        else if (id == REVERT && action == BN_CLICKED) revert_shortcut();
        else if (id == MODS && action == CBN_SELCHANGE) {
            Settings pending = selected_settings();
            populate_keys(pending.mods, pending.vk);
            update_apply();
        } else if (id == KEY && action == CBN_SELCHANGE) update_apply();
        else if (id == APPLY && action == BN_CLICKED) commit(TRUE);
        else if ((id == PHRASES || id == COPY_ONLY) && action == BN_CLICKED) commit(FALSE);
        else if (id == EDITOR && action == EN_CHANGE) {
            BOOL has_text = GetWindowTextLengthW(ctl(EDITOR)) > 0;
            EnableWindow(ctl(CONVERT), has_text); EnableWindow(ctl(COPY_TEXT), has_text);
        } else if (id == CONVERT && action == BN_CLICKED) manual_convert();
        else if (id == COPY_TEXT && action == BN_CLICKED) manual_copy();
        else if (id == IDCANCEL) {
            if (recording) recording_state(FALSE, L"已取消录制。");
            else if (IsWindowEnabled(ctl(REVERT))) revert_shortcut();
            else SendMessageW(h, WM_CLOSE, 0, 0);
        }
        if ((id == MODS || id == KEY) && action == CBN_SELCHANGE) {
            Settings staged = selected_settings();
            SetWindowTextW(ctl(RECORD_HINT), staged.vk != active.vk || staged.mods != active.mods ?
                   L"新快捷键需点“应用快捷键”才会生效。" : L"");
        }
        return 0;
    }
    case WM_CLOSE: if (settings_can_close()) DestroyWindow(h); return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && recording) recording_state(FALSE, L"已取消录制。");
        break;
    case WM_NCDESTROY:
        panel = NULL;
        recording = FALSE;
        if (ui_font) { DeleteObject(ui_font); ui_font = NULL; }
        break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void show_settings(HWND host, Settings *settings) {
    if (panel) {
        ShowWindow(panel, IsIconic(panel) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(panel);
        return;
    }
    WNDCLASSW cls = {0};
    cls.hInstance = GetModuleHandleW(NULL); cls.lpfnWndProc = panel_proc;
    cls.lpszClassName = L"HanJian.Native.Settings";
    cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
    cls.hIcon = LoadIconW(cls.hInstance, MAKEINTRESOURCEW(1));
    cls.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
    active = *settings;
    HWND h = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT, cls.lpszClassName,
        L"简键设置", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        px(555), px(584), host, NULL, cls.hInstance, NULL);
    if (h) { ShowWindow(h, SW_SHOW); SetForegroundWindow(h); }
}

BOOL settings_dialog_message(MSG *message) {
    if (!panel || (message->hwnd != panel && !IsChild(panel, message->hwnd))) return FALSE;
    if (recording && message->hwnd == ctl(RECORD) &&
        (message->message == WM_KEYDOWN || message->message == WM_SYSKEYDOWN)) {
        UINT vk = (UINT)message->wParam;
        if (vk == VK_TAB) {
            recording_state(FALSE, L"已取消录制。");
            return IsDialogMessageW(panel, message);
        }
        if (vk == VK_ESCAPE) { recording_state(FALSE, L"已取消录制。"); return TRUE; }
        if ((message->lParam & (1L << 30)) || vk == VK_CONTROL || vk == VK_MENU || vk == VK_SHIFT ||
            (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_LWIN || vk == VK_RWIN) return TRUE;
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) < 0) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) < 0) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) < 0) mods |= MOD_SHIFT;
        if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) mods |= MOD_WIN;
        finish_capture(vk, mods);
        return TRUE;
    }
    if (message->hwnd == ctl(EDITOR) && message->message == WM_KEYDOWN &&
        (GetKeyState(VK_CONTROL) & 0x8000) && message->wParam == 'A') {
        SendMessageW(ctl(EDITOR), EM_SETSEL, 0, -1);
        return TRUE;
    }
    return IsDialogMessageW(panel, message);
}
