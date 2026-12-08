/* Output position, native texture filtering and GS scanout effects for
 * the pinned POPS runtime. */
#include "display.h"
#include <stddef.h>

enum {
    NATIVE_SMODE2=0x70003280,
    NATIVE_BUFFER=0x70003288,
    NATIVE_DISPLAY=0x70003290,
    NATIVE_CRT_MODE=0x2fefd4,
    NATIVE_TEXTURE_OPTIONS=0x70003390,
    NATIVE_TEXTURE_FILTER=0x700033c0,
    NATIVE_TEXTURE_OVERRIDE=0x700033c8,
    GS_PMODE=0x12000000,
    GS_DISPFB1=0x12000070,
    GS_DISPLAY1=0x12000080,
    GS_DISPFB2=0x12000090,
    GS_DISPLAY2=0x120000a0,
    GS_BITBLTBUF=0x50,
    GS_TRXPOS=0x51,
    GS_TRXREG=0x52,
    GS_TRXDIR=0x53,
    /* The installer reserves four 64 KiB texture slots at TBP 0x3c00. */
    SCANLINE_PAGE=0x1e0,
    SCANLINE_WIDTH=192,
    SCANLINE_HEIGHT=304,
    BEAM_ALPHA=32
};
_Static_assert(SCANLINE_PAGE*8192+
    (SCANLINE_WIDTH/64)*((SCANLINE_HEIGHT+31)/32)*8192<=4*1024*1024,
    "scanline plane must fit in GS local memory");

NpDisplaySettings np_display_settings;
unsigned np_display_profile_state;
unsigned np_display_upload_pending;
/* Read by the native framebuffer hook even while a mode suspends blending. */
unsigned np_display_blend_requested;
static unsigned mask_preset,blend_active,mode_seen,smoothing_applied;
static uint64_t last_pmode;

#ifdef NP_DISPLAY_TEST
extern uint32_t np_display_read_word(uint32_t address);
extern uint64_t np_display_read_long(uint32_t address);
extern void np_display_write_word(uint32_t address,uint32_t value);
extern void np_display_write_long(uint32_t address,uint64_t value);
extern void np_display_upload_finish(void);
extern int np_display_save_settings(const NpDisplaySettings *settings);
#else
static uint32_t np_display_read_word(uint32_t address) {
    return *(volatile uint32_t *)(uintptr_t)address;
}
static uint64_t np_display_read_long(uint32_t address) {
    return *(volatile uint64_t *)(uintptr_t)address;
}
static void np_display_write_word(uint32_t address,uint32_t value) {
    *(volatile uint32_t *)(uintptr_t)address=value;
}
static void np_display_write_long(uint32_t address,uint64_t value) {
    *(volatile uint64_t *)(uintptr_t)address=value;
}

static int np_display_save_settings(const NpDisplaySettings *settings) {
    /* Pinned POPS file RPC uses its regular thread semaphore and supplies the
     * EE arguments in a0..a3 and t0..t1. The bridge owns the actual path. */
    typedef int (*NativeDevctl)(const char *,unsigned,const void *,unsigned,void *,unsigned);
    return ((NativeDevctl)(uintptr_t)0x233b18)(NP_DISPLAY_PROFILE_DEVICE,
        NP_FILE_CTL_DISPLAY_SAVE,settings,sizeof(*settings),NULL,0);
}

static void np_display_upload_finish(void) {
    ((void (*)(void))(uintptr_t)0x21cab8)();
}
#endif

int np_display_save(void) {
    return np_display_profile_state && np_display_save_settings(&np_display_settings)==0;
}

/* These fields are owned by the native GS submitter. The menu can add one
 * bounded transfer while that submitter has an open packed A+D packet. */
enum {
    GIF_CURSOR=0x7000330c,
    GIF_START=0x70003310,
    GIF_TAG=0x70003320
};
static int np_display_upload_ready(void) {
    uint32_t start=np_display_read_word(GIF_START);
    uint32_t cursor=np_display_read_word(GIF_CURSOR);
    uint32_t tag=np_display_read_word(GIF_TAG);
    const uint64_t ad=UINT64_C(0x1000000000008000);
    if((start!=0x700010f0 && start!=0x700020f0) || (cursor&15) ||
       tag<start || tag>=cursor || (tag&15) || cursor-start>2048)
        return 0;
    return np_display_read_long(tag)==ad && np_display_read_long(tag+8)==14;
}

static void np_display_enqueue(uint64_t low,uint64_t high) {
    uint32_t cursor=np_display_read_word(GIF_CURSOR);
    np_display_write_long(cursor,low);
    np_display_write_long(cursor+8,high);
    np_display_write_word(GIF_CURSOR,cursor+16);
}

static void np_display_upload_seed(uint64_t alpha) {
    uint32_t cursor=np_display_read_word(GIF_CURSOR);
    uint32_t tag=np_display_read_word(GIF_TAG);
    /* Close POPS' packed segment and feed an IMAGE tag for the two rows. */
    np_display_write_long(tag,np_display_read_long(tag)+(cursor-tag)/16-1);
    np_display_enqueue(UINT64_C(0x0800000000008004),0);
    np_display_enqueue(0,0);
    np_display_enqueue(0,0);
    np_display_enqueue(alpha,alpha);
    np_display_enqueue(alpha,alpha);
    np_display_write_word(GIF_TAG,np_display_read_word(GIF_CURSOR));
    np_display_enqueue(UINT64_C(0x1000000000008000),14);
}

int np_display_position_available(void) {
    unsigned mode=np_display_read_word(NATIVE_CRT_MODE);
    return mode==2 || mode==3;
}

static unsigned clamp_position(int value,unsigned max) {
    if(value<0)return 0;
    if((unsigned)value>max)return max;
    return (unsigned)value;
}

static uint64_t scaled_width(uint64_t display,int adjustment) {
    int magh=(int)((display>>23)&15)+1;
    int scale=magh+adjustment;
    if(!adjustment || scale<1 || scale>16)return display;

    int width=(int)((display>>32)&4095)+1;
    /* Preserve the source span, including a partial final pixel, and keep
     * the original midpoint to within one GS clock. */
    int scaled=(width*scale+magh-1)/magh;
    int x=(int)(display&4095)+(width-scaled)/2;
    if(x<0 || x+scaled>4096 || scaled==width)return display;

    const uint64_t horizontal=UINT64_C(4095) | (UINT64_C(15)<<23) | (UINT64_C(4095)<<32);
    return (display&~horizontal) | (uint64_t)x | ((uint64_t)(scale-1)<<23) |
        ((uint64_t)(scaled-1)<<32);
}

int np_display_width_available(int adjustment) {
    if(!mode_seen || !np_display_position_available())return 0;
    uint64_t display=np_display_read_long(NATIVE_DISPLAY);
    if(adjustment)return scaled_width(display,adjustment)!=display;
    return scaled_width(display,-1)!=display || scaled_width(display,1)!=display;
}

static uint64_t positioned(uint64_t display) {
    if(!np_display_position_available())return display;
    /* Apply the saved offset in native pixel units so resizing does not
     * also move the center chosen by the position slider. */
    int magh=(int)((display>>23)&15)+1;
    display=scaled_width(display,np_display_settings.width);
    int x=(int)(display&0xfff);
    int y=(int)((display>>12)&0x7ff);
    int field_step=(np_display_read_word(NATIVE_SMODE2)&1)?2:1;
    x+=np_display_settings.x*magh;
    y+=np_display_settings.y*field_step;
    return (display&~UINT64_C(0x7fffff)) |
        clamp_position(x,0xfff) | (uint64_t)clamp_position(y,0x7ff)<<12;
}

static int can_blend(uint64_t display,uint64_t buffer,unsigned preset) {
    /* Both effects use direct progressive 16-bit NTSC/PAL scanout while
     * the native game framebuffer is in the first MiB. */
    unsigned format=(unsigned)((buffer>>15)&31);
    unsigned height=(unsigned)((display>>44)&2047)+1;
    if(!np_display_position_available() || (np_display_read_word(NATIVE_SMODE2)&1) ||
       (display>>27&3) || height>SCANLINE_HEIGHT || (buffer&511) ||
       (format!=2 && format!=10) || (buffer>>9&63)!=16 || (last_pmode&3)!=1)return 0;

    if(preset==NP_SCANLINES_BEAM)
        return height>1 && ((display>>12)&2047)<2047;

    unsigned width=(unsigned)((display>>32)&4095)+1;
    return width<=16*SCANLINE_WIDTH;
}

int np_display_scanlines_available(void) {
    return mode_seen && can_blend(positioned(np_display_read_long(NATIVE_DISPLAY)),
        np_display_read_long(NATIVE_BUFFER),np_display_settings.scanlines);
}

int np_display_scanlines_active(void) {
    return blend_active!=0;
}

static void publish(uint64_t framebuffer) {
    uint64_t display=positioned(np_display_read_long(NATIVE_DISPLAY));
    uint64_t pmode=last_pmode;
    unsigned preset=np_display_settings.scanlines;
    blend_active=np_display_blend_requested && can_blend(display,framebuffer,preset);
    np_display_write_long(GS_DISPFB2,framebuffer);
    np_display_write_long(GS_DISPLAY2,display);
    if(blend_active && preset==NP_SCANLINES_BEAM) {
        /* Blend a small amount of the preceding source row during scanout.
         * Move circuit 1 down a line and shorten its window to keep the
         * original end line. Both circuits read the same framebuffer. */
        uint64_t beam_display=display+(UINT64_C(1)<<12)-(UINT64_C(1)<<44);
        np_display_write_long(GS_DISPFB1,framebuffer);
        np_display_write_long(GS_DISPLAY1,beam_display);
        pmode=(pmode&~UINT64_C(0xffe3)) | 0x63 | (BEAM_ALPHA<<8);
    }else if(blend_active) {
        /* Circuit 1 supplies the selected opacity of black on alternating
         * rows. Circuit 2 reads the untouched game image. */
        np_display_write_long(GS_DISPFB1,SCANLINE_PAGE | ((SCANLINE_WIDTH/64)<<9));
        np_display_write_long(GS_DISPLAY1,(display&~(UINT64_C(15)<<23)) | (UINT64_C(15)<<23));
        pmode=(pmode&~UINT64_C(0xe3))|0x43;
    }else{
        np_display_write_long(GS_DISPFB1,framebuffer);
        np_display_write_long(GS_DISPLAY1,display);
    }
    np_display_write_long(GS_PMODE,pmode);
}

static void texture_filter(void) {
    unsigned enabled=np_display_settings.smoothing!=0;
    uint32_t options=np_display_read_word(NATIVE_TEXTURE_OPTIONS);
    np_display_write_word(NATIVE_TEXTURE_OPTIONS,(options&~1u)|enabled);
    /* The game-specific texture path has its own override. */
    if(!np_display_read_word(NATIVE_TEXTURE_OVERRIDE))
        np_display_write_word(NATIVE_TEXTURE_FILTER,enabled);
    smoothing_applied=enabled;
}

void np_display_apply(void) {
    if(smoothing_applied!=np_display_settings.smoothing)texture_filter();
    unsigned preset=np_display_settings.scanlines;
    np_display_blend_requested=preset==NP_SCANLINES_BEAM || (preset && preset==mask_preset);
    np_display_upload_pending=preset && preset<=NP_SCANLINES_STRONG && preset!=mask_preset;
    if(mode_seen)publish(np_display_read_long(NATIVE_BUFFER));
}

void np_display_publish_mode(uint64_t pmode) {
    last_pmode=pmode;
    mode_seen=1;
    if(np_display_settings.scanlines==NP_SCANLINES_BEAM)np_display_blend_requested=1;
    if(np_display_settings.smoothing || np_display_profile_state==NP_DISPLAY_RESTORED) {
        if((np_display_read_word(NATIVE_TEXTURE_OPTIONS)&1)!=np_display_settings.smoothing)texture_filter();
        else smoothing_applied=np_display_settings.smoothing;
    }
    if(np_display_settings.x || np_display_settings.y || np_display_settings.width ||
       np_display_blend_requested || blend_active)
        publish(np_display_read_long(NATIVE_BUFFER));
    else
        np_display_write_long(GS_PMODE,pmode);
}

void np_display_publish_buffer(uint64_t buffer) {
    publish(buffer);
}

static void mask_transfer(unsigned x,unsigned y,unsigned width,unsigned height,unsigned direction) {
    const uint64_t base=SCANLINE_PAGE*32u | ((SCANLINE_WIDTH/64)<<16);
    np_display_enqueue(base | base<<32,GS_BITBLTBUF);
    np_display_enqueue((uint64_t)x<<32 | (uint64_t)y<<48,GS_TRXPOS);
    np_display_enqueue(width | (uint64_t)height<<32,GS_TRXREG);
    np_display_enqueue(direction,GS_TRXDIR);
}

void np_display_prepare_scanlines(void) {
    /* GS alpha uses 128 as opaque. Each seed contains two pixels. */
    static const uint64_t opacity[]={
        0,
        (UINT64_C(15)<<56) | (UINT64_C(15)<<24),
        (UINT64_C(36)<<56) | (UINT64_C(36)<<24),
        (UINT64_C(58)<<56) | (UINT64_C(58)<<24)
    };
    unsigned preset=np_display_settings.scanlines;
    if(!preset || preset>NP_SCANLINES_STRONG || preset==mask_preset ||
       !np_display_scanlines_available() || !np_display_upload_ready())return;

    /* Rebuild the same plane on a preset change using non-overlapping copies. */
    mask_transfer(0,0,8,2,0);
    np_display_upload_seed(opacity[preset]);
    for(unsigned x=8;x<SCANLINE_WIDTH;x*=2) {
        unsigned copy=SCANLINE_WIDTH-x;
        mask_transfer(x,0,copy<x?copy:x,2,2);
    }
    for(unsigned y=2;y<SCANLINE_HEIGHT;y*=2) {
        unsigned copy=SCANLINE_HEIGHT-y;
        mask_transfer(0,y,SCANLINE_WIDTH,copy<y?copy:y,2);
    }
    np_display_upload_finish();
    mask_preset=preset;
    np_display_upload_pending=0;
    np_display_blend_requested=1;
    publish(np_display_read_long(NATIVE_BUFFER));
}
