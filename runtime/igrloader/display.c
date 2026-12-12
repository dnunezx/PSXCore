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

NpDisplayProfile np_display_profile;
unsigned np_display_profile_state;
unsigned np_display_upload_pending;
enum { DISPLAY_BLEND=1, DISPLAY_TRIM=2 };
/* Read by the native framebuffer hook. Zero keeps its stock-write path. */
unsigned np_display_buffer_override;
static unsigned mask_preset,blend_active,mode_seen,smoothing_selected;
static uint64_t last_pmode;
static struct {
    uint64_t buffer,display,pmode;
    unsigned smode2,valid;
} position_frame;

#ifdef NP_DISPLAY_TEST
extern uint32_t np_display_read_word(uint32_t address);
extern uint64_t np_display_read_long(uint32_t address);
extern void np_display_write_word(uint32_t address,uint32_t value);
extern void np_display_write_long(uint32_t address,uint64_t value);
extern void np_display_upload_finish(void);
extern int np_display_profile_request(unsigned command,const void *arg,unsigned bytes);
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

static int np_display_profile_request(unsigned command,const void *arg,unsigned bytes) {
    /* Pinned POPS file RPC uses its regular thread semaphore and supplies the
     * EE arguments in a0..a3 and t0..t1. The bridge owns the actual path. */
    typedef int (*NativeDevctl)(const char *,unsigned,const void *,unsigned,void *,unsigned);
    return ((NativeDevctl)(uintptr_t)0x233b18)(NP_DISPLAY_PROFILE_DEVICE,command,arg,bytes,NULL,0);
}

static void np_display_upload_finish(void) {
    ((void (*)(void))(uintptr_t)0x21cab8)();
}
#endif

int np_display_save(void) {
    return np_display_profile_state &&
        np_display_profile_request(NP_FILE_CTL_DISPLAY_SAVE,&np_display_settings,sizeof(np_display_settings))==0;
}

int np_display_save_library(unsigned preset) {
    if(!np_display_profile_state || preset>=NP_DISPLAY_CUSTOM ||
       np_display_profile_request(NP_FILE_CTL_DISPLAY_SAVE_LIBRARY,&preset,sizeof(preset)))return 0;
    np_display_profile.library_preset=preset;
    return 1;
}

int np_display_use_library(void) {
    if(!np_display_profile_state || np_display_profile_request(NP_FILE_CTL_DISPLAY_USE_LIBRARY,NULL,0))return 0;
    np_display_settings=(NpDisplaySettings){0};
    np_display_set_preset(&np_display_settings,np_display_profile.library_preset);
    np_display_apply();
    return 1;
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

static uint64_t position_display(uint64_t display,int offset_x,int offset_y,unsigned smode2) {
    /* Apply the saved offset in native pixel units so resizing does not
     * also move the center chosen by the position slider. */
    int magh=(int)((display>>23)&15)+1;
    display=scaled_width(display,np_display_settings.width);
    int x=(int)(display&0xfff);
    int y=(int)((display>>12)&0x7ff);
    int field_step=(smode2&1)?2:1;
    x+=offset_x*magh;
    y+=offset_y*field_step;
    return (display&~UINT64_C(0x7fffff)) |
        clamp_position(x,0xfff) | (uint64_t)clamp_position(y,0x7ff)<<12;
}

static uint64_t positioned(uint64_t display) {
    if(!np_display_position_available())return display;
    return position_display(display,np_display_settings.x,np_display_settings.y,np_display_read_word(NATIVE_SMODE2));
}

static int direct_surface(uint64_t display,uint64_t buffer,unsigned smode2,uint64_t pmode) {
    unsigned format=(unsigned)((buffer>>15)&31);
    return !(smode2&1) && !(display>>27&3) && !(buffer&511) && (format==2 || format==10) &&
        (buffer>>9&63)==16 && (pmode&3)==1;
}

static int direct_scanout(uint64_t display,uint64_t buffer) {
    return np_display_position_available() && direct_surface(display,buffer,np_display_read_word(NATIVE_SMODE2),last_pmode);
}

static int trim_window(uint64_t *display,uint64_t *buffer) {
    const uint8_t *trim=np_display_settings.trim;
    unsigned magh=(unsigned)(*display>>23&15)+1;
    unsigned left=trim[NP_TRIM_LEFT]*magh,top=trim[NP_TRIM_TOP];
    unsigned width=left+trim[NP_TRIM_RIGHT]*magh,height=top+trim[NP_TRIM_BOTTOM];
    if(width>(*display>>32&4095) || height>(*display>>44&2047) ||
       (*display&4095)+left>4095 || (*display>>12&2047)+top>2047 ||
       (*buffer>>32&2047)+trim[NP_TRIM_LEFT]>2047 || (*buffer>>43&2047)+top>2047)return 0;

    /* Crop without rescaling. Advance both the source origin and output
     * origin on the left/top, then shorten the window at both ends. */
    *display+=left+((uint64_t)top<<12)-((uint64_t)width<<32)-((uint64_t)height<<44);
    *buffer+=((uint64_t)trim[NP_TRIM_LEFT]<<32)+((uint64_t)top<<43);
    return 1;
}

static int trim_scanout(uint64_t *display,uint64_t *buffer) {
    return direct_scanout(*display,*buffer) && trim_window(display,buffer);
}

void np_display_capture_position(void) {
    position_frame.valid=mode_seen && (last_pmode&3)!=0 && np_display_position_available();
    position_frame.buffer=np_display_read_long(NATIVE_BUFFER);
    position_frame.display=np_display_read_long(NATIVE_DISPLAY);
    position_frame.smode2=np_display_read_word(NATIVE_SMODE2);
    position_frame.pmode=last_pmode;
}

int np_display_position_picture(int x,int y,NpDisplayPositionPicture *picture) {
    if(!position_frame.valid)return 0;
    const uint64_t original=position_frame.display;
    uint64_t buffer=position_frame.buffer;
    uint64_t display=position_display(original,x,y,position_frame.smode2);
    if(direct_surface(display,buffer,position_frame.smode2,position_frame.pmode))trim_window(&display,&buffer);
    const unsigned page=buffer&511u, stride=(buffer>>9)&63u, format=(buffer>>15)&31u;
    const unsigned page_rows=(format==2 || format==10)?64u:32u;
    const unsigned u=(buffer>>32)&2047u, v=(buffer>>43)&2047u;
    const unsigned span_x=((display>>32)&4095u)+1,span_y=((display>>44)&2047u)+1;
    const unsigned magh=((display>>23)&15u)+1,magv=((display>>27)&3u)+1;
    const unsigned width=(span_x+magh-1)/magh, height=(span_y+magv-1)/magv;
    /* The native popup writes its alternating surfaces starting at GS
     * pages 128 and 208. Read only game scanout entirely below them. */
    if(format!=0 && format!=1 && format!=2 && format!=10)return 0;
    if(width<32 || height<32 || !stride || stride>16 || u+width>stride*64 || v+height>512 ||
       page+((v+height-1)/page_rows)*stride+(u+width-1)/64>=128)return 0;
    *picture=(NpDisplayPositionPicture){page,stride,format,u,v,width,height,
        (int)(display&4095u)-(int)(original&4095u),
        (int)((display>>12)&2047u)-(int)((original>>12)&2047u),
        span_x,span_y,((original>>32)&4095u)+1,((original>>44)&2047u)+1};
    return 1;
}

int np_display_trim_available(void) {
    if(!mode_seen)return 0;
    uint64_t display=positioned(np_display_read_long(NATIVE_DISPLAY));
    uint64_t buffer=np_display_read_long(NATIVE_BUFFER);
    return trim_scanout(&display,&buffer);
}

static int can_blend(uint64_t display,uint64_t buffer,unsigned preset,unsigned mask_top) {
    unsigned height=(unsigned)((display>>44)&2047)+1;
    if(!direct_scanout(display,buffer) || height+mask_top>SCANLINE_HEIGHT)return 0;
    if(preset==NP_SCANLINES_BEAM)
        return height>1 && ((display>>12)&2047)<2047;

    unsigned width=(unsigned)((display>>32)&4095)+1;
    return width<=16*SCANLINE_WIDTH;
}

int np_display_scanlines_available(void) {
    if(!mode_seen)return 0;
    uint64_t display=positioned(np_display_read_long(NATIVE_DISPLAY));
    uint64_t buffer=np_display_read_long(NATIVE_BUFFER);
    unsigned top=0;
    if(np_display_buffer_override&DISPLAY_TRIM && trim_scanout(&display,&buffer))
        top=np_display_settings.trim[NP_TRIM_TOP];
    return can_blend(display,buffer,np_display_settings.scanlines,top);
}

int np_display_scanlines_active(void) {
    return blend_active!=0;
}

static void publish(uint64_t framebuffer) {
    uint64_t display=positioned(np_display_read_long(NATIVE_DISPLAY));
    uint64_t pmode=last_pmode;
    unsigned preset=np_display_settings.scanlines;
    unsigned top=0;
    if(np_display_buffer_override&DISPLAY_TRIM && trim_scanout(&display,&framebuffer))
        top=np_display_settings.trim[NP_TRIM_TOP];
    blend_active=(np_display_buffer_override&DISPLAY_BLEND) && can_blend(display,framebuffer,preset,top);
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
        np_display_write_long(GS_DISPFB1,SCANLINE_PAGE | ((SCANLINE_WIDTH/64)<<9) | (uint64_t)top<<43);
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
}

static void display_overrides(void) {
    unsigned preset=np_display_settings.scanlines;
    const uint8_t *trim=np_display_settings.trim;
    np_display_buffer_override=
        (preset==NP_SCANLINES_BEAM || (preset && preset==mask_preset)?DISPLAY_BLEND:0) |
        (trim[0] || trim[1] || trim[2] || trim[3]?DISPLAY_TRIM:0);
}

void np_display_apply(void) {
    smoothing_selected=1;
    if((np_display_read_word(NATIVE_TEXTURE_OPTIONS)&1)!=np_display_settings.smoothing)texture_filter();
    unsigned preset=np_display_settings.scanlines;
    display_overrides();
    np_display_upload_pending=preset && preset<=NP_SCANLINES_STRONG && preset!=mask_preset;
    if(mode_seen)publish(np_display_read_long(NATIVE_BUFFER));
}

void np_display_publish_mode(uint64_t pmode) {
    last_pmode=pmode;
    mode_seen=1;
    display_overrides();
    if(smoothing_selected || np_display_settings.smoothing || np_display_profile_state==NP_DISPLAY_RESTORED) {
        if((np_display_read_word(NATIVE_TEXTURE_OPTIONS)&1)!=np_display_settings.smoothing)texture_filter();
    }
    if(np_display_settings.x || np_display_settings.y || np_display_settings.width ||
       np_display_buffer_override || blend_active)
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
    np_display_buffer_override|=DISPLAY_BLEND;
    publish(np_display_read_long(NATIVE_BUFFER));
}
