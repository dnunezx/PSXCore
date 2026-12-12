#ifndef NP_IGR_MENU_GIF_H
#define NP_IGR_MENU_GIF_H

#include <stdint.h>

/* Append to the pinned POPS menu submitter's active packed A+D packet. */
enum { GIF_CURSOR=0x7000330c, GIF_START=0x70003310, GIF_TAG=0x70003320 };
#define MENU_GIF_WORD(p) (*(volatile uint32_t *)(uintptr_t)(p))
#define MENU_GIF_LONG(p) (*(volatile uint64_t *)(uintptr_t)(p))
#define MENU_GIF_AD UINT64_C(0x1000000000008000)

static inline int np_menu_gif_room(unsigned bytes) {
    const uint32_t start=MENU_GIF_WORD(GIF_START),cursor=MENU_GIF_WORD(GIF_CURSOR),tag=MENU_GIF_WORD(GIF_TAG);
    return (start==0x700010f0 || start==0x700020f0) && !(cursor&15u) &&
        tag>=start && tag<cursor && !(tag&15u) && cursor-start<=3584u-bytes &&
        MENU_GIF_LONG(tag)==MENU_GIF_AD && MENU_GIF_LONG(tag+8)==14;
}

static inline void np_menu_gif_push(uint64_t data,uint64_t reg) {
    const uint32_t cursor=MENU_GIF_WORD(GIF_CURSOR);
    MENU_GIF_LONG(cursor)=data;
    MENU_GIF_LONG(cursor+8)=reg;
    MENU_GIF_WORD(GIF_CURSOR)=cursor+16;
}

static inline int np_menu_gif_reserve(unsigned bytes) {
    if(np_menu_gif_room(bytes))return 1;
    if(!np_menu_gif_room(0))return 0;
    ((void (*)(void))(uintptr_t)0x21b680)();
    return np_menu_gif_room(bytes);
}

static inline uint32_t np_menu_gif_xy(unsigned x,unsigned y) {
    return (0x4000u+(x<<4)) | ((0x4000u+(y<<4))<<16);
}

static inline float np_menu_y_scale(void) {
    return *(const volatile float *)(uintptr_t)0x85a98c;
}

static inline int np_menu_raster_y(int y,float scale) {
    return (int)((float)y*scale+0.5f);
}

#endif
