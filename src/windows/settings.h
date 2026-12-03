#pragma once
#include <windows.h>

typedef struct {
    UINT vk, mods;
    BOOL phrases, copy_only;
} Settings;

BOOL load_settings(Settings *settings);
BOOL save_settings(const Settings *settings);
BOOL settings_hotkey_allowed(UINT vk, UINT mods);
BOOL settings_reserved_fallback(void);
/* The host registers the requested binding only for an explicit Apply. */
typedef enum { SETTINGS_APPLIED, SETTINGS_KEY_UNAVAILABLE, SETTINGS_WRITE_FAILED } SettingsApplyResult;
SettingsApplyResult apply_settings(const Settings *settings, BOOL apply_hotkey);
void show_settings(HWND host, Settings *settings);
BOOL settings_dialog_message(MSG *message);
BOOL settings_capture_registered_key(UINT vk, UINT mods);
/* Host supplies 1 for an active binding, 2 for paused, 0 for unavailable. */
int settings_hotkey_state(void);
void settings_hotkey_changed(void);
BOOL settings_can_close(void);
