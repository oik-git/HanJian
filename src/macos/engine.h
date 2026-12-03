#ifndef HJ_ENGINE_H
#define HJ_ENGINE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Input/output are NUL-terminated UTF-16. The path names a HJDICT01 file in
   the bundle and is UTF-8. Caller owns the result and releases it with free().
   Returns NULL on invalid input, missing/invalid dictionary, or allocation failure. */
uint16_t *hj_convert(const uint16_t *text, int phrases, const char *dictionary_path);

#ifdef __cplusplus
}
#endif
#endif
