#ifndef NP_DISPLAY_PROFILE_H
#define NP_DISPLAY_PROFILE_H
#include <stdint.h>

#define NP_DISPLAY_X_LIMIT 24
#define NP_DISPLAY_Y_LIMIT 16
#define NP_DISPLAY_WIDTH_LIMIT 1
/* Display RPC commands have their own range alongside the file bridge commands. */
#define NP_FILE_CTL_DISPLAY_LOAD UINT32_C(0x50584401)
#define NP_FILE_CTL_DISPLAY_SAVE UINT32_C(0x50584402)
#define NP_DISPLAY_PROFILE_DEVICE "pfs1:"

/* Display load returns either a ready empty profile or restored settings. */
enum { NP_DISPLAY_UNAVAILABLE, NP_DISPLAY_READY, NP_DISPLAY_RESTORED };
enum { NP_SCANLINES_OFF, NP_SCANLINES_LIGHT, NP_SCANLINES_MEDIUM, NP_SCANLINES_STRONG, NP_SCANLINES_BEAM };

typedef struct {
    int32_t x,y;
    uint32_t smoothing,scanlines;
    int32_t width;
} NpDisplaySettings;
_Static_assert(sizeof(NpDisplaySettings)==20,"display settings ABI");

static inline int np_display_settings_valid(const NpDisplaySettings *settings) {
    return settings->x>=-NP_DISPLAY_X_LIMIT && settings->x<=NP_DISPLAY_X_LIMIT &&
        settings->y>=-NP_DISPLAY_Y_LIMIT && settings->y<=NP_DISPLAY_Y_LIMIT &&
        settings->smoothing<=1 && settings->scanlines<=NP_SCANLINES_BEAM &&
        settings->width>=-NP_DISPLAY_WIDTH_LIMIT && settings->width<=NP_DISPLAY_WIDTH_LIMIT;
}

#endif
