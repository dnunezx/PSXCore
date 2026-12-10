#ifndef NP_IGR_DISPLAY_H
#define NP_IGR_DISPLAY_H
#include "psxcore_display.h"

extern NpDisplayProfile np_display_profile;
#define np_display_settings (np_display_profile.settings)
extern unsigned np_display_profile_state;
int np_display_save(void);
int np_display_save_library(unsigned preset);
int np_display_use_library(void);
int np_display_position_available(void);
int np_display_width_available(int adjustment);
int np_display_trim_available(void);
int np_display_scanlines_available(void);
int np_display_scanlines_active(void);
void np_display_apply(void);
void np_display_prepare_scanlines(void);
void np_display_publish_mode(uint64_t pmode);
void np_display_publish_buffer(uint64_t buffer);

#endif
