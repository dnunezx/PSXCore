/* Dormant primitive contract. No IGR pause/return capability is provided. */
#ifndef PSXCORE_IGR_WAIT_H
#define PSXCORE_IGR_WAIT_H
#include "psxcore_patch.h"
#include <string.h>
/* After this check and the full native hash gate, a future owner may call the
 * primitive with 1..65535 native alarm units. All failure returns abort waiting;
 * uncertain completion retains resources and quarantines further calls. This
 * check does not establish live scheduling, timeout units or mutation exclusion.
 * Calls must be serialized by one owner; this primitive is not reentrant. */
extern int np_igr_wait_once(uint32_t native_alarm_units);
extern char np_igr_wait_begin[],np_igr_wait_end[];
#if NP_IGR_PROBE
/* Diagnostic phases: 0 idle, 1 attempted, 2 created, 3 alarm setup returned,
 * 4 entering wait, 5 wait returned, 6 delete returned, 7 probe returned.
 * Main and callback have separate single-writer generations. Require matching
 * even generations before/after reading each group. A callback publication
 * records its last semaphore access, not proof that its epilogue has returned.
 * Versions 5/6 reuse the checked native user-mode alarm callback and its stack.
 * Version 6 reserves an additional 640 bytes for native kernel context saving.
 * Callback publication fields remain zero; callback_last_access=1 denotes
 * this native callback selection, not an observed callback acknowledgement.
 * A bounded main stack and generation-bracketed worker and
 * native RPC/file completion reads immediately around the native wait call.
 * Tail counts do not prove device durability or a complete save-drain protocol.
 * Valid worker reads are snapshots, not full job-completion acknowledgement.
 * CP0 Count values use native units. Worker deltas are raw observations only.
 * One main-thread owner; no input reservation, pause or save-drain capability. */
typedef struct {
    uint32_t magic,version,generation,phase,attempts,native_delay;
    int32_t semaphore,alarm,create_result,alarm_result,wait_result,delete_result,result;
    uint32_t quarantined,count_before,count_after;
    uint32_t worker_waits_before,worker_wakes_before,worker_waits_after,worker_wakes_after;
    uint32_t callback_generation,callback_calls;
    int32_t signal_result;
    uint32_t callback_semaphore,count_wait_enter,count_wait_exit,count_callback,caller_sp;
    uint32_t worker_generation_before,worker_valid_before;
    uint32_t worker_generation_after,worker_valid_after;
    uint32_t callback_incoming_sp,callback_private_sp,main_private_sp,callback_last_access;
    uint32_t rpc_before,file_before,rpc_after,file_after,async_valid_before,async_valid_after;
    /* Version 7 brackets the wait with guest dispatch and serial counters. */
    uint32_t events_before,serial_before,events_after,serial_after;
    uint32_t boundary_valid_before,boundary_valid_after;
#if NP_STATE_PROBE
    uint32_t cd_before,prefetch_before,cd_after,prefetch_after;
    uint32_t cd_rpc_before,cd_rpc_after,reserved_state[2];
#endif
} NpIgrProbeObservation;
#if NP_STATE_PROBE
_Static_assert(sizeof(NpIgrProbeObservation)==224,"IGR state probe layout");
#else
_Static_assert(sizeof(NpIgrProbeObservation)==192,"IGR yield probe layout");
#endif
extern NpIgrProbeObservation np_igr_probe_observation;
extern char np_igr_probe_stack[],np_igr_probe_stack_end[];
static const char *np_runtime_igr_probe_stack_check(uintptr_t begin,uintptr_t end) {
    if(begin<0xea000 || end>0xeb000 || end<=begin || end-begin!=768 ||
       (begin&15) || (end&15))return "igr-probe-stack";
    return NULL;
}
extern char np_igr_probe_rpc_complete[],np_igr_probe_file_complete[];
static const char *np_runtime_igr_completion_plan(const void *image,size_t bytes,
    const NpElf *elf,uintptr_t begin,uintptr_t end,const uintptr_t hooks[2],NpPatchSet *set) {
    static const uint32_t context[][2]={
        {0x22fe84,0x0c08bf58},{0x22fe88,0x8e040000},{0x22fe8c,0xae000000},
        {0x22fe90,0xdfbf0020},{0x22fe94,0xdfb10010},{0x22fe98,0xdfb00000},
        {0x22fe9c,0x03e00008},{0x22fea0,0x27bd0030},
        {0x230f48,0xac620000},{0x230f50,0xdfbf0020},{0x230f5c,0xdfbf0020},
        {0x230f60,0x03e00008},{0x230f64,0x27bd0030}};
    if(!image || !elf || !hooks || !set || !elf->count || elf->count>8 ||
       set->count>NP_PATCH_LIMIT-2)return "igr-completion-input";
    if(begin<0xea000 || end<=begin || end>0xeb000 || (begin&15) || (end&3))
        return "igr-completion-resident";
    if(hooks[0]==hooks[1])return "igr-completion-hook";
    for(unsigned i=0;i<2;++i)if(hooks[i]<begin || hooks[i]>=end || (hooks[i]&3))
        return "igr-completion-hook";
    for(unsigned i=0;i<sizeof(context)/sizeof(context[0]);++i) {
        unsigned matches=0;
        for(unsigned j=0;j<elf->count;++j) {
            const NpSegment *s=&elf->segments[j];
            if(context[i][0]>=s->address && (uint64_t)context[i][0]+4<=(uint64_t)s->address+s->filesz) {
                uint64_t off=(uint64_t)s->offset+context[i][0]-s->address;
                uint32_t word;
                if(off+4>bytes)return "igr-completion-file-bounds";
                memcpy(&word,(const unsigned char *)image+(size_t)off,4);
                if(word!=context[i][1])return "igr-completion-expected";
                ++matches;
            }
        }
        if(matches!=1)return "igr-completion-segment";
        for(unsigned j=0;j<set->count;++j) {
            const NpPatch *p=&set->items[j];
            if(context[i][0]<(uint64_t)p->address+p->length &&
               p->address<(uint64_t)context[i][0]+4)return "igr-completion-overlap";
        }
    }
    NpPatchSet candidate=*set;
    const uint32_t sites[2]={0x22fe9c,0x230f60};
    for(unsigned i=0;i<2;++i) {
        const uint32_t expected[2]={0x03e00008,0x27bd0030};
        const uint32_t replacement[2]={0x08000000u|((uint32_t)hooks[i]>>2),0x27bd0030};
        const char *error=np_patch_add(&candidate,sites[i],expected,replacement,8);
        if(error)return error;
    }
    *set=candidate;
    return NULL;
}
#endif
static const char *np_runtime_igr_wait_check(const void *image,size_t bytes,
    const NpElf *elf,uintptr_t begin,uintptr_t end,const NpPatchSet *set) {
    static const uint32_t stubs[5][2]={{0x22e820,0x24030040},{0x22e830,0x24030041},
        {0x22e5a0,0x240300fc},{0x22e860,0x24030044},{0x22e850,0x2403ffbd}};
    static const uint32_t callback[9]={0x27bdfff0,0xffbf0000,0x0c08ba14,
        0x00c0202d,0x0000000f,0x42000038,0xdfbf0000,0x03e00008,0x27bd0010};
    if(!image || !elf || !set || !elf->count || elf->count>8 || set->count>NP_PATCH_LIMIT)
        return "igr-wait-input";
#if NP_IGR_PROBE
    const uintptr_t low=0xea000,high=0xeb000;
#elif NP_STATE_MENU
    const uintptr_t low=0x84000,high=0xe0000;
#else
    const uintptr_t low=0xf8000,high=0xff000;
#endif
    if(begin<low || end<=begin || end>high || (begin&15) || (end&3))
        return "igr-wait-resident";
    unsigned words=29;
#if NP_STATE_PROBE || NP_STATE_MENU
    /* Native nonblocking sector-client status query; it only uses a0/a1/v0/v1. */
    static const uint32_t rpc_status[15]={
        0x8c850000,0x10a00009,0,0x8c830004,0x8ca20018,
        0x14620005,0,0x8ca20010,0x30420001,0x14400003,
        0,0x03e00008,0x0000102d,0x03e00008,0x24020001
    };
    static const uint32_t checkpoint_helpers[][2]={
        {0x200180,0x3c040086},{0x200188,0x24845940},{0x200194,0x0000000c},
        {0x201fc0,0x27bdffd0},{0x201fe4,0x26723a18},{0x20202c,0x24050100},
        {0x201f9c,0x24020001},{0x201fa0,0xac6402d0},
        {0x21a578,0xffb00000},{0x21a808,0x27bdffd0},{0x21a864,0x8cc22290},
        {0x21a9a0,0x27bdffe0},{0x21a9e8,0x8e022288},{0x21ac40,0x27bdfff0},
        {0x21acb4,0xac820000},{0x21ad14,0xae022288},{0x21ad70,0x27bdffc0},
        {0x21ae60,0xac722140},{0x21ae64,0xac752288},
        {0x22185c,0xaca3223c},{0x221910,0x34630020},
        {0x22195c,0x14400009},{0x2219d4,0x14400009},
        {0x221b3c,0xac9222a8},{0x221da0,0xac4022ac},
        {0x21b18c,0x24a5cd68},{0x21b190,0x0c08b940},{0x21b194,0x24040002},
        {0x21cd68,0x27bdfff0},{0x21cda8,0x8e042b1c},{0x21cdb0,0x8e042b1c},
        {0x213e0c,0x24840350},{0x213e18,0x24060d50},{0x210c84,0x24500350},
        {0x210bcc,0x0200202d},{0x210c04,0x0200202d},{0x210c28,0x24040020},
        {0x2140bc,0xafa30000},{0x214130,0xaf8288a8},{0x214504,0xffb00000},
        {0x2147b0,0xac700004},{0x2147b8,0xac760000},{0x2147bc,0xaf9388c8},
        {0x200da4,0x3c100050},{0x200da8,0x261032c8},{0x200e0c,0x1440fffa},
        {0x201008,0x8f8380a0},{0x201088,0x8f83882c},{0x20110c,0xae13000c},
        {0x201118,0xae020008},{0x2011d8,0x8f8280b4},{0x201234,0x03e00008},
        {0x209f80,0x8f828840},{0x209f9c,0xaf828840},{0x20e664,0x24040002},
        {0x20e6a0,0x27bdfff0},{0x20e7f8,0x8f828880},
        {0x20ed18,0x0c080422},{0x20ef50,0xaf828890},
        {0x2101b4,0x0c08c0cc},{0x21024c,0xaf908228},{0x210368,0x3c02005a},
        {0x20afc8,0x27bdfff0},{0x20afe4,0x30620040},{0x20afec,0x8e04001c},
        {0x20b010,0xae020000},{0x20b064,0x8e070004},{0x20b080,0xae04000c},
        {0x20b094,0xae080010},{0x20b124,0x24a5afc8},{0x20b134,0xae020018},
        {0x20b340,0x26106d30},{0x20b36c,0xae020000},{0x20b378,0x26100020},
        {0x20a170,0x27bdffc0},{0x20a198,0x26d26c08},{0x20a24c,0xac650074},
        {0x20a264,0x24040003},{0x20a280,0xacb30008},{0x20a2ec,0xac40008c},
        {0x20acb0,0xae0200ac},{0x20adf0,0x27bdffe0},
        {0x20ae10,0xae220020},{0x20ae24,0x8e230120},{0x20ae98,0xae2200ac},
        {0x21c544,0x8e232270},{0x21c550,0x8e29226c},{0x21c554,0x8e252260},
        {0x21c610,0x8e022264},{0x21c648,0x00431025},{0x21c654,0x8e242b14},
        {0x21c880,0xae4222bc},{0x21a4f8,0x3c057000},{0x21a508,0xdca22188},
        {0x21a548,0x8c830000},{0x21a554,0xa0a32189},{0x21a564,0xfcc20000},
        {0x20aed8,0x00041040},{0x20aeec,0xac256c80},
        {0x20a530,0x8c620000},{0x20a534,0x0040f809},{0x20a598,0xac650010},
        {0x20a59c,0xae420000},{0x20a5a8,0xae040000},{0x20a5b4,0x24a5a170},
        {0x20a5bc,0x0280302d},{0x20a5c4,0xac620000},
        {0x2136b0,0x30a2ffff},{0x21378c,0x8c440270},{0x2137c0,0x0c082780},
        {0x213844,0xac830270},{0x213bb8,0xac620270},{0x213c3c,0xa4930274},
        {0x213e7c,0x24040004},{0x213e84,0x24a536b0},
        {0x231358,0x27bdfeb0},{0x2314fc,0x0c08c0cc},
        {0x2315e0,0x27bdff60},{0x2316b4,0x24050001},
        {0x231998,0x27bdff20},{0x231b50,0x24050002},
        {0x231c08,0x27bdff20},{0x231e0c,0x24050003},
        {0x20c020,0x0260202d},{0x20c080,0x26040002},{0x2289e0,0x27bdffd0},
        {0x2289f4,0x00a0902d},{0x228a0c,0x92620000}
    };
    words+=sizeof(rpc_status)/sizeof(rpc_status[0]);
    words+=sizeof(checkpoint_helpers)/sizeof(checkpoint_helpers[0]);
#endif
    for(unsigned n=0;n<words;++n) {
        uint32_t address,expected;
        if(n<20) {
            unsigned word=n%4;
            address=stubs[n/4][0]+word*4;
            expected=word==0?stubs[n/4][1]:word==1?0x0000000c:word==2?0x03e00008:0;
        }
#if NP_STATE_PROBE || NP_STATE_MENU
        else if(n>=44) {
            address=checkpoint_helpers[n-44][0];expected=checkpoint_helpers[n-44][1];
        } else if(n>=29) {address=0x230520+(n-29)*4;expected=rpc_status[n-29];}
#endif
        else {address=0x238468+(n-20)*4;expected=callback[n-20];}
        unsigned matches=0;
        for(unsigned j=0;j<elf->count;++j) {
            const NpSegment *s=&elf->segments[j];
            if(address>=s->address && (uint64_t)address+4<=(uint64_t)s->address+s->filesz) {
                uint64_t offset=(uint64_t)s->offset+address-s->address;
                uint32_t word;
                if(offset+4>bytes)return "igr-wait-file-bounds";
                memcpy(&word,(const unsigned char *)image+(size_t)offset,4);
                if(word!=expected)return "igr-wait-expected";
                ++matches;
            }
        }
        if(matches!=1)return "igr-wait-segment";
        for(unsigned j=0;j<set->count;++j) {
            const NpPatch *p=&set->items[j];
            if(address<(uint64_t)p->address+p->length && p->address<(uint64_t)address+4)
                return "igr-wait-overlap";
        }
    }
    return NULL;
}
#endif
