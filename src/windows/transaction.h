#ifndef HANJIAN_TRANSACTION_H
#define HANJIAN_TRANSACTION_H
#include <windows.h>
#define HANJIAN_TX_TIMER 700
void tx_start(HWND host, UINT vk, BOOL phrases, BOOL copy_only);
void tx_tick(HWND host);
void tx_cancel_pending(void);
BOOL tx_busy(void);
BOOL tx_waiting_for_paste(void);
BOOL tx_can_abandon(void);
void tx_abandon(void);
void tx_continue(void);
void tx_render_format(UINT format);
BOOL tx_render_all(HWND host);
void tx_clipboard_lost(void);
#endif
