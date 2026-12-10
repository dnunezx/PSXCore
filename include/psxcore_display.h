#ifndef NP_DISPLAY_PROFILE_H
#define NP_DISPLAY_PROFILE_H
#include <stdint.h>

#define NP_DISPLAY_X_LIMIT 24
#define NP_DISPLAY_Y_LIMIT 16
#define NP_DISPLAY_WIDTH_LIMIT 1
#define NP_DISPLAY_TRIM_LIMIT 16
/* Display RPC commands have their own range alongside the file bridge commands. */
#define NP_FILE_CTL_DISPLAY_LOAD UINT32_C(0x50584401)
#define NP_FILE_CTL_DISPLAY_SAVE UINT32_C(0x50584402)
#define NP_FILE_CTL_DISPLAY_SAVE_LIBRARY UINT32_C(0x50584403)
#define NP_FILE_CTL_DISPLAY_USE_LIBRARY UINT32_C(0x50584404)
#define NP_DISPLAY_PROFILE_DEVICE "pfs1:"

/* Display load returns either a ready empty profile or restored settings. */
enum { NP_DISPLAY_UNAVAILABLE, NP_DISPLAY_READY, NP_DISPLAY_RESTORED };
enum { NP_SCANLINES_OFF, NP_SCANLINES_LIGHT, NP_SCANLINES_MEDIUM, NP_SCANLINES_STRONG, NP_SCANLINES_BEAM };
enum { NP_DISPLAY_SHARP, NP_DISPLAY_SMOOTH, NP_DISPLAY_CRT, NP_DISPLAY_CUSTOM };
enum { NP_TRIM_LEFT, NP_TRIM_RIGHT, NP_TRIM_TOP, NP_TRIM_BOTTOM, NP_TRIM_COUNT };

typedef struct {
    int32_t x,y;
    uint32_t smoothing,scanlines;
    int32_t width;
    uint8_t trim[NP_TRIM_COUNT];
} NpDisplaySettings;
_Static_assert(sizeof(NpDisplaySettings)==24,"display settings ABI");

typedef struct {
    NpDisplaySettings settings;
    uint32_t library_preset;
} NpDisplayProfile;
_Static_assert(sizeof(NpDisplayProfile)==28,"display load ABI");

static inline void np_display_set_preset(NpDisplaySettings *settings,unsigned preset) {
    settings->smoothing=preset==NP_DISPLAY_SMOOTH;
    settings->scanlines=preset==NP_DISPLAY_CRT?NP_SCANLINES_BEAM:NP_SCANLINES_OFF;
}

static inline unsigned np_display_get_preset(const NpDisplaySettings *settings) {
    if(settings->scanlines==NP_SCANLINES_OFF)
        return settings->smoothing?NP_DISPLAY_SMOOTH:NP_DISPLAY_SHARP;
    if(settings->scanlines==NP_SCANLINES_BEAM && !settings->smoothing)return NP_DISPLAY_CRT;
    return NP_DISPLAY_CUSTOM;
}

static inline int np_display_settings_valid(const NpDisplaySettings *settings) {
    return settings->x>=-NP_DISPLAY_X_LIMIT && settings->x<=NP_DISPLAY_X_LIMIT &&
        settings->y>=-NP_DISPLAY_Y_LIMIT && settings->y<=NP_DISPLAY_Y_LIMIT &&
        settings->smoothing<=1 && settings->scanlines<=NP_SCANLINES_BEAM &&
        settings->width>=-NP_DISPLAY_WIDTH_LIMIT && settings->width<=NP_DISPLAY_WIDTH_LIMIT &&
        settings->trim[NP_TRIM_LEFT]<=NP_DISPLAY_TRIM_LIMIT &&
        settings->trim[NP_TRIM_RIGHT]<=NP_DISPLAY_TRIM_LIMIT &&
        settings->trim[NP_TRIM_TOP]<=NP_DISPLAY_TRIM_LIMIT &&
        settings->trim[NP_TRIM_BOTTOM]<=NP_DISPLAY_TRIM_LIMIT;
}

#endif
