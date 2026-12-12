#include "display.h"
#include "menu_gif.h"

int np_menu_position_draw(const NpDisplayPositionPicture *picture) {
    if(!np_menu_gif_reserve(14*16))return 0;
    /* POPS lays out its menu inside the scanout's safe area. Draw the game
     * across the scanout itself and keep the pop-up in that safe area. */
    const int menu_height=np_menu_raster_y(NP_POSITION_VIEW_HEIGHT,np_menu_y_scale());
    const int scanout_height=(int)((MENU_GIF_LONG(0x70003290)>>44)&2047u)+1;
    const int height=scanout_height>=menu_height && scanout_height<=576?scanout_height:menu_height;
    const int origin_y=(menu_height-height)/2;
    const int left=picture->left*NP_POSITION_VIEW_WIDTH/picture->original_span_x;
    const int right=(picture->left+picture->span_x)*NP_POSITION_VIEW_WIDTH/picture->original_span_x;
    const int top=origin_y+picture->top*height/picture->original_span_y;
    const int bottom=origin_y+(picture->top+picture->span_y)*height/picture->original_span_y;
    const unsigned u=picture->u,v=picture->v;
    const unsigned end_u=u+picture->width,end_v=v+picture->height;
    const uint64_t texture=picture->page*32u | (uint64_t)picture->stride<<14 |
        (uint64_t)picture->format<<20 | UINT64_C(10)<<26 | UINT64_C(9)<<30 | UINT64_C(1)<<35;
    const uint64_t clamp=UINT64_C(10) | (uint64_t)u<<4 | (uint64_t)(end_u-1)<<14 |
        (uint64_t)v<<24 | (uint64_t)(end_v-1)<<34;
    /* The translated picture exposes black at the edges of the scanout. */
    np_menu_gif_push(0x246,0x00);
    np_menu_gif_push(0x80000000u,0x01);
    np_menu_gif_push(np_menu_gif_xy(0,origin_y),0x05);
    np_menu_gif_push(np_menu_gif_xy(NP_POSITION_VIEW_WIDTH,origin_y+height),0x05);
    np_menu_gif_push(0,0x3f); /* Read the completed game surface as a texture. */
    np_menu_gif_push(texture,0x07); /* TEX0_2 */
    np_menu_gif_push(0,0x15); /* TEX1_2, nearest to match GS scanout sampling */
    np_menu_gif_push(clamp,0x09); /* CLAMP_2 */
    np_menu_gif_push(0x316,0x00);
    np_menu_gif_push(0x80808080u,0x01);
    np_menu_gif_push((u<<4)|(v<<20),0x03);
    np_menu_gif_push(np_menu_gif_xy(left,top),0x05);
    np_menu_gif_push(((end_u*16-1)&0x3fffu)|((end_v*16-1)<<16),0x03);
    np_menu_gif_push(np_menu_gif_xy(right,bottom),0x05);
    return 1;
}
