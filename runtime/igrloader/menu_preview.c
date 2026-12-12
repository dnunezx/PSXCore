#include "../state_probe.h"
#include "psxcore_file.h"
#include "menu_gif.h"

/* The final two GS pages sit above the 192x304 display scanline plane in
 * POPS's reserved 256 KiB. A 128x64 PSMCT16 atlas fits in those pages. */
enum {
    ATLAS_BASE=0x3fc0, ATLAS_WIDTH=128, ATLAS_HEIGHT=64,
    MINI_WIDTH=32, MINI_HEIGHT=20
};
_Static_assert(ATLAS_BASE*256+ATLAS_WIDTH*ATLAS_HEIGHT*2==4*1024*1024,
    "menu thumbnails must fit in the reserved GS pages");
static const NpStateSlotPreview *uploaded;
static unsigned focused;
static int filtered;

static uint16_t preview_pixel(const NpStateSlotPreview *slot,unsigned x,unsigned y,unsigned height,int interlaced) {
    const unsigned source=y*NP_STATE_PREVIEW_HEIGHT/height;
    const uint16_t center=slot->pixels[source*NP_STATE_PREVIEW_WIDTH+x];
    if(!interlaced)return center;
    const unsigned above=(y?y-1:y)*NP_STATE_PREVIEW_HEIGHT/height;
    const unsigned below=(y+1<height?y+1:y)*NP_STATE_PREVIEW_HEIGHT/height;
    const uint16_t a=slot->pixels[above*NP_STATE_PREVIEW_WIDTH+x];
    const uint16_t b=slot->pixels[below*NP_STATE_PREVIEW_WIDTH+x];
    unsigned color=0x8000u;
    for(unsigned shift=0;shift<15;shift+=5) {
        const unsigned sum=((a>>shift)&31u)+2*((center>>shift)&31u)+((b>>shift)&31u);
        color|=((sum+2)>>2)<<shift;
    }
    return (uint16_t)color;
}

static uint16_t atlas_pixel(const NpStateSlotPreview *slots,unsigned selection,unsigned x,unsigned y,int interlaced) {
    if(x<64) {
        if(y<48 && slots[selection].status==NP_SLOT_READY)
            return preview_pixel(&slots[selection],x,y,NP_STATE_PREVIEW_HEIGHT,interlaced);
    } else {
        const unsigned slot=(y/MINI_HEIGHT)*2+(x-64)/MINI_WIDTH;
        if(slot<NP_FILE_STATE_SLOTS && slots[slot].status==NP_SLOT_READY)
            return preview_pixel(&slots[slot],(x%MINI_WIDTH)*2,y%MINI_HEIGHT,MINI_HEIGHT,interlaced);
    }
    return 0x8000u;
}

void np_menu_preview_invalidate(void) {uploaded=0;}

int np_menu_preview_prepare(const NpStateSlotPreview *slots,unsigned selection,int interlaced) {
    const int cached=uploaded==slots && filtered==interlaced;
    if(cached && focused==selection)return 1;
    const unsigned width=cached?64u:ATLAS_WIDTH;
    const unsigned height=width==64?48u:ATLAS_HEIGHT;
    const unsigned rows=8;
    for(unsigned y=0;y<height;y+=rows) {
        const unsigned bytes=width*rows*2;
        if(!np_menu_gif_reserve(7*16+bytes))return 0;
        const uint64_t target=ATLAS_BASE | UINT64_C(2)<<16 | UINT64_C(2)<<24;
        np_menu_gif_push(target<<32,0x50);
        np_menu_gif_push((uint64_t)y<<48,0x51);
        np_menu_gif_push(width | (uint64_t)rows<<32,0x52);
        np_menu_gif_push(0,0x53);
        const uint32_t tag=MENU_GIF_WORD(GIF_TAG);
        MENU_GIF_LONG(tag)=MENU_GIF_AD+(MENU_GIF_WORD(GIF_CURSOR)-tag)/16-1;
        np_menu_gif_push(UINT64_C(0x0800000000008000) | bytes/16,0);
        for(unsigned row=y;row<y+rows;++row) {
            for(unsigned x=0;x<width;x+=8) {
                uint64_t lo=0,hi=0;
                for(unsigned i=0;i<4;++i) {
                    lo|=(uint64_t)atlas_pixel(slots,selection,x+i,row,interlaced)<<(i*16);
                    hi|=(uint64_t)atlas_pixel(slots,selection,x+4+i,row,interlaced)<<(i*16);
                }
                np_menu_gif_push(lo,hi);
            }
        }
        MENU_GIF_WORD(GIF_TAG)=MENU_GIF_WORD(GIF_CURSOR);
        np_menu_gif_push(MENU_GIF_AD,14);
    }
    np_menu_gif_push(0,0x3f); /* TEXFLUSH before sampling the updated atlas. */
    uploaded=slots;
    focused=selection;
    filtered=interlaced;
    return 1;
}

void np_menu_preview_draw(unsigned slot,unsigned x,unsigned y,unsigned width,unsigned height,int large,int interlaced) {
    if(!np_menu_gif_reserve(9*16))return;
    const uint64_t texture=ATLAS_BASE | UINT64_C(2)<<14 | UINT64_C(2)<<20 |
        UINT64_C(7)<<26 | UINT64_C(6)<<30 | UINT64_C(1)<<35;
    const unsigned u=large?0:64+(slot%2)*MINI_WIDTH,v=large?0:(slot/2)*MINI_HEIGHT;
    const unsigned end_u=u+(large?64:MINI_WIDTH),end_v=v+(large?48:MINI_HEIGHT);
    const uint64_t clamp=interlaced?(UINT64_C(10) | (uint64_t)u<<4 | (uint64_t)(end_u-1)<<14 |
        (uint64_t)v<<24 | (uint64_t)(end_v-1)<<34):0;
    const float scale=np_menu_y_scale();
    const unsigned first=np_menu_raster_y(y,scale),last=np_menu_raster_y(y+height,scale);
    np_menu_gif_push(texture,0x07); /* TEX0_2 */
    np_menu_gif_push(interlaced?0x60:0,0x15); /* TEX1_2 */
    np_menu_gif_push(clamp,0x09); /* CLAMP_2, confined to this thumbnail */
    np_menu_gif_push(0x316,0x00); /* textured, fixed UV, context 2 sprite */
    np_menu_gif_push(0x80808080u,0x01);
    np_menu_gif_push((u<<4)|(v<<20),0x03);
    np_menu_gif_push(np_menu_gif_xy(x,interlaced?(first+1)&~1u:first),0x05);
    np_menu_gif_push((end_u<<4)|(end_v<<20),0x03);
    np_menu_gif_push(np_menu_gif_xy(x+width,interlaced?(last+1)&~1u:last),0x05);
}
