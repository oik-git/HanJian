#pragma once
#ifdef HJ_PROFILE
void hj_profile_start(void);
void hj_profile_trace(const char *stage);
void hj_profile_finish(void);
#define HJ_TRACE(stage) hj_profile_trace(stage)
#else
#define hj_profile_start() ((void)0)
#define HJ_TRACE(stage) ((void)0)
#define hj_profile_finish() ((void)0)
#endif
