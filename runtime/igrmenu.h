/* Fingerprinted native-menu presentation and button mapping only. */
#ifndef NP_IGR_MENU_H
#define NP_IGR_MENU_H
#include "psxcore_patch.h"
#include <string.h>
static const char *np_runtime_igr_menu_plan(const void *image,size_t bytes,
    const NpElf *elf,uintptr_t draw,uintptr_t input,uintptr_t loader_end,NpPatchSet *set) {
    const uint32_t addresses[]={0x226768,0x2264f4,0x22651c,0x2264c0};
    const uint32_t expected[][2]={
        {0x27bdffc0,0x0000202d},{0x30620020,0},{0x30620040,0},{0x2604a980,0x8c830000}
    };
    const unsigned lengths[]={8,4,4,8};
    unsigned count=input?4:3;
    if(input && (input<0x84000 || input>=loader_end || input==draw || (input&3)))
        return "igr-menu-disc-input-layout";
    if(!image || !elf || !set || !elf->count || elf->count>8 ||
       set->count>NP_PATCH_LIMIT-count)return "igr-menu-input";
    if(draw<0x84000 || draw>=loader_end || loader_end>0xe0000 || (draw&3))return "igr-menu-layout";
    for(unsigned i=0;i<count;++i) {
        unsigned hits=0;
        for(unsigned j=0;j<elf->count;++j) {
            const NpSegment *s=&elf->segments[j];
            if(addresses[i]>=s->address && (uint64_t)addresses[i]+lengths[i]<=(uint64_t)s->address+s->filesz) {
                uint64_t off=(uint64_t)s->offset+addresses[i]-s->address;
                if(off+lengths[i]>bytes || memcmp((const unsigned char *)image+(size_t)off,expected[i],lengths[i]))return "igr-menu-expected";
                for(unsigned k=0;k<elf->count;++k)if(k!=j && off<(uint64_t)elf->segments[k].offset+elf->segments[k].filesz &&
                    elf->segments[k].offset<off+lengths[i])return "igr-menu-file-alias";
                ++hits;
            }
        }
        if(hits!=1)return "igr-menu-segment";
        for(unsigned j=0;j<set->count;++j) {
            const NpPatch *p=&set->items[j];
            if(addresses[i]<(uint64_t)p->address+p->length && p->address<(uint64_t)addresses[i]+lengths[i])return "igr-menu-overlap";
        }
    }
    NpPatchSet candidate=*set;
    const uint32_t replacement[][2]={
        {0x08000000u|((uint32_t)draw>>2),0},{0x30620040,0},{0x30620020,0},
        {0x08000000u|((uint32_t)input>>2),0}
    };
    for(unsigned i=0;i<count;++i) {
        const char *error=np_patch_add(&candidate,addresses[i],expected[i],replacement[i],lengths[i]);
        if(error)return error;
    }
    *set=candidate;return NULL;
}
#if NP_IGR_DISPLAY_MENU
static const char *np_runtime_igr_display_plan(uintptr_t mode,uintptr_t buffer,
    uintptr_t prepare,uintptr_t position,uintptr_t loader_end,NpPatchSet *set) {
    /* The native 28-slot LRU covers TBP 0x2400 through 0x3fff.
     * Keep 24 slots: change its initialization, victim, move and
     * all four invalidation loops together. */
    static const uint32_t cache[][3]={
        {0x221698,0x24053f00,0x24053b00},
        {0x2216b8,0x2c82001c,0x2c820018},
        {0x220e00,0x26240210,0x26240200},
        {0x220e10,0x963e0212,0x963e0202},
        {0x220e2c,0x2406006c,0x2406005c},
        {0x2238b0,0x2ca2001c,0x2ca20018},
        {0x2256b8,0x2cc2001c,0x2cc20018},
        {0x225c58,0x2cc2001c,0x2cc20018},
        {0x2289c0,0x2ca2001c,0x2ca20018}
    };
    const unsigned cache_patches=sizeof(cache)/sizeof(*cache);
    if(!set || set->count>NP_PATCH_LIMIT-4-cache_patches || loader_end>0xe0000 ||
       mode<0x84000 || mode>=loader_end || buffer<0x84000 || buffer>=loader_end ||
       prepare<0x84000 || prepare>=loader_end || prepare==mode || prepare==buffer ||
       position<0x84000 || position>=loader_end || position==mode || position==buffer || position==prepare ||
       mode==buffer || ((mode|buffer|prepare|position)&3))return "igr-display-layout";

    /* The full POPS checksum has already passed. np_patch_apply checks
     * the native instructions, file bounds and overlaps before modifying POPS. */
    const uint32_t old_mode[]={0x03e00008,0xfcc20000};
    const uint32_t new_mode[]={0x08000000u|((uint32_t)mode>>2),0};
    const uint32_t old_buffer[]={0xfcc20000,0x03e00008,0xfce20000};
    const uint32_t new_buffer[]={0x08000000u|((uint32_t)buffer>>2),0,0};
    NpPatchSet candidate=*set;
    const char *error=np_patch_add(&candidate,0x21a560,old_mode,new_mode,sizeof(old_mode));
    if(!error)error=np_patch_add(&candidate,0x21a1c4,old_buffer,new_buffer,sizeof(old_buffer));
    /* Same EE render thread as the popup. Retry a saved mask when a native
     * packed GIF packet is ready, including launches that never open Display. */
    const uint32_t old_prepare=0x0c0898e8;
    const uint32_t new_prepare=0x0c000000u|((uint32_t)prepare>>2);
    if(!error)error=np_patch_add(&candidate,0x22893c,&old_prepare,&new_prepare,sizeof(old_prepare));
    const uint32_t old_position[]={0x0c085120u,0xac400010u};
    const uint32_t new_position[]={0x0c000000u|((uint32_t)position>>2),0xac400010u};
    if(!error)error=np_patch_add(&candidate,0x228a7c,old_position,new_position,sizeof(old_position));
    for(unsigned i=0;i<cache_patches && !error;++i)
        error=np_patch_add(&candidate,cache[i][0],&cache[i][1],&cache[i][2],sizeof(uint32_t));
    if(!error)*set=candidate;
    return error;
}
#endif
#endif
