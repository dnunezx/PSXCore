/* Original LUNA return panel. Uses the pinned POPS sprite submission path;
 * no GS reset, display-mode change, input polling or independent DMA owner. */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "menu_art.h"
#include "menu_gif.h"
#ifndef NP_MENU_TEST
#include "igrloader_config.h"
#endif
#define NP_HAS_STATE_MENU (NP_STATE_BENCH || NP_STATE_MENU)
#if NP_IGR_DISC_MENU
#include "../cdswap.h"
#include "menu_disc_art.h"

NpCdSwapMenuBindings np_igr_menu_discs;
#endif
#if NP_IGR_DISPLAY_MENU
#include "display.h"
#include "menu_display_art.h"
#include "menu_position_art.h"
#endif

#if NP_HAS_STATE_MENU
#include "../state_probe.h"
#include "menu_state_art.h"

NpStateMenuRequest np_igr_menu_state_request;
#endif
#if NP_STATE_MENU
#include "psxcore_file.h"
#include "menu_slots_art.h"
void np_menu_preview_invalidate(void);
int np_menu_preview_prepare(const NpStateSlotPreview *slots,unsigned selection,int interlaced);
void np_menu_preview_draw(unsigned slot,unsigned x,unsigned y,unsigned width,unsigned height,int large,int interlaced);
static const NpStateSlotPreview *state_slots;
static unsigned overwrite_slot,slot_notice;
#endif

#if NP_IGR_DISC_MENU || NP_IGR_DISPLAY_MENU || NP_HAS_STATE_MENU
enum {
#if NP_HAS_STATE_MENU
    MAX_MENU_CHOICES=6,
#else
    MAX_MENU_CHOICES=4,
#endif
    RETURN_TO_LAUNCHER=0,
    KEEP_PLAYING=1,
    CHANGE_DISC=2,
    DISC_ROW_FIRST=3,
    DISPLAY=7,
    DISPLAY_PRESET=8,
    DISPLAY_FIT,
    DISPLAY_HORIZONTAL,
    DISPLAY_VERTICAL,
    DISPLAY_WIDTH,
    DISPLAY_SMOOTHING,
    DISPLAY_SCANLINES,
    DISPLAY_RESET,
    DISPLAY_SAVE,
    DISPLAY_LIBRARY,
    FIT_LEFT,
    FIT_RIGHT,
    FIT_TOP,
    FIT_BOTTOM,
    FIT_RESET,
    LIBRARY_PRESET,
    LIBRARY_SAVE,
    LIBRARY_USE,
    SAVE_STATE,
    LOAD_STATE,
#if NP_IGR_DISPLAY_MENU
    DISPLAY_POSITION_PREVIEW=28,
#endif
#if NP_STATE_MENU
    SAVE_SLOT_FIRST=32,
    LOAD_SLOT_FIRST=SAVE_SLOT_FIRST+NP_FILE_STATE_SLOTS,
#endif
    CANCEL=0x20,
    CONFIRM=0x40,
    UP=0x1000,
    RIGHT=0x2000,
    DOWN=0x4000,
    LEFT=0x8000,
    PREVIOUS=UP|LEFT,
    NEXT=DOWN|RIGHT
};

#if NP_STATE_MENU
static int slot_picker(unsigned choice) {
    return choice>=SAVE_SLOT_FIRST && choice<LOAD_SLOT_FIRST+NP_FILE_STATE_SLOTS;
}

static int slot_input(volatile uint32_t *menu,unsigned choice,uint32_t buttons) {
    const int saving=choice<LOAD_SLOT_FIRST;
    const unsigned first=saving?SAVE_SLOT_FIRST:LOAD_SLOT_FIRST,slot=choice-first;
    if(buttons&CANCEL) {
        if(overwrite_slot)overwrite_slot=0;
        else menu[5]=saving?SAVE_STATE:LOAD_STATE;
        slot_notice=0;
    } else if(buttons&(PREVIOUS|NEXT)) {
        if(buttons&PREVIOUS) {if(slot>0)--menu[5];}
        else if(slot+1<NP_FILE_STATE_SLOTS)++menu[5];
        overwrite_slot=slot_notice=0;
    } else if(buttons&CONFIRM) {
        if(saving && state_slots[slot].status!=NP_SLOT_EMPTY && !overwrite_slot) {
            overwrite_slot=1;
            return 0;
        }
        const int response=np_state_slot_request(saving?NP_STATE_TEST_SAVE_RAYMAN:NP_STATE_TEST_LOAD_RAYMAN,slot);
        if(response==NP_SLOT_QUEUED) {
            menu[5]=KEEP_PLAYING;
            return CONFIRM;
        }
        if(response==NP_SLOT_RECOVERED)np_menu_preview_invalidate();
        slot_notice=(unsigned)response;
        overwrite_slot=0;
    }
    return 0;
}
#endif

static unsigned menu_choices(unsigned choices[MAX_MENU_CHOICES]) {
    unsigned count=0;
    choices[count++]=KEEP_PLAYING;
#if NP_IGR_DISC_MENU
    NpCdSwapMenuState discs;
    if(np_igr_menu_discs.read && np_igr_menu_discs.read(&discs))
        choices[count++]=CHANGE_DISC;
#endif
#if NP_IGR_DISPLAY_MENU
    choices[count++]=DISPLAY;
#endif
#if NP_HAS_STATE_MENU
    if(np_igr_menu_state_request) {
        choices[count++]=SAVE_STATE;
        choices[count++]=LOAD_STATE;
    }
#endif
    choices[count++]=RETURN_TO_LAUNCHER;
    return count;
}

#if NP_IGR_DISPLAY_MENU
static int display_save_result;
static int library_save_result;
static unsigned library_edit,library_result_row;
static unsigned position_return;
static int position_x,position_y,position_error;

static int position_step(int value,int delta,int limit) {
    const int requested=value+delta;
    return requested>=-limit && requested<=limit?requested:value;
}

static void position_input(volatile uint32_t *menu,uint32_t buttons) {
    if(buttons&CONFIRM) {
        np_display_settings.x=position_x;
        np_display_settings.y=position_y;
        display_save_result=0;
    }
    if(buttons&(CONFIRM|CANCEL)) {
        menu[5]=position_return;
        return;
    }
    const int dx=((buttons&RIGHT)!=0)-((buttons&LEFT)!=0);
    const int dy=((buttons&DOWN)!=0)-((buttons&UP)!=0);
    position_x=position_step(position_x,dx,NP_DISPLAY_X_LIMIT);
    position_y=position_step(position_y,dy,NP_DISPLAY_Y_LIMIT);
}

static unsigned step_preset(unsigned current,int delta) {
    if(current>=NP_DISPLAY_CUSTOM)return delta<0?NP_DISPLAY_CRT:NP_DISPLAY_SHARP;
    return (current+NP_DISPLAY_CUSTOM+delta)%NP_DISPLAY_CUSTOM;
}

static void display_input(volatile uint32_t *menu,unsigned choice,uint32_t buttons) {
    if(choice==DISPLAY_POSITION_PREVIEW) {
        position_input(menu,buttons);
        return;
    }
    if(buttons)position_error=0;
    unsigned first=DISPLAY_PRESET,last=np_display_profile_state?DISPLAY_LIBRARY:DISPLAY_RESET;
    unsigned parent=DISPLAY;
    if(choice>=LIBRARY_PRESET) {
        first=LIBRARY_PRESET;
        last=LIBRARY_USE;
        parent=DISPLAY_LIBRARY;
    }else if(choice>=FIT_LEFT) {
        first=FIT_LEFT;
        last=FIT_RESET;
        parent=DISPLAY_FIT;
    }
    if(buttons&CANCEL) {
        menu[5]=parent;
        return;
    }
    if(buttons&UP) {
        if(choice>first)--menu[5];
        return;
    }
    if(buttons&DOWN) {
        if(choice<last)++menu[5];
        return;
    }

    int delta=((buttons&RIGHT)!=0)-((buttons&LEFT)!=0);
    switch(choice) {
        case DISPLAY_PRESET:
            if(!delta && !(buttons&CONFIRM))return;
            np_display_set_preset(&np_display_settings,
                step_preset(np_display_get_preset(&np_display_settings),delta?delta:1));
            break;
        case DISPLAY_FIT:
            if(buttons&CONFIRM)menu[5]=FIT_LEFT;
            return;
        case DISPLAY_LIBRARY:
            if(buttons&CONFIRM && np_display_profile_state) {
                library_edit=np_display_profile.library_preset;
                library_save_result=0;
                menu[5]=LIBRARY_PRESET;
            }
            return;
        case FIT_LEFT: case FIT_RIGHT: case FIT_TOP: case FIT_BOTTOM: {
            uint8_t *edge=&np_display_settings.trim[choice-FIT_LEFT];
            int next=*edge+delta;
            if(!delta || next<0 || next>NP_DISPLAY_TRIM_LIMIT)return;
            *edge=(uint8_t)next;
            if(!np_display_trim_available()) {
                *edge=(uint8_t)(next-delta);
                return;
            }
            break;
        }
        case FIT_RESET:
            if(!(buttons&CONFIRM))return;
            for(unsigned edge=0;edge<NP_TRIM_COUNT;++edge)np_display_settings.trim[edge]=0;
            break;
        case LIBRARY_PRESET:
            if(delta || buttons&CONFIRM) {
                library_edit=step_preset(library_edit,delta?delta:1);
                library_save_result=0;
            }
            return;
        case LIBRARY_SAVE:
            if(buttons&CONFIRM) {
                library_result_row=choice;
                library_save_result=np_display_save_library(library_edit)?1:-1;
            }
            return;
        case LIBRARY_USE:
            if(buttons&CONFIRM) {
                library_result_row=choice;
                if(!np_display_use_library())library_save_result=-1;
                else {
                    display_save_result=0;
                    menu[5]=DISPLAY_PRESET;
                }
            }
            return;
        case DISPLAY_HORIZONTAL:
        case DISPLAY_VERTICAL: {
            if(!delta && !(buttons&CONFIRM))return;
            const int horizontal=choice==DISPLAY_HORIZONTAL;
            position_x=position_step(np_display_settings.x,horizontal?delta:0,NP_DISPLAY_X_LIMIT);
            position_y=position_step(np_display_settings.y,horizontal?0:delta,NP_DISPLAY_Y_LIMIT);
            NpDisplayPositionPicture picture;
            if(np_display_position_picture(position_x,position_y,&picture)) {
                position_return=choice;
                menu[5]=DISPLAY_POSITION_PREVIEW;
                return;
            }
            if(!delta || !np_display_position_available()) {
                position_error=1;
                return;
            }
            np_display_settings.x=position_x;
            np_display_settings.y=position_y;
            break;
        }
        case DISPLAY_WIDTH: {
            int width=np_display_settings.width+delta;
            if(!delta || width < -NP_DISPLAY_WIDTH_LIMIT || width > NP_DISPLAY_WIDTH_LIMIT ||
               (width && !np_display_width_available(width)))return;
            np_display_settings.width=width;
            break;
        }
        case DISPLAY_SMOOTHING:
            if(!delta && !(buttons&CONFIRM))return;
            np_display_settings.smoothing=delta?delta>0:!np_display_settings.smoothing;
            break;
        case DISPLAY_SCANLINES: {
            int preset=(int)np_display_settings.scanlines;
            if(delta) {
                preset+=delta;
                if(preset<NP_SCANLINES_OFF || preset>NP_SCANLINES_BEAM)return;
            }else{
                if(!(buttons&CONFIRM))return;
                preset=preset?NP_SCANLINES_OFF:NP_SCANLINES_MEDIUM;
            }
            np_display_settings.scanlines=(uint32_t)preset;
            break;
        }
        case DISPLAY_RESET:
            if(!(buttons&CONFIRM))return;
            np_display_settings=(NpDisplaySettings){0};
            break;
        case DISPLAY_SAVE:
            if(buttons&CONFIRM && np_display_profile_state)
                display_save_result=np_display_save()?1:-1;
            return;
        default:
            return;
    }
    display_save_result=0;
    np_display_apply();
}
#endif

/* POPS sets the selection to KEEP_PLAYING when it enters the active menu. */
uint32_t np_igr_menu_buttons(volatile uint32_t *menu) {
    uint32_t buttons=menu[0];
    unsigned choice=menu[5];
#if NP_STATE_MENU
    if(slot_picker(choice) && state_slots)return slot_input(menu,choice,buttons);
#endif
#if NP_IGR_DISPLAY_MENU
    if(choice==DISPLAY_POSITION_PREVIEW || (choice>=DISPLAY_PRESET && choice<=LIBRARY_USE)) {
        display_input(menu,choice,buttons);
        return 0;
    }
#endif
#if NP_IGR_DISC_MENU
    NpCdSwapMenuState discs;
    int have_discs=np_igr_menu_discs.read && np_igr_menu_discs.read(&discs);
    if(choice>=DISC_ROW_FIRST && choice<DISPLAY) {
        unsigned slot=choice-DISC_ROW_FIRST;
        if(!have_discs)menu[5]=KEEP_PLAYING;
        else if(buttons&CANCEL || slot>=discs.count)menu[5]=CHANGE_DISC;
        else if(buttons&PREVIOUS) {
            if(slot>0)--menu[5];
        }else if(buttons&NEXT) {
            if(slot+1<discs.count)++menu[5];
        }else if(buttons&CONFIRM && np_igr_menu_discs.request(slot)) {
            /* Native Keep Playing resumes gameplay before disc insertion. */
            menu[5]=KEEP_PLAYING;
            return CONFIRM;
        }
        return 0;
    }
#endif
    unsigned choices[MAX_MENU_CHOICES];
    unsigned count=menu_choices(choices);
    if(count==2) {
        if(choice>=CHANGE_DISC)menu[5]=KEEP_PLAYING;
        return buttons;
    }
    unsigned selected=0;
    while(selected+1<count && choices[selected]!=choice)++selected;
    if(choices[selected]!=choice) {
        selected=0;
        menu[5]=KEEP_PLAYING;
    }
    if(buttons&CANCEL)return CANCEL;
    if(buttons&PREVIOUS) {
        if(selected>0)menu[5]=choices[selected-1];
    }else if(buttons&NEXT) {
        if(selected+1<count)menu[5]=choices[selected+1];
    }else if(buttons&CONFIRM) {
        if(choice==RETURN_TO_LAUNCHER || choice==KEEP_PLAYING)return CONFIRM;
#if NP_IGR_DISC_MENU
        if(choice==CHANGE_DISC && have_discs && !discs.pending)
            menu[5]=DISC_ROW_FIRST+(discs.current+1)%discs.count;
#endif
#if NP_IGR_DISPLAY_MENU
        if(choice==DISPLAY)menu[5]=DISPLAY_PRESET;
#endif
#if NP_HAS_STATE_MENU
        if(np_igr_menu_state_request && (choice==SAVE_STATE || choice==LOAD_STATE)) {
#if NP_STATE_MENU
            state_slots=np_state_slots_refresh();
            np_menu_preview_invalidate();
            overwrite_slot=slot_notice=0;
            menu[5]=choice==SAVE_STATE?SAVE_SLOT_FIRST:LOAD_SLOT_FIRST;
#else
            unsigned command=choice==SAVE_STATE?NP_STATE_TEST_SAVE_RAYMAN:NP_STATE_TEST_LOAD_RAYMAN;
            if(np_igr_menu_state_request(command)) {
                menu[5]=KEEP_PLAYING;
                return CONFIRM;
            }
#endif
        }
#endif
    }
    return 0;
}
#endif
#define RGB(r,g,b) ((uint32_t)(r)|((uint32_t)(g)<<8)|((uint32_t)(b)<<16)|0x80000000u)
#ifdef NP_MENU_TEST
extern void np_menu_rect(int,int,int,int,uint32_t);
extern uint32_t np_menu_selection(void);
#else
static void np_menu_rect(int x,int y,int w,int h,uint32_t color) {
    ((void (*)(int,int,int,int,uint32_t))(uintptr_t)0x228c80)(x,y,w,h,color);
}
static uint32_t np_menu_selection(void) {return *(volatile uint32_t *)0x85a994;}
#endif
/* LUNA accents on black. Full-coverage GS alpha is 0x80. */
#define INK RGB(0xf0,0xfa,0xff)
#define MUTED RGB(0xc8,0xd4,0xe8)
#define PANEL RGB(0,0,0)
#define EDGE RGB(0x29,0x4e,0x7a)
#define ACCENT RGB(0x33,0xb5,0xe5)
#define HIGHLIGHT RGB(0x12,0x35,0x5d)
static float field_scale;

static uint32_t blend(uint32_t foreground,uint32_t background,unsigned coverage,unsigned total) {
    uint32_t color=0x80000000u;
    for(unsigned shift=0;shift<24;shift+=8) {
        unsigned f=(foreground>>shift)&255u,b=(background>>shift)&255u;
        color|=((f*coverage+b*(total-coverage)+total/2)/total)<<shift;
    }
    return color;
}

/* Use the same solid sprite as the native rectangle, with Y already in GS
 * raster lines so both fields see the same coverage. */
static int field_rect(int x,int first,int width,int last,uint32_t color) {
    if(!np_menu_gif_reserve(4*16))return 0;
    np_menu_gif_push(0x246,0x00);
    np_menu_gif_push(color,0x01);
    np_menu_gif_push(np_menu_gif_xy(x,first),0x05);
    np_menu_gif_push(np_menu_gif_xy(x+width,last),0x05);
    return 1;
}

static void frame(int x,int y,int w,int h,int border,uint32_t edge,uint32_t background) {
    if(field_scale) {
        const int first=np_menu_raster_y(y,field_scale)&~1;
        const int last=(np_menu_raster_y(y+h,field_scale)+1)&~1;
        if(field_rect(x,first,w,last,edge) &&
           field_rect(x+border,first+2,w-2*border,last-2,background))return;
    }
    np_menu_rect(x,y,w,h,edge);
    np_menu_rect(x+border,y+border,w-2*border,h-2*border,background);
}

static int field_label(int x,int y,uint32_t foreground,uint32_t background,const NpMenuLabel *text) {
    enum { LABEL_RASTER_WIDTH=320, LABEL_RASTER_ROWS=40 };
    static uint8_t coverage[LABEL_RASTER_WIDTH*LABEL_RASTER_ROWS];
    const int first=np_menu_raster_y(y,field_scale)&~1;
    const int last=(np_menu_raster_y(y+text->height,field_scale)+1)&~1;
    const unsigned width=text->width;
    if(width>LABEL_RASTER_WIDTH || last-first>LABEL_RASTER_ROWS || !np_menu_gif_room(0))return 0;
    memset(coverage,0,width*(last-first));
    for(unsigned i=0;i<text->count;++i) {
        const NpMenuRun *r=&text->runs[i];
        const int top=np_menu_raster_y(y+r->y,field_scale)-first;
        const int bottom=np_menu_raster_y(y+r->y+r->h,field_scale)-first;
        for(int row=top;row<bottom;++row)memset(coverage+row*width+r->x,r->coverage,r->w);
    }
    uint32_t palette[7];
    for(unsigned i=1;i<=6;++i)palette[i]=blend(foreground,background,i,6);
    for(int row=0;row<last-first;row+=2) {
        const uint8_t *a=coverage+row*width,*b=a+width;
        for(unsigned start=0,end;start<width;start=end) {
            const unsigned level=a[start]+b[start];
            for(end=start+1;end<width && a[end]+b[end]==level;++end){}
            if(level && !field_rect(x+start,first+row,end-start,first+row+2,palette[level]))return 0;
        }
    }
    return 1;
}

static void label(int x,int y,uint32_t foreground,uint32_t background,const NpMenuLabel *text) {
    if(field_scale && field_label(x,y,foreground,background,text))return;
    for(unsigned i=0;i<text->count;++i) {
        const NpMenuRun *r=&text->runs[i];
        np_menu_rect(x+r->x,y+r->y,r->w,r->h,blend(foreground,background,r->coverage,3));
    }
}
static void logo(void) {
    /* Official white wordmark: the same twelve source-pixel bounds used by
     * LUNA's own ambient_orbs.c, derived from luna-logo-white.png (710x109).
     * Scale uniformly to a quarter size; do not replace it with text. */
    static const uint16_t strokes[][4]={
        {0,0,11,106},{0,95,139,106},{191,0,202,106},{318,0,329,59},
        {191,95,329,106},{381,0,520,11},{381,47,393,106},{509,0,520,106},
        {572,0,710,11},{572,47,583,106},{699,0,710,106},{572,47,710,59}
    };
    for(unsigned i=0;i<12;++i) {
        int x=(strokes[i][0]+2)/4,y=(strokes[i][1]+2)/4;
        int right=(strokes[i][2]+2)/4,bottom=(strokes[i][3]+2)/4;
        if(field_scale) {
            const int first=np_menu_raster_y(126+y,field_scale)&~1;
            const int last=(np_menu_raster_y(126+bottom,field_scale)+1)&~1;
            if(field_rect(231+x,first,right-x,last,RGB(255,255,255)))continue;
        }
        np_menu_rect(231+x,126+y,right-x,bottom-y,RGB(255,255,255));
    }
}
#if NP_IGR_DISC_MENU || NP_IGR_DISPLAY_MENU || NP_HAS_STATE_MENU
static uint32_t draw_row(int y,int height,const NpMenuLabel *text,const NpMenuLabel *tail,int selected) {
    uint32_t background=selected?HIGHLIGHT:PANEL;
    frame(108,y,424,height,1,selected?ACCENT:EDGE,background);
    label(122,y+(height-(int)text->height)/2,selected?INK:MUTED,background,text);
    if(tail)label(518-(int)tail->width,y+(height-(int)tail->height)/2,MUTED,background,tail);
    return background;
}

static void menu_row(int y,const NpMenuLabel *text,const NpMenuLabel *tail,int selected) {
    draw_row(y,34,text,tail,selected);
}

static void extended_panel(void) {
    np_menu_rect(64,93,512,269,PANEL);
    frame(65,94,510,267,2,EDGE,PANEL);
}

#if NP_IGR_DISPLAY_MENU
static void position_value(int right,int y,int value,int signed_value,uint32_t background) {
    unsigned magnitude=(unsigned)(value<0?-value:value);
    const NpMenuLabel *ones=display_digits[magnitude%10];
    int x=right-(int)ones->width;
    label(x,y,MUTED,background,ones);
    if(magnitude>=10) {
        const NpMenuLabel *tens=display_digits[magnitude/10];
        x-=(int)tens->width;
        label(x,y,MUTED,background,tens);
    }
    if(value && signed_value) {
        const NpMenuLabel *sign=value<0?&np_menu_minus:&np_menu_plus;
        label(x-(int)sign->width,y,MUTED,background,sign);
    }
}

static const NpMenuLabel *preset_label(unsigned preset) {
    static const NpMenuLabel *const labels[]={
        &np_menu_sharp,&np_menu_smooth,&np_menu_crt,&np_menu_custom
    };
    return labels[preset];
}

static const NpMenuLabel *save_status(int result) {
    return result>0?&np_menu_display_saved:result<0?&np_menu_display_save_failed:NULL;
}

static void display_panel(const NpMenuLabel *title) {
    extended_panel();
    label(320-(int)title->width/2,98,INK,PANEL,title);
    label(320-(int)np_menu_display_controls.width/2,343,MUTED,PANEL,&np_menu_display_controls);
}

static void draw_position_preview(void) {
    const int x=32,y=24,width=576,height=344;
    np_menu_rect(0,0,640,448,PANEL);
    NpDisplayPositionPicture picture;
    if(np_display_position_picture(position_x,position_y,&picture) &&
       np_menu_position_draw(&picture,x,y,width,height)) {
        /* These marks stay fixed while the game image is positioned. */
        for(unsigned i=0;i<4;++i) {
            const int right=i&1u, bottom=i&2u;
            const int gx=x+(right?width-2:0),gy=y+(bottom?height-2:0);
            np_menu_rect(gx-(right?14:0),gy,16,2,ACCENT);
            np_menu_rect(gx,gy-(bottom?14:0),2,16,ACCENT);
        }
    } else label(320-(int)np_position_unavailable.width/2,205,MUTED,PANEL,&np_position_unavailable);
    frame(115,382,410,50,2,EDGE,PANEL);
    label(176,391,INK,PANEL,&np_menu_horizontal);
    position_value(286,391,position_x,1,PANEL);
    label(342,391,INK,PANEL,&np_menu_vertical);
    position_value(450,391,position_y,1,PANEL);
    label(320-(int)np_position_controls.width/2,410,MUTED,PANEL,&np_position_controls);
}

static void draw_display(unsigned choice) {
    const NpMenuLabel *positions[]={&np_menu_horizontal,&np_menu_vertical};
    int values[]={np_display_settings.x,np_display_settings.y};
    const NpMenuLabel *unavailable=&np_menu_unavailable;
    int position_ok=np_display_position_available();
    display_panel(&np_menu_display);
    int first=118,spacing=22;
    int row_height=spacing-2;
    draw_row(first,row_height,&np_menu_preset,preset_label(np_display_get_preset(&np_display_settings)),
        choice==DISPLAY_PRESET);
    draw_row(first+spacing,row_height,&np_menu_screen_fit,NULL,choice==DISPLAY_FIT);
    for(unsigned i=0;i<2;++i) {
        int y=first+(2+(int)i)*spacing;
        uint32_t background=draw_row(y,row_height,positions[i],position_ok?NULL:unavailable,
            choice==DISPLAY_HORIZONTAL+i);
        if(position_ok)position_value(518,y+(row_height-12)/2,values[i],1,background);
    }
    int width=np_display_settings.width;
    const NpMenuLabel *width_label=unavailable;
    if(np_display_width_available(width))
        width_label=width<0?&np_menu_width_narrow:width>0?&np_menu_width_wide:&np_menu_width_normal;
    draw_row(first+4*spacing,row_height,&np_menu_horizontal_width,width_label,choice==DISPLAY_WIDTH);
    draw_row(first+5*spacing,row_height,&np_menu_smoothing,
        np_display_settings.smoothing?&np_menu_on:&np_menu_off,choice==DISPLAY_SMOOTHING);
    static const NpMenuLabel *const scanline_labels[]={
        &np_menu_off,&np_menu_scanlines_light,&np_menu_scanlines_medium,&np_menu_scanlines_strong,
        &np_menu_scanlines_beam
    };
    unsigned preset=np_display_settings.scanlines;
    const NpMenuLabel *scanlines=scanline_labels[preset];
    int scanline_y=first+6*spacing;
    uint32_t background=draw_row(scanline_y,row_height,&np_menu_scanlines,scanlines,choice==DISPLAY_SCANLINES);
    if(preset && !np_display_scanlines_active()) {
        const NpMenuLabel *status=np_display_scanlines_available()?&np_menu_waiting:unavailable;
        label(506-(int)scanlines->width-(int)status->width,scanline_y+(row_height-(int)status->height)/2,
            MUTED,background,status);
    }
    draw_row(first+7*spacing,row_height,&np_menu_reset_display,NULL,choice==DISPLAY_RESET);
    if(np_display_profile_state) {
        draw_row(first+8*spacing,row_height,&np_menu_save_display,save_status(display_save_result),choice==DISPLAY_SAVE);
        draw_row(first+9*spacing,row_height,&np_menu_library_default,preset_label(np_display_profile.library_preset),
            choice==DISPLAY_LIBRARY);
    }
    if(position_error) {
        np_menu_rect(99,340,442,17,PANEL);
        label(320-(int)np_position_unavailable.width/2,343,MUTED,PANEL,&np_position_unavailable);
    }
}

static void draw_screen_fit(unsigned choice) {
    static const NpMenuLabel *const edges[]={
        &np_menu_trim_left,&np_menu_trim_right,&np_menu_trim_top,&np_menu_trim_bottom
    };
    display_panel(&np_menu_screen_fit);
    int available=np_display_trim_available();
    for(unsigned edge=0;edge<NP_TRIM_COUNT;++edge) {
        int y=128+(int)edge*38;
        uint32_t background=draw_row(y,34,edges[edge],available?NULL:&np_menu_unavailable,
            choice==FIT_LEFT+edge);
        if(available)position_value(518,y+11,np_display_settings.trim[edge],0,background);
    }
    menu_row(280,&np_menu_reset_trim,NULL,choice==FIT_RESET);
}

static void draw_library(unsigned choice) {
    display_panel(&np_menu_library_default);
    menu_row(146,&np_menu_preset,preset_label(library_edit),choice==LIBRARY_PRESET);
    menu_row(192,&np_menu_save_default,library_result_row==LIBRARY_SAVE?save_status(library_save_result):NULL,
        choice==LIBRARY_SAVE);
    menu_row(238,&np_menu_use_library,library_result_row==LIBRARY_USE?save_status(library_save_result):NULL,
        choice==LIBRARY_USE);
}
#endif

#if NP_STATE_MENU
static void draw_slots(unsigned choice) {
    static const NpMenuLabel *const slot_names[]={
        &np_slots_slot1,&np_slots_slot2,&np_slots_slot3,&np_slots_slot4,&np_slots_slot5
    };
    static const NpMenuLabel *const disc_names[]={&np_slots_disc1,&np_slots_disc2,&np_slots_disc3,&np_slots_disc4};
    const int saving=choice<LOAD_SLOT_FIRST;
    const unsigned selected=choice-(saving?SAVE_SLOT_FIRST:LOAD_SLOT_FIRST);
    const NpMenuLabel *const title=saving?&np_menu_save_state:&np_menu_load_state;
    const int interlaced=field_scale!=0;
    const int previews=np_menu_preview_prepare(state_slots,selected,interlaced);
    int show_disc=0;
#if NP_IGR_DISC_MENU
    NpCdSwapMenuState discs;
    show_disc=np_igr_menu_discs.read && np_igr_menu_discs.read(&discs);
#endif
    extended_panel();
    label(320-(int)title->width/2,112,INK,PANEL,title);
    for(unsigned slot=0;slot<NP_FILE_STATE_SLOTS;++slot) {
        const int y=138+(int)slot*39;
        const NpStateSlotPreview *view=&state_slots[slot];
        const uint32_t background=slot==selected?HIGHLIGHT:PANEL;
        frame(91,y,229,36,1,slot==selected?ACCENT:EDGE,background);
        np_menu_rect(101,y+3,40,30,PANEL);
        label(152,y+5,INK,background,slot_names[slot]);
        const NpMenuLabel *status=NULL;
        if(view->status==NP_SLOT_EMPTY)status=&np_slots_empty;
        else if(view->status==NP_SLOT_LEGACY)status=&np_slots_preview_unavailable;
        else if(view->status==NP_SLOT_UNREADABLE)status=&np_slots_unreadable;
        if(status)label(152,y+19,MUTED,background,status);
        if(show_disc && (view->status==NP_SLOT_READY || view->status==NP_SLOT_LEGACY))
            label(306-(int)disc_names[view->disc]->width,y+5,MUTED,background,disc_names[view->disc]);
        if(previews && view->status==NP_SLOT_READY)np_menu_preview_draw(slot,101,y+3,40,30,0,interlaced);
    }
    frame(334,154,218,164,1,EDGE,PANEL);
    if(previews && state_slots[selected].status==NP_SLOT_READY)
        np_menu_preview_draw(selected,335,interlaced?156:155,216,interlaced?160:162,1,interlaced);
    const NpMenuLabel *hint=overwrite_slot?&np_slots_overwrite:
        slot_notice==NP_SLOT_RECOVERED?&np_slots_recovered:
        slot_notice==NP_SLOT_WRONG_DISC?&np_slots_wrong_disc:&np_slots_slot_controls;
    label(320-(int)hint->width/2,342,MUTED,PANEL,hint);
}
#endif

static int draw_extended_menu(unsigned choice) {
#if NP_IGR_DISPLAY_MENU
    np_display_prepare_scanlines();
    if(choice==DISPLAY_POSITION_PREVIEW) {
        draw_position_preview();
        return 1;
    }
    if(choice>=DISPLAY_PRESET && choice<=LIBRARY_USE) {
        if(choice>=LIBRARY_PRESET)draw_library(choice);
        else if(choice>=FIT_LEFT)draw_screen_fit(choice);
        else draw_display(choice);
        return 1;
    }
#endif
#if NP_STATE_MENU
    if(slot_picker(choice) && state_slots) {
        draw_slots(choice);
        return 1;
    }
#endif
#if NP_IGR_DISC_MENU
    NpCdSwapMenuState discs;
    int have_discs=np_igr_menu_discs.read && np_igr_menu_discs.read(&discs);
    if(have_discs && choice>=DISC_ROW_FIRST && choice<DISPLAY) {
        static const NpMenuLabel *const labels[]={
            &np_menu_disc1,&np_menu_disc2,&np_menu_disc3,&np_menu_disc4
        };
        extended_panel();
        label(320-(int)np_menu_change_disc.width/2,124,INK,PANEL,&np_menu_change_disc);
        for(unsigned slot=0;slot<discs.count;++slot)
            menu_row(151+(int)slot*42,labels[slot],
                slot==discs.current && !discs.lid_open?&np_menu_inserted:NULL,
                choice==DISC_ROW_FIRST+slot);
        return 1;
    }
#endif
    unsigned choices[MAX_MENU_CHOICES];
    unsigned count=menu_choices(choices);
    if(count==2)return 0;
    extended_panel();
    logo();
    for(unsigned i=0;i<count;++i) {
        const NpMenuLabel *name=&np_menu_play,*tail=NULL;
        if(choices[i]==RETURN_TO_LAUNCHER)name=&np_menu_return;
#if NP_IGR_DISC_MENU
        if(choices[i]==CHANGE_DISC) {
            name=&np_menu_change_disc;
            tail=discs.pending?&np_menu_swapping:discs.failed?&np_menu_swap_failed:NULL;
        }
#endif
#if NP_IGR_DISPLAY_MENU
        if(choices[i]==DISPLAY)name=&np_menu_display;
#endif
#if NP_HAS_STATE_MENU
        if(choices[i]==SAVE_STATE)name=&np_menu_save_state;
        if(choices[i]==LOAD_STATE)name=&np_menu_load_state;
        if(count>4)draw_row(156+(int)i*29,26,name,tail,choice==choices[i]);
        else
#endif
        menu_row(161+(int)i*40,name,tail,choice==choices[i]);
    }
#if NP_HAS_STATE_MENU
    int note_y=count>4?336:count==4?329:302;
#else
    int note_y=count==4?329:302;
#endif
    label(320-(int)np_menu_note.width/2,note_y,MUTED,PANEL,&np_menu_note);
    return 1;
}
#endif

void np_igr_menu_draw(void) {
#ifndef NP_MENU_TEST
    const float scale=np_menu_y_scale();
    /* SMODE2.INT is latched by the native menu's video setup. */
    field_scale=(MENU_GIF_WORD(0x70003280)&1u) && scale>=0.5f && scale<=2.0f?scale:0;
#endif
    unsigned choice=np_menu_selection();
#if NP_IGR_DISC_MENU || NP_IGR_DISPLAY_MENU || NP_HAS_STATE_MENU
    if(draw_extended_menu(choice))return;
    if(choice>=CHANGE_DISC)choice=KEEP_PLAYING;
#endif
    np_menu_rect(64,94,512,228,PANEL);
    frame(65,95,510,226,2,EDGE,PANEL);
    logo();
    label(320-(int)np_menu_note.width/2,188,MUTED,PANEL,&np_menu_note);
    for(unsigned i=0;i<2;++i) {
        int x=i?332:104;
        uint32_t background=choice==i?HIGHLIGHT:PANEL;
        const NpMenuLabel *text=i?&np_menu_play:&np_menu_return;
        frame(x,238,204,52,2,choice==i?ACCENT:EDGE,background);
        label(x+102-(int)text->width/2,264-(int)text->height/2,
            choice==i?INK:MUTED,background,text);
    }
}
