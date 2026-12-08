/* Original LUNA return panel. Uses the pinned POPS sprite submission path;
 * no GS reset, display-mode change, input polling or independent DMA owner. */
#include <stdint.h>
#include <stddef.h>
#include "menu_art.h"
#ifndef NP_MENU_TEST
#include "igrloader_config.h"
#endif
#if NP_IGR_DISC_MENU
#include "../cdswap.h"
#include "menu_disc_art.h"

NpCdSwapMenuBindings np_igr_menu_discs;

enum {
    RETURN_TO_LAUNCHER=0,
    KEEP_PLAYING=1,
    CHANGE_DISC=2,
    DISC_ROW_FIRST=3,
    CANCEL=0x20,
    CONFIRM=0x40,
    PREVIOUS=0x9000,
    NEXT=0x6000
};

/* POPS sets its menu choice to KEEP_PLAYING each time it enters state 1. */
uint32_t np_igr_menu_buttons(volatile uint32_t *menu) {
    uint32_t buttons=menu[0];
    unsigned choice=menu[5];
    NpCdSwapMenuState discs;
    if(!np_igr_menu_discs.read || !np_igr_menu_discs.read(&discs)) {
        if(choice>=CHANGE_DISC)menu[5]=KEEP_PLAYING;
        return buttons;
    }
    if(choice<DISC_ROW_FIRST) {
        if(buttons&CANCEL)return CANCEL;
        if(buttons&PREVIOUS) {
            if(choice==RETURN_TO_LAUNCHER)menu[5]=CHANGE_DISC;
            else if(choice==CHANGE_DISC)menu[5]=KEEP_PLAYING;
        }else if(buttons&NEXT) {
            if(choice==KEEP_PLAYING)menu[5]=CHANGE_DISC;
            else if(choice==CHANGE_DISC)menu[5]=RETURN_TO_LAUNCHER;
        }else if(buttons&CONFIRM) {
            if(choice!=CHANGE_DISC)return CONFIRM;
            if(!discs.pending)menu[5]=DISC_ROW_FIRST+(discs.current+1)%discs.count;
        }
        return 0;
    }

    unsigned slot=choice-DISC_ROW_FIRST;
    if(buttons&CANCEL || slot>=discs.count)menu[5]=CHANGE_DISC;
    else if(buttons&PREVIOUS) {
        if(slot>0)--menu[5];
    }else if(buttons&NEXT) {
        if(slot+1<discs.count)++menu[5];
    }else if(buttons&CONFIRM && np_igr_menu_discs.request(slot)) {
        /* Native Keep Playing fades out and restores gameplay before insertion. */
        menu[5]=KEEP_PLAYING;
        return CONFIRM;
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
static uint32_t blend(uint32_t foreground,uint32_t background,unsigned coverage) {
    uint32_t color=0x80000000u;
    for(unsigned shift=0;shift<24;shift+=8) {
        unsigned f=(foreground>>shift)&255u,b=(background>>shift)&255u;
        color|=((f*coverage+b*(3-coverage)+1)/3)<<shift;
    }
    return color;
}
static void label(int x,int y,uint32_t foreground,uint32_t background,const NpMenuLabel *text) {
    for(unsigned i=0;i<text->count;++i) {
        const NpMenuRun *r=&text->runs[i];
        np_menu_rect(x+r->x,y+r->y,r->w,r->h,blend(foreground,background,r->coverage));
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
        np_menu_rect(231+x,126+y,right-x,bottom-y,RGB(255,255,255));
    }
}
#if NP_IGR_DISC_MENU
static void menu_row(int y,const NpMenuLabel *text,const NpMenuLabel *tail,int selected) {
    uint32_t background=selected?HIGHLIGHT:PANEL;
    np_menu_rect(108,y,424,35,selected?ACCENT:EDGE);
    np_menu_rect(109,y+1,422,33,background);
    label(122,y+(35-(int)text->height)/2,selected?INK:MUTED,background,text);
    if(tail)label(518-(int)tail->width,y+(35-(int)tail->height)/2,MUTED,background,tail);
}

static int draw_disc_menu(unsigned choice) {
    NpCdSwapMenuState discs;
    if(!np_igr_menu_discs.read || !np_igr_menu_discs.read(&discs))return 0;
    static const NpMenuLabel *const disc_labels[]={
        &np_menu_disc1,&np_menu_disc2,&np_menu_disc3,&np_menu_disc4
    };
    np_menu_rect(64,94,512,260,PANEL);
    np_menu_rect(65,95,510,258,EDGE);
    np_menu_rect(67,97,506,254,PANEL);
    if(choice<DISC_ROW_FIRST) {
        logo();
        menu_row(171,&np_menu_play,NULL,choice==KEEP_PLAYING);
        menu_row(214,&np_menu_change_disc,discs.pending?&np_menu_swapping:
            discs.failed?&np_menu_swap_failed:NULL,choice==CHANGE_DISC);
        menu_row(257,&np_menu_return,NULL,choice==RETURN_TO_LAUNCHER);
        label(320-(int)np_menu_note.width/2,309,MUTED,PANEL,&np_menu_note);
        return 1;
    }

    label(320-(int)np_menu_change_disc.width/2,124,INK,PANEL,&np_menu_change_disc);
    for(unsigned slot=0;slot<discs.count;++slot)
        menu_row(151+(int)slot*42,disc_labels[slot],
            slot==discs.current && !discs.lid_open?&np_menu_inserted:NULL,
            choice==DISC_ROW_FIRST+slot);
    return 1;
}
#endif

void np_igr_menu_draw(void) {
    unsigned choice=np_menu_selection();
#if NP_IGR_DISC_MENU
    if(draw_disc_menu(choice))return;
    if(choice>=CHANGE_DISC)choice=KEEP_PLAYING;
#endif
    np_menu_rect(64,94,512,228,PANEL);
    np_menu_rect(65,95,510,226,EDGE);
    np_menu_rect(67,97,506,222,PANEL);
    logo();
    label(320-(int)np_menu_note.width/2,188,MUTED,PANEL,&np_menu_note);
    for(unsigned i=0;i<2;++i) {
        int x=i?332:104;
        uint32_t background=choice==i?HIGHLIGHT:PANEL;
        const NpMenuLabel *text=i?&np_menu_play:&np_menu_return;
        np_menu_rect(x,238,204,52,choice==i?ACCENT:EDGE);
        np_menu_rect(x+2,240,200,48,background);
        label(x+102-(int)text->width/2,264-(int)text->height/2,
            choice==i?INK:MUTED,background,text);
    }
}
