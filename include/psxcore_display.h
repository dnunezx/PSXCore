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
enum { NP_TRIM_LEFT, NP_TRIM_RIGHT, NP_TRIM_TOP, NP_TRIM_BOTTOM, NP_TRIM_COUNT };

typedef struct {
    int32_t x,y;
    uint32_t smoothing;
    uint32_t reserved_scanlines; /* Retains the layout of older profile records. */
    int32_t width;
    uint8_t trim[NP_TRIM_COUNT];
} NpDisplaySettings;
_Static_assert(sizeof(NpDisplaySettings)==24,"display settings ABI");

typedef struct {
    NpDisplaySettings settings;
    uint32_t library_smoothing;
} NpDisplayProfile;
_Static_assert(sizeof(NpDisplayProfile)==28,"display load ABI");

static inline int np_display_settings_valid(const NpDisplaySettings *settings) {
    return settings->x>=-NP_DISPLAY_X_LIMIT && settings->x<=NP_DISPLAY_X_LIMIT &&
        settings->y>=-NP_DISPLAY_Y_LIMIT && settings->y<=NP_DISPLAY_Y_LIMIT &&
        settings->smoothing<=1 && !settings->reserved_scanlines &&
        settings->width>=-NP_DISPLAY_WIDTH_LIMIT && settings->width<=NP_DISPLAY_WIDTH_LIMIT &&
        settings->trim[NP_TRIM_LEFT]<=NP_DISPLAY_TRIM_LIMIT &&
        settings->trim[NP_TRIM_RIGHT]<=NP_DISPLAY_TRIM_LIMIT &&
        settings->trim[NP_TRIM_TOP]<=NP_DISPLAY_TRIM_LIMIT &&
        settings->trim[NP_TRIM_BOTTOM]<=NP_DISPLAY_TRIM_LIMIT;
}

#endif
