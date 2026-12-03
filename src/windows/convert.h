#ifndef HANJIAN_CONVERT_H
#define HANJIAN_CONVERT_H
#include <windows.h>
#include <wchar.h>

/* The caller owns the malloc-allocated result. NULL means conversion failed. */
wchar_t *convert_text(const wchar_t *text, BOOL phrases);
void converter_reset(void);
#endif
