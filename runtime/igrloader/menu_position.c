#include "display.h"
#include "menu_gif.h"

int np_menu_position_draw(const NpDisplayPositionPicture *picture,int x,int y,int width,int height) {
    if(!np_menu_gif_reserve(10*16))return 0;
    const int left=x+picture->left*width/picture->original_span_x;
    const int top=y+picture->top*height/picture->original_span_y;
    const int right=left+picture->span_x*width/picture->original_span_x;
    const int bottom=top+picture->span_y*height/picture->original_span_y;
    const unsigned u=picture->u,v=picture->v;
    const unsigned end_u=u+picture->width,end_v=v+picture->height;
    const uint64_t texture=picture->page*32u | (uint64_t)picture->stride<<14 |
        (uint64_t)picture->format<<20 | UINT64_C(10)<<26 | UINT64_C(9)<<30 | UINT64_C(1)<<35;
    const uint64_t clamp=UINT64_C(10) | (uint64_t)u<<4 | (uint64_t)(end_u-1)<<14 |
        (uint64_t)v<<24 | (uint64_t)(end_v-1)<<34;
    const float scale=np_menu_y_scale();
    np_menu_gif_push(0,0x3f); /* Read the completed game surface as a texture. */
    np_menu_gif_push(texture,0x07); /* TEX0_2 */
    np_menu_gif_push(0x60,0x15); /* TEX1_2, linear */
    np_menu_gif_push(clamp,0x09); /* CLAMP_2 */
    np_menu_gif_push(0x316,0x00);
    np_menu_gif_push(0x80808080u,0x01);
    np_menu_gif_push((u<<4)|(v<<20),0x03);
    np_menu_gif_push(np_menu_gif_xy(left,np_menu_raster_y(top,scale)),0x05);
    np_menu_gif_push(((end_u*16-1)&0x3fffu)|((end_v*16-1)<<16),0x03);
    np_menu_gif_push(np_menu_gif_xy(right,np_menu_raster_y(bottom,scale)),0x05);
    return 1;
}
