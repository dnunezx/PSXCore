#include "../state_probe.h"
#include "psxcore_file.h"

/* The final two GS pages sit above the 192x304 display scanline plane in
 * POPS's reserved 256 KiB. A 128x64 PSMCT16 atlas fits in those pages. */
enum {
    ATLAS_BASE=0x3fc0, ATLAS_WIDTH=128, ATLAS_HEIGHT=64,
    MINI_WIDTH=32, MINI_HEIGHT=20,
    GIF_CURSOR=0x7000330c, GIF_START=0x70003310, GIF_TAG=0x70003320
};
_Static_assert(ATLAS_BASE*256+ATLAS_WIDTH*ATLAS_HEIGHT*2==4*1024*1024,
    "menu thumbnails must fit in the reserved GS pages");
#define WORD(p) (*(volatile uint32_t *)(uintptr_t)(p))
#define LONG(p) (*(volatile uint64_t *)(uintptr_t)(p))
#define AD_TAG UINT64_C(0x1000000000008000)

static const NpStateSlotPreview *uploaded;
static unsigned focused;

static int gif_room(unsigned bytes) {
    const uint32_t start=WORD(GIF_START),cursor=WORD(GIF_CURSOR),tag=WORD(GIF_TAG);
    return (start==0x700010f0 || start==0x700020f0) && !(cursor&15u) &&
        tag>=start && tag<cursor && !(tag&15u) && cursor-start<=3584u-bytes &&
        LONG(tag)==AD_TAG && LONG(tag+8)==14;
}

static void gif_push(uint64_t data,uint64_t reg) {
    const uint32_t cursor=WORD(GIF_CURSOR);
    LONG(cursor)=data;
    LONG(cursor+8)=reg;
    WORD(GIF_CURSOR)=cursor+16;
}

static void gif_submit(void) {
    ((void (*)(void))(uintptr_t)0x21b680)();
}

static uint16_t atlas_pixel(const NpStateSlotPreview *slots,unsigned selection,unsigned x,unsigned y) {
    if(x<64) {
        if(y<48 && slots[selection].status==NP_SLOT_READY)return slots[selection].pixels[y*64+x];
    } else {
        const unsigned slot=(y/MINI_HEIGHT)*2+(x-64)/MINI_WIDTH;
        if(slot<NP_FILE_STATE_SLOTS && slots[slot].status==NP_SLOT_READY)
            return slots[slot].pixels[((y%MINI_HEIGHT)*48/MINI_HEIGHT)*64+(x%MINI_WIDTH)*2];
    }
    return 0x8000u;
}

void np_menu_preview_invalidate(void) {uploaded=0;}

int np_menu_preview_prepare(const NpStateSlotPreview *slots,unsigned selection) {
    if(uploaded==slots && focused==selection)return 1;
    const unsigned width=uploaded==slots?64u:ATLAS_WIDTH;
    const unsigned height=width==64?48u:ATLAS_HEIGHT;
    const unsigned rows=8;
    for(unsigned y=0;y<height;y+=rows) {
        const unsigned bytes=width*rows*2;
        if(!gif_room(7*16+bytes)) {
            if(!gif_room(0))return 0;
            gif_submit();
            if(!gif_room(7*16+bytes))return 0;
        }
        const uint64_t target=ATLAS_BASE | UINT64_C(2)<<16 | UINT64_C(2)<<24;
        gif_push(target<<32,0x50);
        gif_push((uint64_t)y<<48,0x51);
        gif_push(width | (uint64_t)rows<<32,0x52);
        gif_push(0,0x53);
        const uint32_t tag=WORD(GIF_TAG);
        LONG(tag)=AD_TAG+(WORD(GIF_CURSOR)-tag)/16-1;
        gif_push(UINT64_C(0x0800000000008000) | bytes/16,0);
        for(unsigned row=y;row<y+rows;++row) {
            for(unsigned x=0;x<width;x+=8) {
                uint64_t lo=0,hi=0;
                for(unsigned i=0;i<4;++i) {
                    lo|=(uint64_t)atlas_pixel(slots,selection,x+i,row)<<(i*16);
                    hi|=(uint64_t)atlas_pixel(slots,selection,x+4+i,row)<<(i*16);
                }
                gif_push(lo,hi);
            }
        }
        WORD(GIF_TAG)=WORD(GIF_CURSOR);
        gif_push(AD_TAG,14);
    }
    gif_push(0,0x3f); /* TEXFLUSH before sampling the updated atlas. */
    uploaded=slots;
    focused=selection;
    return 1;
}

static uint32_t menu_xy(unsigned x,unsigned y) {
    const float scale=*(const volatile float *)(uintptr_t)0x85a98c;
    return (0x4000u+(x<<4)) | ((0x4000u+((unsigned)((float)y*scale+0.5f)<<4))<<16);
}

void np_menu_preview_draw(unsigned slot,unsigned x,unsigned y,unsigned width,unsigned height,int large) {
    if(!gif_room(9*16)) {
        if(!gif_room(0))return;
        gif_submit();
        if(!gif_room(9*16))return;
    }
    const uint64_t texture=ATLAS_BASE | UINT64_C(2)<<14 | UINT64_C(2)<<20 |
        UINT64_C(7)<<26 | UINT64_C(6)<<30 | UINT64_C(1)<<35;
    const unsigned u=large?0:64+(slot%2)*MINI_WIDTH,v=large?0:(slot/2)*MINI_HEIGHT;
    const unsigned end_u=u+(large?64:MINI_WIDTH),end_v=v+(large?48:MINI_HEIGHT);
    gif_push(texture,0x07); /* TEX0_2 */
    gif_push(0,0x15); /* TEX1_2, nearest */
    gif_push(0,0x09); /* CLAMP_2 */
    gif_push(0x316,0x00); /* textured, fixed UV, context 2 sprite */
    gif_push(0x80808080u,0x01);
    gif_push((u<<4)|(v<<20),0x03);
    gif_push(menu_xy(x,y),0x05);
    gif_push((end_u<<4)|(end_v<<20),0x03);
    gif_push(menu_xy(x+width,y+height),0x05);
}
