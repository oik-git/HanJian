#include "engine.h"
#include <stdlib.h>

#if defined(_WIN32)
#define TEST_EXPORT __declspec(dllexport)
#else
#define TEST_EXPORT __attribute__((visibility("default")))
#endif

TEST_EXPORT uint16_t *engine_test_run(const uint16_t *text, int phrases, const char *path) {
    return hj_convert(text, phrases, path);
}

TEST_EXPORT size_t engine_test_length(const uint16_t *text) {
    size_t units=0;
    while (text[units]) ++units;
    return units;
}

TEST_EXPORT void engine_test_release(uint16_t *result) {
    free(result);
}
