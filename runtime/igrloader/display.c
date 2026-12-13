/* Output position, native texture filtering and GS scanout trimming for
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
    GS_DISPLAY2=0x120000a0
};

NpDisplayProfile np_display_profile;
unsigned np_display_profile_state;
/* Read by the native framebuffer hook. Zero keeps its stock-write path. */
unsigned np_display_buffer_override;
static unsigned mode_seen,smoothing_selected;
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

#endif

int np_display_save(void) {
    return np_display_profile_state &&
        np_display_profile_request(NP_FILE_CTL_DISPLAY_SAVE,&np_display_settings,sizeof(np_display_settings))==0;
}

int np_display_save_library(unsigned smoothing) {
    if(!np_display_profile_state || smoothing>1 ||
       np_display_profile_request(NP_FILE_CTL_DISPLAY_SAVE_LIBRARY,&smoothing,sizeof(smoothing)))return 0;
    np_display_profile.library_smoothing=smoothing;
    return 1;
}

int np_display_use_library(void) {
    if(!np_display_profile_state || np_display_profile_request(NP_FILE_CTL_DISPLAY_USE_LIBRARY,NULL,0))return 0;
    np_display_settings=(NpDisplaySettings){.smoothing=np_display_profile.library_smoothing};
    np_display_apply();
    return 1;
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

static void publish(uint64_t framebuffer) {
    uint64_t display=positioned(np_display_read_long(NATIVE_DISPLAY));
    if(np_display_buffer_override)trim_scanout(&display,&framebuffer);
    np_display_write_long(GS_DISPFB2,framebuffer);
    np_display_write_long(GS_DISPLAY2,display);
    np_display_write_long(GS_DISPFB1,framebuffer);
    np_display_write_long(GS_DISPLAY1,display);
    np_display_write_long(GS_PMODE,last_pmode);
}

static void texture_filter(void) {
    unsigned enabled=np_display_settings.smoothing!=0;
    uint32_t options=np_display_read_word(NATIVE_TEXTURE_OPTIONS);
    np_display_write_word(NATIVE_TEXTURE_OPTIONS,(options&~1u)|enabled);
    /* The game-specific texture path has its own override. */
    if(!np_display_read_word(NATIVE_TEXTURE_OVERRIDE))
        np_display_write_word(NATIVE_TEXTURE_FILTER,enabled);
}

static void update_trim_override(void) {
    const uint8_t *trim=np_display_settings.trim;
    np_display_buffer_override=trim[0] || trim[1] || trim[2] || trim[3];
}

void np_display_apply(void) {
    smoothing_selected=1;
    if((np_display_read_word(NATIVE_TEXTURE_OPTIONS)&1)!=np_display_settings.smoothing)texture_filter();
    update_trim_override();
    if(mode_seen)publish(np_display_read_long(NATIVE_BUFFER));
}

void np_display_publish_mode(uint64_t pmode) {
    last_pmode=pmode;
    mode_seen=1;
    update_trim_override();
    if(smoothing_selected || np_display_settings.smoothing || np_display_profile_state==NP_DISPLAY_RESTORED) {
        if((np_display_read_word(NATIVE_TEXTURE_OPTIONS)&1)!=np_display_settings.smoothing)texture_filter();
    }
    if(np_display_settings.x || np_display_settings.y || np_display_settings.width ||
       np_display_buffer_override)
        publish(np_display_read_long(NATIVE_BUFFER));
    else
        np_display_write_long(GS_PMODE,pmode);
}

void np_display_publish_buffer(uint64_t buffer) {
    publish(buffer);
}
