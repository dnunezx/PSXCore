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
typedef struct {
    unsigned page,stride,format,u,v,width,height;
    int left,top,span_x,span_y,original_span_x,original_span_y;
} NpDisplayPositionPicture;
void np_display_capture_position(void);
int np_display_position_picture(int x,int y,NpDisplayPositionPicture *picture);
enum { NP_POSITION_VIEW_WIDTH=640, NP_POSITION_VIEW_HEIGHT=448 };
int np_menu_position_draw(const NpDisplayPositionPicture *picture);

#endif
