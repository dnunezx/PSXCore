/* Opt-in checkpoint for the synthetic PS1 test disc. */
#include "state_probe.h"
#include "psxcore_file.h"
#include <stddef.h>
#ifndef NEWLIB_PORT_AWARE
#define NEWLIB_PORT_AWARE
#endif
#include <io_common.h>

#define NP_HAS_STATE_MENU (NP_STATE_BENCH || NP_STATE_MENU)

#define PROBE_CODE __attribute__((section("._psxcore_state_probe.text")))
#define PROBE_DATA __attribute__((section("._psxcore_state_probe.data")))
#define PROBE_CD_CODE __attribute__((section("._psxcore_state_probe_cd.text"),noinline))
#define PROBE_CD_DATA __attribute__((section("._psxcore_state_probe_cd.data")))
#define PROBE_TIMER_CODE __attribute__((section("._psxcore_state_probe_timer.text"),noinline))
#define PROBE_TIMER_DATA __attribute__((section("._psxcore_state_probe_timer.data")))
#define PROBE_DMA_CODE __attribute__((section("._psxcore_state_probe_dma.text"),noinline))
#define PROBE_DMA_DATA __attribute__((section("._psxcore_state_probe_dma.data")))
#define PROBE_SPU_DMA_CODE __attribute__((section("._psxcore_state_probe_spu_dma.text"),noinline))
#define PROBE_SPU_DMA_DATA __attribute__((section("._psxcore_state_probe_spu_dma.data")))
#define PROBE_FILE_CODE __attribute__((section("._psxcore_state_probe_file.text"),noinline))
#define PROBE_FILE_DATA __attribute__((section("._psxcore_state_probe_file.data")))
#define PROBE_FILE_RODATA __attribute__((section("._psxcore_state_probe_file.rodata")))
#define PROBE_REAL_CODE __attribute__((section("._psxcore_state_probe_real.text"),noinline))
#define PROBE_REAL_DATA __attribute__((section("._psxcore_state_probe_real.data")))
#define HALF(address) (*(volatile uint16_t *)(uintptr_t)(address))
#define BYTE(address) (*(volatile uint8_t *)(uintptr_t)(address))
#define WORD(address) (*(volatile uint32_t *)(uintptr_t)(address))

enum {
    PS1_RAM=0x01000000,
    PS1_RAM_WORDS=0x200000/4,
    PS1_CPU=0x70000000,
    PS1_SCRATCH_WORDS=0x400/4,
    CPU_PREFIX_WORDS=0x110/4, /* PC, execution flags, HI/LO, GPRs and COP0. */
    CPU_GTE_WORDS=0x100/4,
    PS1_SCRATCH=0x5f800000, /* POPS TLB alias, backed by EE RAM. */
    PS1_GTE=0x700001b0,
    PS1_SPU_RAM=0x007ab980,
    PS1_SPU_RAM_WORDS=0x80000/4,
    PS1_SPU_STATE=0x70000350,
    PS1_SPU_STATE_WORDS=0xd50/4, /* Native SPU initializer clears this entire region. */
    PCM_RING_POINTER=0x00502f18,
    PCM_RING_STATE=0x00850970,
    PCM_RING_FRAMES=2048,
    PCM_RECOVERY=0x005028bc,
    PCM_STEP=0x00502f28,
    PCM_RESAMPLER=0x00502f30,
    PCM_DMA_FRAMES=256,
    AUDIO_CAPTURE_BASE=0x01ed0000,
    AUDIO_CAPTURE_FRAMES=4096,
    FILE_CHUNK=16384,
    FILE_TRANSFER_BUFFER=NP_STATE_BUFFER_END-FILE_CHUNK,
    POLLED_DISC_CLIENT=0x005a91c0,
    CD_WORKER_LBA=0x00502898,
    EVENT_FREE=0x00502e94, EVENT_HEAD=0x00502e98, EVENT_DISPATCH=0x00502ea0,
    EVENT_POOL=0x005032c8, EVENT_COUNT=64, EVENT_SIZE=24,
    PS1_I_STAT=0x00502eb0, PS1_I_MASK=0x00502eb4, PS1_CD_IRQ=4,
    TIMER0_BASE=0x00506d30, TIMER2_BASE=0x00506d70, TIMER2_EVENT=TIMER2_BASE+24, TIMER2_LINE=6,
    TIMER2_IRQ=1u<<TIMER2_LINE, TIMER2_CALLBACK=0x20afc8,
    TIMER2_SHIFT=3, TIMER2_ONESHOT_TARGET_DIV8=0x218,
    DMA_CHANNELS=0x00506c08, DMA_GPU_REGS=0x00506c28, DMA_GPU_CHCR=DMA_GPU_REGS+8,
    DMA_DPCR=0x00506c78, DMA_DICR=0x00506c7c, DMA_GPU_PRIORITY=0xf00u,
    DMA_GPU_IRQ_CONFIG=0x00840000u, DMA_GPU_IRQ_FLAG=1u<<26,
    DMA_BUSY=1u<<24, DMA_GPU_LINKED=DMA_BUSY|0x401u, DMA_IRQ=1u<<3,
    DMA_GPU_EVENT=0x00506cb4, DMA_GPU_INTERNAL=DMA_GPU_EVENT+4,
    DMA_GPU_ACTIVE=0x00506cc4, DMA_GPU_CYCLES=0x00506d28,
    DMA_GPU_PUMP_CALLBACK=0x20adf0,
    DMA_SPU_CHANNEL=4, DMA_SPU_REGS=0x00506c48, DMA_SPU_CHCR=DMA_SPU_REGS+8,
    DMA_SPU_HANDLER=0x00506ce0, DMA_SPU_EVENT=0x00506ce4, DMA_SPU_INTERNAL=DMA_SPU_EVENT+4,
    DMA_SPU_PRIORITY=0xf0000u, DMA_SPU_IRQ_CONFIG=0x00900000u, DMA_SPU_IRQ_FLAG=1u<<28,
    DMA_SPU_WRITE=DMA_BUSY|0x201u, DMA_SPU_COPY=0x2136b0, DMA_COMPLETION_CALLBACK=0x20a170,
    SPU_TRANSFER_ADDRESS=PS1_SPU_STATE+0x1a6, SPU_CONTROL=PS1_SPU_STATE+0x1aa,
    SPU_TRANSFER_CURSOR=PS1_SPU_STATE+0x270, SPU_TRANSFER_FIFO_COUNT=PS1_SPU_STATE+0x278,
    SPU_IRQ=1u<<9,
    GPU_DMA_COST=0x70003350, GPU_DMA_QUOTA=0x7000335c, GPU_PARSER_OPCODE=0x700033ac,
    GPU_PACKET_IDLE=(1u<<26)|(1u<<28), GPU_NO_LINK=0x00ffffffu,
    CD_REGISTERS=0x00502ee8, CD_IRQ_FLAGS=0x00502eea, CD_IRQ_LATCH=0x00502ef0,
    CD_READ_EVENT=0x00502f00, CD_PLAY_EVENT=0x00502f04,
    CD_CONTROLLER=0x0059c200, CD_READ_LBA=0x0059c204,
    CD_RESPONSES=0x0059d498, CD_DEFERRED=0x0059d5d8,
    CD_CACHE=0x0059f680, CD_CACHE_BYTES=0x9740,
    CD_ACK_CALLBACK=0x20e6a0, CD_RESPONSE_CALLBACK=0x20e718,
    CD_READ_CALLBACK=0x20e7f8,
    CD_RAW_BYTES=2352,
    GPU_DISPLAY_HSTART=0x700032a4,
    GPU_DISPLAY_VSTART=0x700032a8,
    GPU_DISPLAY_HSPAN=0x700032ac,
    GPU_DISPLAY_VSPAN=0x700032b0,
    GPU_DISPLAY_X=0x700032b4,
    GPU_DISPLAY_Y=0x700032b8,
    GPU_DISPLAY_MODE=0x70003398,
    GPU_DISPLAY_DIRTY=0x7000339c,
    GPU_STATUS=0x7000332c, GS_PMODE_ALPHA=0x70003279,
    GS_SCANOUT_MODE=0x70003280, IGR_MENU_ACTIVE=0x70003738,
    GPU_COMMAND_SOURCE=0x70003360,
    GPU_CONTROL_PENDING=0x7000336c,
    GPU_TRANSFER_WORDS=0x70003378,
    GPU_DMA_DIRECTION_MASK=3u<<29,
    GPU_DRAW_MASK=3u<<11,
    GS_BLEND_SAVED=1u<<21, GS_BLEND_VISIBLE=1u<<22,
    GPU_DISPLAY_DISABLED=1u<<23,
    GPU_DISPLAY_DIRTY_MASK=0x1e0u,
    GPU_READY_TO_READ=1u<<27,
    VRAM_WIDTH=1024,
    VRAM_HEIGHT=512,
    VRAM_STRIP_HEIGHT=128,
    VRAM_STRIP_WORDS=VRAM_WIDTH*VRAM_STRIP_HEIGHT/2,
    VRAM_STRIPS=VRAM_HEIGHT/VRAM_STRIP_HEIGHT
};

typedef struct {
    uint32_t upload[4];
    uint32_t pixels[VRAM_STRIP_WORDS];
} NpVramStrip;

typedef struct {
    uint32_t delay, argument;
} NpCdSavedEvent;

typedef struct {
    uint32_t registers[(CD_READ_EVENT-CD_REGISTERS)/4];
    uint32_t controller[(CD_DEFERRED+8*8-CD_CONTROLLER)/4];
    uint32_t cache[CD_CACHE_BYTES/4];
    uint32_t irq, has_ack;
    NpCdSavedEvent read, ack;
} NpCdCheckpoint;

typedef struct {
    uint32_t mode, target, count, elapsed, shift;
    uint32_t delay;
} NpTimerCheckpoint;

typedef struct {
    uint32_t registers[3], internal[4], cycles[2];
    uint32_t priority, irq_config, source, cost, quota, raster_cost, delay;
} NpGpuDmaCheckpoint;

typedef struct {
    uint32_t registers[3], internal[4];
    uint32_t priority, irq_config, delay;
} NpSpuDmaCheckpoint;

typedef struct {
    uint32_t ram[PS1_RAM_WORDS];
    uint32_t cpu[CPU_PREFIX_WORDS];
    uint32_t gte[CPU_GTE_WORDS];
    uint32_t scratch[PS1_SCRATCH_WORDS];
    uint32_t spu_ram[PS1_SPU_RAM_WORDS];
    uint32_t spu_state[PS1_SPU_STATE_WORDS];
    uint32_t pcm_ring[PCM_RING_FRAMES], pcm_cursor[3], pcm_resampler[3];
    uint32_t pcm_pointer, pcm_recovery, pcm_step, pcm_ramp;
    uint32_t gpu_status;
    uint32_t display_commands[4]; /* GP1 mode, origin and horizontal/vertical ranges. */
    NpCdCheckpoint cd;
    NpTimerCheckpoint timer;
    NpGpuDmaCheckpoint dma;
    NpSpuDmaCheckpoint spu_dma;
    _Alignas(128) NpVramStrip vram[VRAM_STRIPS];
} NpTestCheckpoint;

typedef struct {
    uint32_t mixed_count, output_count;
    uint32_t mixed[AUDIO_CAPTURE_FRAMES], output[AUDIO_CAPTURE_FRAMES];
} NpTestAudioSpan;
typedef struct {
    uint32_t active, checkpoint_queued;
    NpTestAudioSpan span[3]; /* Reference, changed note, restored continuation. */
} NpTestAudioObservation;
_Static_assert(sizeof(NpTestCheckpoint)<=AUDIO_CAPTURE_BASE-NP_STATE_BUFFER_BASE &&
    sizeof(NpTestAudioObservation)<=FILE_TRANSFER_BUFFER-AUDIO_CAPTURE_BASE,
    "checkpoint and audio trace exceed reserved EE memory");
static volatile NpTestAudioObservation *const audio_trace=(void *)(AUDIO_CAPTURE_BASE|0x20000000u);
#if NP_STATE_MENU
static volatile uint32_t *menu_audio_records PROBE_DATA;
static volatile uint32_t *menu_dma_raster_cost PROBE_DATA;
static NpStateMenuIdentity menu_identity PROBE_DATA;
static NpStateMenuDiscSlot menu_current_disc PROBE_DATA;
static unsigned library_active_disc PROBE_DATA;
#define np_audio_records menu_audio_records
#define np_dma_raster_cost (*menu_dma_raster_cost)
#elif NP_AUDIO_GAP_DECLICK
extern volatile uint32_t np_audio_records[];
#endif
static NpTestCheckpoint *const checkpoint=(void *)(uintptr_t)NP_STATE_BUFFER_BASE;
static unsigned slot_type PROBE_DATA=0;
static unsigned audio_observation_enabled PROBE_DATA=0;

typedef struct {
    uint32_t frame, armed, first_visible;
} NpStateDisplayObservation;
_Static_assert(sizeof(NpStateDisplayObservation)==12,"display observation layout");
NpStateDisplayObservation np_state_display_observation PROBE_DATA;
#define DISPLAY_OBSERVATION ((volatile NpStateDisplayObservation *) \
    ((uintptr_t)&np_state_display_observation|0x20000000u))

static volatile NpStateTestMailbox *const mailbox =
    (void *)(uintptr_t)(PS1_RAM+NP_STATE_TEST_RAM_OFFSET);
static int (*const rpc_active)(const void *)=(void *)0x230520u;
static void (*const invalidate_translations)(void)=(void *)0x201fc0u;

static inline __attribute__((always_inline)) unsigned disc_busy(void) {
    return WORD(EVENT_DISPATCH) || WORD(CD_WORKER_LBA)!=UINT32_MAX;
}

static inline __attribute__((always_inline)) void finish(int32_t result) {
    mailbox->result=result;
    __asm__ volatile("sync" ::: "memory");
    mailbox->command=0;
}

static PROBE_CODE void copy_words(volatile uint32_t *destination,
    const volatile uint32_t *source,unsigned words) {
    for(unsigned i=0;i<words;++i)destination[i]=source[i];
}

#define COPY_FROM(region,address) copy_words(checkpoint->region, \
    (const volatile uint32_t *)(uintptr_t)(address), \
    sizeof(checkpoint->region)/sizeof(checkpoint->region[0]))
#define COPY_TO(region,address) copy_words((volatile uint32_t *)(uintptr_t)(address), \
    checkpoint->region,sizeof(checkpoint->region)/sizeof(checkpoint->region[0]))

typedef struct {
    uint32_t stage, lba, rpc_at_save, worker_at_save, drain_waits;
    uint32_t worker_after_drain, rpc_after_drain, read_delay, ack_delay;
    uint32_t original_irq, original_lba, restored_irq, restored_lba;
} NpCdObservation;

volatile NpCdObservation np_state_cd_observation PROBE_CD_DATA;

extern int np_igr_wait_once(unsigned delay);
static uint32_t (*const event_now)(void)=(void *)0x201008u;
static uint32_t (*const schedule_event)(uint32_t,uint32_t,uint32_t)=(void *)0x201088u;
static void (*const cancel_event)(uint32_t)=(void *)0x2011d8u;
static void (*const assert_irq)(unsigned)=(void *)0x209f80u;

PROBE_CD_CODE void np_state_cd_assert_irq(unsigned line) {
    if((BYTE(CD_IRQ_FLAGS)&7u)==1) {
        volatile NpCdObservation *const observation=&np_state_cd_observation;
        if(observation->stage==1) {
            if(!observation->original_irq++)observation->original_lba=WORD(CD_READ_LBA);
        } else if(observation->stage==2) {
            if(!observation->restored_irq++)observation->restored_lba=WORD(CD_READ_LBA);
        }
    }
    assert_irq(line);
}

static PROBE_CD_CODE unsigned valid_event(uint32_t event) {
    return event>=EVENT_POOL && event<EVENT_POOL+EVENT_COUNT*EVENT_SIZE &&
           (event-EVENT_POOL)%EVENT_SIZE==0;
}

static PROBE_CD_CODE int event_pending(uint32_t target) {
    uint32_t event=WORD(EVENT_HEAD);
    for(unsigned i=0;valid_event(event) && i<EVENT_COUNT;++i,event=WORD(event))
        if(event==target)return !WORD(event+20);
    return 0;
}

typedef struct {
    uint32_t stage, count, target, delay, prescaler_remainder;
    uint32_t save_clock, load_clock, original_irq, original_clock, restored_irq, restored_clock;
    uint32_t requeued_delay;
} NpTimerObservation;

volatile NpTimerObservation np_state_timer_observation PROBE_TIMER_DATA;

PROBE_TIMER_CODE void np_state_timer_assert_irq(unsigned line) {
    if(line==TIMER2_LINE) {
        volatile NpTimerObservation *const observation=&np_state_timer_observation;
        if(observation->stage==1) {
            if(!observation->original_irq++)observation->original_clock=event_now();
        } else if(observation->stage==2) {
            if(!observation->restored_irq++)observation->restored_clock=event_now();
        }
    }
    assert_irq(line);
}

static PROBE_TIMER_CODE int capture_pending_timer(uint32_t now) {
    const uint32_t event=WORD(TIMER2_EVENT);
    if(!valid_event(event) || WORD(event+12)!=TIMER2_CALLBACK ||
       WORD(event+16)!=TIMER2_BASE || WORD(event+20) ||
       ((WORD(PS1_I_STAT)|WORD(PS1_I_MASK))&TIMER2_IRQ))return 0;
    if(!event_pending(event))return 0;

    const uint32_t mode=WORD(TIMER2_BASE), target=WORD(TIMER2_BASE+4);
    const uint32_t shift=WORD(TIMER2_BASE+20);
    if((mode&0x3ffu)!=TIMER2_ONESHOT_TARGET_DIV8 || shift!=TIMER2_SHIFT ||
       !target || target>UINT16_MAX || WORD(TIMER2_BASE+28)!=TIMER2_LINE)return 0;
    const uint32_t delay=WORD(event+8)-now;
    const uint32_t elapsed=WORD(TIMER2_BASE+12)+(now-WORD(TIMER2_BASE+16));
    const uint32_t count=elapsed>>shift;
    if(!count || count>=target || delay<2 || delay>(target<<shift))return 0;

    checkpoint->timer=(NpTimerCheckpoint){mode,target,count,elapsed,shift,delay};
    volatile NpTimerObservation *const observation=&np_state_timer_observation;
    observation->count=count;
    observation->target=target;
    observation->delay=delay;
    observation->prescaler_remainder=elapsed&((1u<<shift)-1);
    observation->save_clock=now;
    observation->load_clock=observation->requeued_delay=0;
    observation->original_irq=observation->original_clock=0;
    observation->restored_irq=observation->restored_clock=0;
    observation->stage=1;
    return 1;
}

static PROBE_TIMER_CODE int can_restore_timer(void) {
    return !WORD(TIMER2_EVENT) && !((WORD(PS1_I_STAT)|WORD(PS1_I_MASK))&TIMER2_IRQ) &&
           valid_event(WORD(EVENT_FREE));
}

static PROBE_TIMER_CODE void restore_pending_timer(uint32_t event,uint32_t now) {
    const NpTimerCheckpoint *const timer=&checkpoint->timer;

    /* Move the clock anchor to this timeline while retaining every prescaler tick. */
    WORD(TIMER2_BASE)=timer->mode;
    WORD(TIMER2_BASE+4)=timer->target;
    WORD(TIMER2_BASE+8)=timer->count;
    WORD(TIMER2_BASE+12)=timer->elapsed;
    WORD(TIMER2_BASE+16)=now;
    WORD(TIMER2_BASE+20)=timer->shift;
    np_state_timer_observation.requeued_delay=WORD(event+8)-now;
    WORD(TIMER2_EVENT)=event;
    np_state_timer_observation.load_clock=now;
    np_state_timer_observation.stage=2;
}

static PROBE_CD_CODE int scan_cd_events(uint32_t *read, uint32_t *ack) {
    *read=*ack=0;
    uint32_t event=WORD(EVENT_HEAD);
    for(unsigned i=0;event && i<EVENT_COUNT;++i,event=WORD(event)) {
        if(!valid_event(event) || WORD(event+20))return 0;
        const uint32_t callback=WORD(event+12);
        if(callback==CD_READ_CALLBACK) {
            if(*read || event!=WORD(CD_READ_EVENT))return 0;
            *read=event;
        } else if(callback==CD_ACK_CALLBACK) {
            const uint32_t reply=WORD(event+16);
            if(*ack || reply<CD_RESPONSES || reply>=CD_DEFERRED ||
               (reply-CD_RESPONSES)%40 || WORD(reply)!=event)return 0;
            *ack=event;
        } else if(callback==CD_RESPONSE_CALLBACK)return 0;
    }
    if(event || *read!=WORD(CD_READ_EVENT) || WORD(CD_PLAY_EVENT))return 0;
    for(unsigned i=0;i<8;++i)
        if(WORD(CD_DEFERRED+i*8))return 0;
    return 1;
}

static inline void save_cd_event(NpCdSavedEvent *saved,uint32_t event,uint32_t now) {
    const int32_t delay=(int32_t)(WORD(event+8)-now);
    saved->delay=delay<0 ? 0 : (uint32_t)delay;
    saved->argument=WORD(event+16);
}

/* Called after native dispatch. The guest CPU and scheduled callbacks stay
 * stopped while the EE worker and IOP finish the submitted sector transfer. */
static PROBE_CD_CODE int capture_pending_cd(void) {
    uint32_t read,ack;
    const uint32_t lba=WORD(CD_READ_LBA);
    const unsigned irq=BYTE(CD_IRQ_FLAGS)&7u;
    if((irq && irq!=3) || !scan_cd_events(&read,&ack) || !read ||
       (irq && ack) || WORD(CD_WORKER_LBA)!=lba ||
       !rpc_active((const void *)POLLED_DISC_CLIENT))return 0;

    NpCdCheckpoint *const cd=&checkpoint->cd;
    volatile NpCdObservation *const observation=&np_state_cd_observation;
    slot_type=0;
    observation->stage=0;
    observation->lba=lba;
    observation->rpc_at_save=1;
    observation->worker_at_save=lba;
    const uint32_t now=event_now();
    save_cd_event(&cd->read,read,now);
    cd->has_ack=ack!=0;
    if(ack)save_cd_event(&cd->ack,ack,now);
    cd->irq=WORD(PS1_I_STAT)&PS1_CD_IRQ;
    COPY_FROM(cd.registers,CD_REGISTERS);
    COPY_FROM(cd.controller,CD_CONTROLLER);

    unsigned waits=0;
    do {
        if(np_igr_wait_once(256u))return -9;
        ++waits;
    } while(waits<8 && (disc_busy() || rpc_active((const void *)POLLED_DISC_CLIENT)));
    observation->drain_waits=waits;
    observation->worker_after_drain=WORD(CD_WORKER_LBA);
    observation->rpc_after_drain=rpc_active((const void *)POLLED_DISC_CLIENT);
    const uint32_t start=WORD(CD_CACHE), count=WORD(CD_CACHE+4), offset=WORD(CD_CACHE+16);
    if(observation->worker_after_drain!=UINT32_MAX || observation->rpc_after_drain ||
       lba<start || lba-start>=count || count>16 ||
       offset>CD_CACHE_BYTES-20-count*CD_RAW_BYTES)return -9;
    COPY_FROM(cd.cache,CD_CACHE);
    observation->read_delay=cd->read.delay;
    observation->ack_delay=ack ? cd->ack.delay : UINT32_MAX;
    observation->original_irq=observation->restored_irq=0;
    observation->original_lba=observation->restored_lba=UINT32_MAX;
    observation->stage=1;
    return 1;
}

static PROBE_CD_CODE int can_restore_cd(void) {
    uint32_t read,ack;
    if((BYTE(CD_IRQ_FLAGS)&7u) || WORD(CD_IRQ_LATCH) || (WORD(PS1_I_STAT)&PS1_CD_IRQ) ||
       !scan_cd_events(&read,&ack) || read || ack)return 0;
    const uint32_t free=WORD(EVENT_FREE);
    return valid_event(free) && (!checkpoint->cd.has_ack || valid_event(WORD(free)));
}

static PROBE_CD_CODE int restore_pending_cd(void) {
    const NpCdCheckpoint *const cd=&checkpoint->cd;
    const uint32_t read=schedule_event(cd->read.delay,CD_READ_CALLBACK,cd->read.argument);
    if(!read)return -10;
    uint32_t ack=0;
    if(cd->has_ack) {
        ack=schedule_event(cd->ack.delay,CD_ACK_CALLBACK,cd->ack.argument);
        if(!ack) {
            cancel_event(read);
            return -10;
        }
    }
    COPY_TO(cd.cache,CD_CACHE);
    COPY_TO(cd.controller,CD_CONTROLLER);
    COPY_TO(cd.registers,CD_REGISTERS);
    if(ack)WORD(cd->ack.argument)=ack;
    WORD(PS1_I_STAT)=(WORD(PS1_I_STAT)&~PS1_CD_IRQ)|cd->irq;
    WORD(CD_READ_EVENT)=read;
    np_state_cd_observation.stage=2;
    return 0;
}

static PROBE_CODE unsigned lock_pcm(void) {
    unsigned status, masked;
    __asm__ volatile("mfc0 %0,$12" : "=r"(status));
    do {
        __asm__ volatile("di\n\tsync.p\n\tmfc0 %0,$12" : "=r"(masked) :: "memory");
    } while(masked&0x10000u);
    return status&0x10000u;
}

static inline __attribute__((always_inline)) void unlock_pcm(unsigned enabled) {
    if(enabled)__asm__ volatile("ei\n\tsync.p" ::: "memory");
}

typedef struct {
    uint32_t stage, chcr, dicr, source, cost, quota, delay, requeued_delay;
    uint32_t original_irq, restored_irq, original_dicr, restored_dicr;
    uint32_t prefix_sample, tail_sample;
} NpGpuDmaObservation;

volatile NpGpuDmaObservation np_state_dma_observation PROBE_DMA_DATA;
#if NP_GPU_DMA_RASTER_SPLIT
#if !NP_STATE_MENU
extern volatile uint32_t np_dma_raster_cost;
#endif
#endif

typedef struct {
    uint32_t stage, chcr, dicr, destination, bytes, cursor, delay, requeued_delay;
    uint32_t first_word, last_word;
    uint32_t original_irq, restored_irq, original_dicr, restored_dicr;
    uint32_t save_clock, load_clock, original_clock, restored_clock;
} NpSpuDmaObservation;

volatile NpSpuDmaObservation np_state_spu_dma_observation PROBE_SPU_DMA_DATA;

static PROBE_SPU_DMA_CODE void observe_spu_dma_irq(uint32_t dicr) {
    volatile NpSpuDmaObservation *const observation=&np_state_spu_dma_observation;
    if(observation->stage==1) {
        if(!observation->original_irq++)observation->original_clock=event_now();
        observation->original_dicr=dicr;
    } else if(observation->stage==2) {
        if(!observation->restored_irq++)observation->restored_clock=event_now();
        observation->restored_dicr=dicr;
    }
}

PROBE_DMA_CODE void np_state_dma_assert_irq(unsigned line) {
    const uint32_t dicr=WORD(DMA_DICR);
    if(WORD(DMA_GPU_CHCR)==DMA_GPU_LINKED && (dicr&DMA_GPU_IRQ_FLAG)) {
        volatile NpGpuDmaObservation *const observation=&np_state_dma_observation;
        if(observation->stage==1) {
            ++observation->original_irq;
            observation->original_dicr=dicr;
        } else if(observation->stage==2) {
            ++observation->restored_irq;
            observation->restored_dicr=dicr;
        }
    } else if(WORD(DMA_SPU_CHCR)==DMA_SPU_WRITE && (dicr&DMA_SPU_IRQ_FLAG))
        observe_spu_dma_irq(dicr);
    assert_irq(line);
}

static PROBE_DMA_CODE int dma_irq_quiet(unsigned owned_channel) {
    if((WORD(PS1_I_STAT)|WORD(PS1_I_MASK))&DMA_IRQ)return 0;
    for(unsigned channel=0;channel<7;++channel)
        if(channel!=owned_channel && (WORD(DMA_CHANNELS+channel*16+8)&DMA_BUSY))return 0;
    return 1;
}

static PROBE_DMA_CODE void resume_linked_gpu(void) {
    const NpGpuDmaCheckpoint *const dma=&checkpoint->dma;
    const unsigned enabled=lock_pcm();
    WORD(GPU_DMA_COST)=dma->cost;
    WORD(GPU_DMA_QUOTA)=dma->quota;
#if NP_GPU_DMA_RASTER_SPLIT
    np_dma_raster_cost=dma->raster_cost;
#endif
    WORD(GPU_COMMAND_SOURCE)=dma->source;
    unlock_pcm(enabled);
}

static PROBE_DMA_CODE int capture_pending_dma(void) {
    const uint32_t event=WORD(DMA_GPU_EVENT);
    const uint32_t address=mailbox->words[0], end=mailbox->words[1];
    if(WORD(DMA_GPU_CHCR)!=DMA_GPU_LINKED || !WORD(DMA_GPU_ACTIVE) ||
       WORD(DMA_DICR)!=DMA_GPU_IRQ_CONFIG || !dma_irq_quiet(2) || !valid_event(event) ||
       WORD(event+12)!=DMA_GPU_PUMP_CALLBACK || WORD(event+16) || !event_pending(event) ||
       (address&15u) || address>=end || end>0x200000u ||
       mailbox->words[2]>=VRAM_STRIPS*VRAM_STRIP_WORDS ||
       mailbox->words[3]>=VRAM_STRIPS*VRAM_STRIP_WORDS)return 0;

    /* The worker yields at its native quota. Save only between complete GP0
     * commands, with linked packets still in PS1 RAM and no staged words. */
    for(unsigned attempt=0;attempt<8;++attempt) {
        const unsigned enabled=lock_pcm();
        const uint32_t source=WORD(GPU_COMMAND_SOURCE), status=WORD(GPU_STATUS);
        const uint32_t cost=WORD(GPU_DMA_COST), quota=WORD(GPU_DMA_QUOTA);
        if(source>address && source<end && !(source&15u) && quota && cost>=quota &&
           (status&(GPU_PACKET_IDLE|GPU_DMA_DIRECTION_MASK))==(GPU_PACKET_IDLE|(2u<<29)) &&
           !WORD(GPU_TRANSFER_WORDS) && WORD(GPU_PARSER_OPCODE)==UINT32_MAX) {
            NpGpuDmaCheckpoint *const dma=&checkpoint->dma;
            dma->source=source;
            dma->cost=cost;
            dma->quota=quota;
#if NP_GPU_DMA_RASTER_SPLIT
            dma->raster_cost=np_dma_raster_cost;
#endif
            WORD(GPU_COMMAND_SOURCE)=GPU_NO_LINK;
            unlock_pcm(enabled);

            dma->delay=WORD(event+8)-event_now();
            if(dma->delay<2 || dma->delay>0x1000000u) {
                resume_linked_gpu();
                return 0;
            }
            COPY_FROM(dma.registers,DMA_GPU_REGS);
            COPY_FROM(dma.internal,DMA_GPU_INTERNAL);
            COPY_FROM(dma.cycles,DMA_GPU_CYCLES);
            dma->priority=WORD(DMA_DPCR)&DMA_GPU_PRIORITY;
            dma->irq_config=WORD(DMA_DICR);
            volatile NpGpuDmaObservation *const observation=&np_state_dma_observation;
            observation->chcr=dma->registers[2];
            observation->dicr=dma->irq_config;
            observation->source=source;
            observation->cost=cost;
            observation->quota=quota;
            observation->delay=dma->delay;
            observation->requeued_delay=0;
            observation->original_irq=observation->restored_irq=0;
            observation->original_dicr=observation->restored_dicr=0;
            observation->stage=1;
            return 1;
        }
        unlock_pcm(enabled);
        if(source==GPU_NO_LINK)return 0;
        if(np_igr_wait_once(32u))return -12;
    }
    return 0;
}

static PROBE_DMA_CODE void finish_dma_capture(int result) {
    if(result==NP_STATE_TEST_OK) {
        const uint32_t prefix=mailbox->words[2], tail=mailbox->words[3];
        np_state_dma_observation.prefix_sample=
            checkpoint->vram[prefix/VRAM_STRIP_WORDS].pixels[prefix%VRAM_STRIP_WORDS];
        np_state_dma_observation.tail_sample=
            checkpoint->vram[tail/VRAM_STRIP_WORDS].pixels[tail%VRAM_STRIP_WORDS];
    } else np_state_dma_observation.stage=0;
    resume_linked_gpu();
}

static PROBE_DMA_CODE int can_restore_dma(void) {
    return !(WORD(DMA_GPU_CHCR)&DMA_BUSY) && !WORD(DMA_GPU_ACTIVE) && !WORD(DMA_GPU_EVENT) &&
           !(WORD(DMA_DICR)&~DMA_GPU_IRQ_CONFIG) && dma_irq_quiet(2) && valid_event(WORD(EVENT_FREE));
}

static PROBE_DMA_CODE int restore_pending_dma(void) {
    const NpGpuDmaCheckpoint *const dma=&checkpoint->dma;
    const uint32_t event=schedule_event(dma->delay,DMA_GPU_PUMP_CALLBACK,0);
    if(!event)return -12;

    np_state_dma_observation.requeued_delay=WORD(event+8)-event_now();
    WORD(DMA_GPU_EVENT)=event;
    COPY_TO(dma.registers,DMA_GPU_REGS);
    COPY_TO(dma.internal,DMA_GPU_INTERNAL);
    COPY_TO(dma.cycles,DMA_GPU_CYCLES);
    WORD(DMA_DPCR)=(WORD(DMA_DPCR)&~DMA_GPU_PRIORITY)|dma->priority;
    WORD(DMA_DICR)=dma->irq_config;
    resume_linked_gpu();
    np_state_dma_observation.stage=2;
    return 0;
}

static PROBE_SPU_DMA_CODE uint32_t pending_spu_dma_event(uint32_t now) {
    const uint32_t event=WORD(DMA_SPU_EVENT), bcr=WORD(DMA_SPU_REGS+4);
    const uint32_t source=mailbox->words[0], destination=mailbox->words[1], bytes=mailbox->words[2];
    const uint32_t cursor=WORD(SPU_TRANSFER_CURSOR);
    if(bytes<4 || (bytes&3u) || (source&3u) || (destination&7u) || destination<0x1000u ||
       source>=0x200000u || bytes>0x200000u-source || destination>=0x80000u ||
       bytes>=0x80000u-destination ||
       WORD(DMA_SPU_CHCR)!=DMA_SPU_WRITE || WORD(DMA_SPU_REGS)!=source ||
       (bcr>>16)*(bcr&0xffffu)!=bytes/4 || WORD(DMA_SPU_HANDLER)!=DMA_SPU_COPY ||
       WORD(DMA_SPU_INTERNAL)!=source+bytes || WORD(DMA_SPU_INTERNAL+8)!=bytes ||
       WORD(DMA_SPU_INTERNAL+12)!=1 || WORD(DMA_DICR)!=DMA_SPU_IRQ_CONFIG ||
       !dma_irq_quiet(DMA_SPU_CHANNEL) || (WORD(PS1_I_STAT)&SPU_IRQ) ||
       (HALF(SPU_CONTROL)&0x70u)!=0x20u || HALF(SPU_TRANSFER_ADDRESS)!=destination/8 ||
       WORD(SPU_TRANSFER_FIFO_COUNT) || cursor!=(destination+bytes)/2 ||
       !valid_event(event) || WORD(event+12)!=DMA_COMPLETION_CALLBACK ||
       WORD(event+16)!=DMA_SPU_CHANNEL || !event_pending(event))return 0;
    const uint32_t delay=WORD(event+8)-now;
    if(delay<2 || delay>WORD(DMA_SPU_INTERNAL+4))return 0;
    return event;
}

/* Native DMA4 writes sound RAM synchronously before scheduling completion.
 * The normal SPU checkpoint owns those bytes and the advanced transfer cursor. */
static PROBE_SPU_DMA_CODE void capture_pending_spu_dma(uint32_t event,uint32_t now) {
    const uint32_t destination=mailbox->words[1], bytes=mailbox->words[2];
    NpSpuDmaCheckpoint *const dma=&checkpoint->spu_dma;
    COPY_FROM(spu_dma.registers,DMA_SPU_REGS);
    COPY_FROM(spu_dma.internal,DMA_SPU_INTERNAL);
    dma->priority=WORD(DMA_DPCR)&DMA_SPU_PRIORITY;
    dma->irq_config=WORD(DMA_DICR);
    dma->delay=WORD(event+8)-now;

    volatile NpSpuDmaObservation *const observation=&np_state_spu_dma_observation;
    observation->chcr=dma->registers[2];
    observation->dicr=dma->irq_config;
    observation->destination=destination;
    observation->bytes=bytes;
    observation->cursor=WORD(SPU_TRANSFER_CURSOR);
    observation->delay=dma->delay;
    observation->requeued_delay=0;
    observation->first_word=WORD(PS1_SPU_RAM+destination);
    observation->last_word=WORD(PS1_SPU_RAM+destination+bytes-4);
    observation->original_irq=observation->restored_irq=0;
    observation->original_dicr=observation->restored_dicr=0;
    observation->original_clock=observation->restored_clock=0;
    observation->save_clock=now;
    observation->load_clock=0;
    observation->stage=1;
}

static PROBE_SPU_DMA_CODE int can_restore_spu_dma(void) {
    return !(WORD(DMA_SPU_CHCR)&DMA_BUSY) && !WORD(DMA_SPU_EVENT) &&
           !WORD(DMA_SPU_INTERNAL+12) && !(WORD(DMA_DICR)&~DMA_SPU_IRQ_CONFIG) &&
           !(WORD(PS1_I_STAT)&SPU_IRQ) && dma_irq_quiet(DMA_SPU_CHANNEL) && valid_event(WORD(EVENT_FREE));
}

static PROBE_SPU_DMA_CODE void restore_pending_spu_dma(uint32_t event,uint32_t now) {
    const NpSpuDmaCheckpoint *const dma=&checkpoint->spu_dma;
    np_state_spu_dma_observation.requeued_delay=WORD(event+8)-now;
    WORD(DMA_SPU_EVENT)=event;
    COPY_TO(spu_dma.registers,DMA_SPU_REGS);
    COPY_TO(spu_dma.internal,DMA_SPU_INTERNAL);
    WORD(DMA_DPCR)=(WORD(DMA_DPCR)&~DMA_SPU_PRIORITY)|dma->priority;
    WORD(DMA_DICR)=dma->irq_config;
    np_state_spu_dma_observation.load_clock=now;
    np_state_spu_dma_observation.stage=2;
}

/* Reserve both native nodes before publishing either device state. */
static PROBE_DMA_CODE int restore_timer_spu_events(unsigned timer,unsigned spu_dma) {
    uint32_t timer_event=0, spu_event=0;
    if(timer) {
        timer_event=schedule_event(checkpoint->timer.delay,TIMER2_CALLBACK,TIMER2_BASE);
        if(!timer_event)return -11;
    }
    if(spu_dma) {
        spu_event=schedule_event(checkpoint->spu_dma.delay,DMA_COMPLETION_CALLBACK,DMA_SPU_CHANNEL);
        if(!spu_event) {
            if(timer_event)cancel_event(timer_event);
            return -13;
        }
    }

    const uint32_t now=event_now();
    if(timer_event)restore_pending_timer(timer_event,now);
    if(spu_event)restore_pending_spu_dma(spu_event,now);
    return 0;
}

static inline __attribute__((always_inline)) unsigned valid_pcm_address(uint32_t address) {
    return address>=0x00850000u && address<=NP_STATE_BUFFER_BASE-PCM_RING_FRAMES*4 &&
           !(address&63u);
}

/* The disk format uses the fixed synthetic-fixture state, followed by the four
 * raw VRAM strips. The event variant adds the Timer 2 and SPU DMA records. */
typedef struct {
    uint32_t magic, version, core_bytes, vram_bytes, audio_flags;
    unsigned char disc_sha256[32];
} NpStateFileHeader;

enum { STATE_FILE_MAGIC=0x4653504eu, STATE_FILE_VERSION=1, STATE_FILE_COMMIT=NP_FILE_STATE_COMMIT,
       STATE_FILE_HAS_EVENTS=1u<<8, STATE_FILE_RAYMAN=1u<<9 };
typedef struct { uint32_t checksum, commit; } NpStateFileFooter;
typedef struct { uint32_t stage, bytes, checksum; int32_t io_result; } NpStateFileObservation;
_Static_assert(sizeof(NpStateFileHeader)==52,"checkpoint file header layout");

unsigned np_state_file_enabled PROBE_FILE_DATA;
unsigned char np_state_file_disc_sha256[32] PROBE_FILE_DATA;
volatile NpStateFileObservation np_state_file_observation PROBE_FILE_DATA;
static const char state_filename[] PROBE_FILE_RODATA="mass0:/POPS/NPSTATE.BIN";
static const char events_filename[] PROBE_FILE_RODATA="mass0:/POPS/NPEVENTS.BIN";
#if NP_HAS_STATE_MENU
#define BENCH_CODE __attribute__((section("._psxcore_state_bench.text"),noinline))
#define RAYMAN_FRAME_WAIT_PC UINT32_C(0x801b9574)
#define RAYMAN_FRAME_WAIT_OFFSET (RAYMAN_FRAME_WAIT_PC&UINT32_C(0x1fffff))
#define RAYMAN_FRAME_WAIT_WORD UINT32_C(0x8fa20010)
#if NP_STATE_MENU
static const char rayman_filename[] PROBE_FILE_RODATA="mass0:/POPS/RAYSTATE.BIN";
static const char rayman_bench_filename[] PROBE_FILE_RODATA="mass0:/POPS/NPBENCH.BIN";
#define LIBRARY_SLOT_PATH "pfs1:" NP_FILE_STATE_SLOT0
#define LIBRARY_PAIR_PATH "pfs1:" NP_FILE_STATE_SLOT_PAIR
typedef struct { uint32_t registers[6],delay; } NpLibraryCounter;
typedef struct {
    uint32_t irq_status,irq_mask,dma_priority,dma_interrupt;
    uint32_t dma[7][3];
    NpLibraryCounter counters[3];
} NpLibraryDeviceState;
typedef struct { NpStateFileHeader format; uint32_t generation; } NpLibraryHeader;
typedef struct {
    NpLibraryHeader state;
    uint32_t slot, preview_checksum;
    unsigned char game[32];
} NpSlotHeader;
typedef struct { uint32_t generation; unsigned copy; } NpSlotVersion;
static NpStateSlotPreview slot_previews[NP_FILE_STATE_SLOTS];
static uint16_t preview_scratch[NP_STATE_PREVIEW_WIDTH*NP_STATE_PREVIEW_HEIGHT] __attribute__((aligned(4)));
static NpSlotVersion slot_versions[NP_FILE_STATE_SLOTS];
static NpSlotVersion rejected_versions[NP_FILE_STATE_SLOTS];
static unsigned requested_slot, staged_load, staged_disc;
static NpLibraryDeviceState library_devices PROBE_DATA;
static unsigned library_loaded PROBE_DATA;
#else
static const char rayman_filename[] PROBE_FILE_RODATA="mass0:/POPS/NPBENCH.BIN";
#endif
#else
static const char rayman_filename[] PROBE_FILE_RODATA="mass0:/POPS/NPPLAY.BIN";
#endif
enum { STATE_FIXTURE, STATE_FIXTURE_EVENTS, STATE_RAYMAN };

typedef struct {
    uint32_t command;
    int32_t result;
    uint32_t hold, saved_pc, previous_pc, pad_buttons, pad_polls, pad_pressed, admission;
#if NP_HAS_STATE_MENU
    uint32_t menu_pending, request_frame, menu_requests, feedback, game_scanout_mode;
#endif
} NpRaymanProbe;
volatile NpRaymanProbe np_state_rayman_probe PROBE_REAL_DATA;

#if NP_STATE_MENU
BENCH_CODE void np_state_menu_bind(const NpStateMenuIdentity *identity,
    volatile uint32_t *audio_records,volatile uint32_t *dma_raster_cost,NpStateMenuDiscSlot current_disc) {
    copy_words((uint32_t *)&menu_identity,(const uint32_t *)identity,sizeof(menu_identity)/4);
    for(unsigned i=0;i<sizeof(np_state_file_disc_sha256);++i)
        np_state_file_disc_sha256[i]=identity->legacy_key[i];
    menu_audio_records=audio_records;
    menu_dma_raster_cost=dma_raster_cost;
    menu_current_disc=current_disc;
    np_state_file_enabled=2;
}
#endif

#if NP_HAS_STATE_MENU
BENCH_CODE int np_state_bench_menu_request(unsigned command) {
    volatile NpRaymanProbe *const probe=&np_state_rayman_probe;
    if(np_state_file_enabled!=2 || probe->command ||
       (command!=NP_STATE_TEST_SAVE_RAYMAN && command!=NP_STATE_TEST_LOAD_RAYMAN))return 0;
    probe->result=0;
    probe->request_frame=DISPLAY_OBSERVATION->frame;
    probe->menu_pending=1;
    ++probe->menu_requests;
    __asm__ volatile("sync" ::: "memory");
    probe->command=command;
    return 1;
}
#endif

PROBE_REAL_CODE void np_state_menu_sample_pad(unsigned char *first,unsigned char *second,unsigned port) {
    if(np_state_file_enabled==2 && !port) {
#if !NP_STATE_MENU || NP_STATE_MENU_TEST_INPUT
        const uint32_t buttons=np_state_rayman_probe.pad_buttons&0xffffu;
        ++np_state_rayman_probe.pad_polls;
        if(buttons) {
            *first &= (unsigned char)~(buttons>>8);
            *second &= (unsigned char)~buttons;
            ++np_state_rayman_probe.pad_pressed;
        }
#endif
#if NP_HAS_STATE_MENU
        /* Latch the gameplay scanout before the native IGR chord changes it. */
        if(!WORD(IGR_MENU_ACTIVE) && (~((unsigned)*first<<8|*second)&0x0904u)==0x0904u)
            np_state_rayman_probe.game_scanout_mode=WORD(GS_SCANOUT_MODE);
#endif
    }
}

PROBE_REAL_CODE int np_state_probe_pad(unsigned char *first,unsigned char *second,unsigned port) {
    np_state_menu_sample_pad(first,second,port);
    return ((int (*)(unsigned char *,unsigned char *))(uintptr_t)0x2289e0u)(first,second);
}
static int (*const file_open)(const char *,int,int)=(void *)0x231358u;
static int (*const file_close)(int)=(void *)0x2315e0u;
static int (*const file_read)(int,void *,unsigned)=(void *)0x231998u;
static int (*const file_write)(int,const void *,unsigned)=(void *)0x231c08u;

typedef uint32_t StateFileWord __attribute__((may_alias));

static PROBE_FILE_CODE int move_file_words(int fd,void *data,unsigned bytes,unsigned writing,
    uint32_t *checksum) {
    StateFileWord *words=data;
    volatile StateFileWord *const buffer=(void *)(FILE_TRANSFER_BUFFER|0x20000000u);
    while(bytes) {
        const unsigned chunk=bytes<FILE_CHUNK ? bytes : FILE_CHUNK;
        const unsigned count=chunk/4;
        if(writing) {
            for(unsigned i=0;i<count;++i)buffer[i]=words[i];
            __asm__ volatile("sync" ::: "memory");
        }
        const int transferred=writing ? file_write(fd,(const void *)buffer,chunk) :
                                        file_read(fd,(void *)buffer,chunk);
        np_state_file_observation.io_result=transferred;
        if(transferred!=(int)chunk)return -15;
        if(!writing)for(unsigned i=0;i<count;++i)words[i]=buffer[i];
        if(checksum)
            for(unsigned i=0;i<count;++i)*checksum=(*checksum^words[i])*16777619u;
        bytes-=chunk;
        words+=count;
    }
    return 0;
}

static PROBE_FILE_CODE int checkpoint_file_payload(int fd,unsigned writing,unsigned events,uint32_t *checksum) {
    int result=move_file_words(fd,checkpoint->ram,offsetof(NpTestCheckpoint,cd),writing,checksum);
    if(events && !result)
        result=move_file_words(fd,&checkpoint->timer,sizeof(checkpoint->timer),writing,checksum);
    if(events && !result)
        result=move_file_words(fd,&checkpoint->spu_dma,sizeof(checkpoint->spu_dma),writing,checksum);
    for(unsigned strip=0;!result && strip<VRAM_STRIPS;++strip)
        result=move_file_words(fd,checkpoint->vram[strip].pixels,VRAM_STRIP_WORDS*4,writing,checksum);
    return result;
}

static PROBE_FILE_CODE void checkpoint_file_header(NpStateFileHeader *header,unsigned kind) {
    header->magic=STATE_FILE_MAGIC;
    header->version=STATE_FILE_VERSION;
    header->core_bytes=offsetof(NpTestCheckpoint,cd);
    header->vram_bytes=VRAM_STRIPS*VRAM_STRIP_WORDS*4;
    header->audio_flags=NP_AUDIO_GAP_DECLICK;
    if(kind==STATE_FIXTURE_EVENTS) {
        header->core_bytes+=sizeof(NpTimerCheckpoint)+sizeof(NpSpuDmaCheckpoint);
        header->audio_flags|=STATE_FILE_HAS_EVENTS;
    } else if(kind==STATE_RAYMAN)header->audio_flags|=STATE_FILE_RAYMAN;
    for(unsigned i=0;i<sizeof(header->disc_sha256);++i)header->disc_sha256[i]=np_state_file_disc_sha256[i];
}

static PROBE_FILE_CODE int valid_file_header(const NpStateFileHeader *header,unsigned kind) {
    NpStateFileHeader expected;
    checkpoint_file_header(&expected,kind);
    const StateFileWord *const actual_words=(const void *)header, *const expected_words=(const void *)&expected;
    for(unsigned i=0;i<sizeof(expected)/4;++i)
        if(actual_words[i]!=expected_words[i])return 0;
    return 1;
}

static PROBE_FILE_CODE const char *checkpoint_filename(unsigned kind) {
    if(kind==STATE_RAYMAN)return rayman_filename;
    return kind==STATE_FIXTURE_EVENTS ? events_filename : state_filename;
}

static PROBE_FILE_CODE int save_checkpoint_file(unsigned kind) {
    np_state_file_observation.stage=1;
#if NP_HAS_STATE_MENU
    if(kind==STATE_RAYMAN) {
        const int existing=file_open(checkpoint_filename(kind),FIO_O_RDONLY,0);
        if(existing>=0) {
            (void)file_close(existing);
            return -15;
        }
    }
#endif
    /* A dedicated diagnostic file, created once on the disposable fixture disk. */
    const int fd=file_open(checkpoint_filename(kind),FIO_O_WRONLY|FIO_O_CREAT|FIO_O_EXCL,0666);
    np_state_file_observation.io_result=fd;
    if(fd<0)return -15;
    NpStateFileHeader header;
    checkpoint_file_header(&header,kind);
    int result=move_file_words(fd,(void *)&header,sizeof(header),1,NULL);
    NpStateFileFooter footer={2166136261u,STATE_FILE_COMMIT};
    const uint32_t ring=checkpoint->pcm_pointer;
    checkpoint->pcm_pointer=0; /* Rebind to the live native ring on the next boot. */
    if(!result)result=checkpoint_file_payload(fd,1,kind==STATE_FIXTURE_EVENTS,&footer.checksum);
    checkpoint->pcm_pointer=ring;
    if(!result)result=move_file_words(fd,(void *)&footer,sizeof(footer),1,NULL);
    const int closed=file_close(fd);
    if(!result && closed<0)result=-15;
    if(result)return result;
    np_state_file_observation.bytes=sizeof(header)+header.core_bytes+header.vram_bytes+sizeof(footer);
    np_state_file_observation.checksum=footer.checksum;
    np_state_file_observation.stage=2;
    return NP_STATE_TEST_OK;
}

static PROBE_FILE_CODE int valid_file_events(void) {
    const NpTimerCheckpoint *const timer=&checkpoint->timer;
    const NpSpuDmaCheckpoint *const dma=&checkpoint->spu_dma;
    const uint32_t *const words=&checkpoint->ram[(NP_STATE_TEST_RAM_OFFSET+offsetof(NpStateTestMailbox,words))/4];
    const uint32_t source=words[0], destination=words[1], bytes=words[2];
    const uint32_t bcr=dma->registers[1];
    if(timer->mode!=TIMER2_ONESHOT_TARGET_DIV8 || timer->shift!=TIMER2_SHIFT ||
       !timer->count || timer->target>UINT16_MAX || timer->count>=timer->target ||
       (timer->elapsed>>TIMER2_SHIFT)!=timer->count ||
       timer->delay!=(timer->target<<TIMER2_SHIFT)-timer->elapsed || timer->delay<2)
        return 0;
    if(bytes<4 || (bytes&3u) || (source&3u) || source>=0x200000u || bytes>0x200000u-source ||
       (destination&7u) || destination<0x1000u || destination>=0x80000u ||
       bytes>=0x80000u-destination)return 0;
    return dma->registers[0]==source && (bcr>>16)*(bcr&0xffffu)==bytes/4 &&
           dma->registers[2]==DMA_SPU_WRITE && dma->internal[0]==source+bytes &&
           dma->internal[1]==bytes && dma->internal[2]==bytes && dma->internal[3]==1 &&
           dma->irq_config==DMA_SPU_IRQ_CONFIG && !(dma->priority&~DMA_SPU_PRIORITY) &&
           (dma->priority&0x80000u) && dma->delay>=2 && dma->delay<=bytes;
}

static PROBE_FILE_CODE int load_checkpoint_file(unsigned kind) {
    const unsigned events=kind==STATE_FIXTURE_EVENTS;
    np_state_file_observation.stage=3;
    slot_type=0;
    int fd=file_open(checkpoint_filename(kind),FIO_O_RDONLY,0);
#if NP_STATE_MENU
    /* The tested Rayman checkpoint format is the same. Read the standalone
     * slot if the library slot is empty, without ever writing to it. */
    if(kind==STATE_RAYMAN && fd<0)fd=file_open(rayman_bench_filename,FIO_O_RDONLY,0);
#endif
    np_state_file_observation.io_result=fd;
    if(fd<0)return -15;
    NpStateFileHeader header;
    NpStateFileFooter footer;
    uint32_t checksum=2166136261u;
    int result=move_file_words(fd,(void *)&header,sizeof(header),0,NULL);
    if(!result && !valid_file_header(&header,kind))result=-16;
    if(!result)result=checkpoint_file_payload(fd,0,events,&checksum);
    if(!result)result=move_file_words(fd,(void *)&footer,sizeof(footer),0,NULL);
    if(!result && (footer.commit!=STATE_FILE_COMMIT || footer.checksum!=checksum ||
       file_read(fd,(void *)(FILE_TRANSFER_BUFFER|0x20000000u),1)!=0))result=-16;
    const int closed=file_close(fd);
    if(!result && closed<0)result=-15;
    if(result)return result;
    const unsigned rayman=kind==STATE_RAYMAN;
    const unsigned saved_command=rayman ? NP_STATE_TEST_SAVE_RAYMAN :
                                  events ? NP_STATE_TEST_SAVE_EVENTS_FILE : NP_STATE_TEST_SAVE_FILE;
    const uint32_t pc=checkpoint->cpu[0], ring=WORD(PCM_RING_POINTER)&0x0fffffffu;
    if(pc<0x80010000u || pc>=(rayman ? 0x80200000u : 0x80020000u) ||
       (pc&3u) || checkpoint->pcm_pointer || !valid_pcm_address(ring) || checkpoint->pcm_cursor[0]>=PCM_RING_FRAMES ||
       checkpoint->pcm_cursor[1]>=PCM_RING_FRAMES || checkpoint->pcm_cursor[2]>PCM_RING_FRAMES ||
       (checkpoint->pcm_cursor[0]+checkpoint->pcm_cursor[2])%PCM_RING_FRAMES!=checkpoint->pcm_cursor[1])
        return -16;
#if NP_HAS_STATE_MENU
    if(rayman && (pc!=RAYMAN_FRAME_WAIT_PC ||
       checkpoint->ram[RAYMAN_FRAME_WAIT_OFFSET/4]!=RAYMAN_FRAME_WAIT_WORD))return -16;
#endif
    if(!rayman && (checkpoint->ram[NP_STATE_TEST_RAM_OFFSET/4]!=NP_STATE_TEST_MAGIC ||
       checkpoint->ram[NP_STATE_TEST_RAM_OFFSET/4+1]!=~NP_STATE_TEST_MAGIC ||
       checkpoint->ram[NP_STATE_TEST_RAM_OFFSET/4+2]!=saved_command ||
       checkpoint->ram[NP_STATE_FILE_FIXTURE_OFFSET/4]!=NP_STATE_FILE_FIXTURE_MAGIC))return -16;
    if(events && !valid_file_events())return -16;
    checkpoint->pcm_pointer=ring;
    audio_observation_enabled=0;
    slot_type=saved_command;
    np_state_file_observation.bytes=sizeof(header)+header.core_bytes+header.vram_bytes+sizeof(footer);
    np_state_file_observation.checksum=checksum;
    np_state_file_observation.stage=4;
    return 0;
}

#if NP_STATE_MENU
static PROBE_CODE int library_timer_event(uint32_t address,uint32_t event) {
    return !event || (valid_event(event) && WORD(event+12)==TIMER2_CALLBACK &&
           WORD(event+16)==address && event_pending(event));
}

static PROBE_CODE int capture_library_devices(void) {
    library_devices.irq_status=WORD(PS1_I_STAT);
    library_devices.irq_mask=WORD(PS1_I_MASK);
    library_devices.dma_priority=WORD(DMA_DPCR);
    library_devices.dma_interrupt=WORD(DMA_DICR);
    for(unsigned i=0;i<7;++i)
        copy_words(library_devices.dma[i],(const volatile uint32_t *)(uintptr_t)(DMA_CHANNELS+i*16),3);
    const uint32_t now=event_now();
    for(unsigned i=0;i<3;++i) {
        const uint32_t address=TIMER0_BASE+i*32,event=WORD(address+24);
        if(!library_timer_event(address,event) || WORD(address+28)!=TIMER2_LINE-2+i)return 0;
        NpLibraryCounter *counter=&library_devices.counters[i];
        copy_words(counter->registers,(const volatile uint32_t *)(uintptr_t)address,6);
        counter->registers[4]-=now;
        counter->delay=UINT32_MAX;
        if(event) {
            const int32_t delay=(int32_t)(WORD(event+8)-now);
            counter->delay=delay<2?2u:(uint32_t)delay;
        }
    }
    return 1;
}

static PROBE_CODE void cancel_library_timers(const uint32_t timers[3]) {
    for(unsigned i=0;i<3;++i)if(timers[i])cancel_event(timers[i]);
}

static PROBE_CODE int prepare_library_timers(uint32_t timers[3]) {
    for(unsigned i=0;i<3;++i) {
        const uint32_t address=TIMER0_BASE+i*32;
        if(!library_timer_event(address,WORD(address+24)) || WORD(address+28)!=TIMER2_LINE-2+i)return 0;
    }
    for(unsigned i=0;i<3;++i) {
        const uint32_t delay=library_devices.counters[i].delay;
        if(delay==UINT32_MAX)continue;
        timers[i]=schedule_event(delay,TIMER2_CALLBACK,TIMER0_BASE+i*32);
        if(!timers[i]) {
            cancel_library_timers(timers);
            return 0;
        }
    }
    return 1;
}

static PROBE_CODE void restore_library_devices(const uint32_t timers[3]) {
    WORD(PS1_I_STAT)=library_devices.irq_status;
    WORD(PS1_I_MASK)=library_devices.irq_mask;
    WORD(DMA_DPCR)=library_devices.dma_priority;
    WORD(DMA_DICR)=library_devices.dma_interrupt;
    for(unsigned i=0;i<7;++i)
        copy_words((volatile uint32_t *)(uintptr_t)(DMA_CHANNELS+i*16),library_devices.dma[i],3);
    const uint32_t now=event_now();
    for(unsigned i=0;i<3;++i) {
        const uint32_t address=TIMER0_BASE+i*32, old=WORD(address+24);
        if(old)cancel_event(old);
        const NpLibraryCounter *counter=&library_devices.counters[i];
        copy_words((volatile uint32_t *)(uintptr_t)address,counter->registers,6);
        WORD(address+16)=now+counter->registers[4];
        WORD(address+24)=timers[i];
    }
}

static PROBE_FILE_CODE void library_header(NpLibraryHeader *header,unsigned generation,unsigned disc) {
    checkpoint_file_header(&header->format,STATE_RAYMAN);
    header->format.version=2;
    header->format.audio_flags=NP_AUDIO_GAP_DECLICK;
    header->format.core_bytes+=sizeof(library_devices);
    for(unsigned i=0;i<sizeof(header->format.disc_sha256);++i)
        header->format.disc_sha256[i]=menu_identity.disc_keys[disc][i];
    header->generation=generation;
}

static PROBE_FILE_CODE int library_payload(int fd,unsigned writing,uint32_t *checksum) {
    int result=checkpoint_file_payload(fd,writing,0,checksum);
    if(!result)result=move_file_words(fd,&library_devices,sizeof(library_devices),writing,checksum);
    return result;
}

static PROBE_FILE_CODE int library_valid_payload(void) {
    const uint32_t pc=checkpoint->cpu[0], ring=WORD(PCM_RING_POINTER)&0x0fffffffu;
    if(pc<0x80010000u || pc>=0x80200000u || (pc&3u) || checkpoint->pcm_pointer ||
       !valid_pcm_address(ring) || checkpoint->pcm_cursor[0]>=PCM_RING_FRAMES ||
       checkpoint->pcm_cursor[1]>=PCM_RING_FRAMES || checkpoint->pcm_cursor[2]>PCM_RING_FRAMES ||
       (checkpoint->pcm_cursor[0]+checkpoint->pcm_cursor[2])%PCM_RING_FRAMES!=checkpoint->pcm_cursor[1])return 0;
    for(unsigned i=0;i<4;++i)
        if(checkpoint->display_commands[i]>>24!=(i==0?8u:i+4u))return 0;
    for(unsigned i=0;i<7;++i)if(library_devices.dma[i][2]&DMA_BUSY)return 0;
    for(unsigned i=0;i<3;++i) {
        const uint32_t delay=library_devices.counters[i].delay;
        if(delay!=UINT32_MAX && (delay<2 || delay>INT32_MAX))return 0;
        if(library_devices.counters[i].registers[5]>=32u)return 0;
    }
    return !((library_devices.irq_status|library_devices.irq_mask)&~0x7ffu);
}

/* Return a complete generation, zero for an absent or incomplete slot, or
 * an I/O error when we cannot tell whether an existing slot is readable. */
static PROBE_FILE_CODE int read_library_slot(unsigned slot,uint32_t *generation) {
    *generation=0;
    char path[]=LIBRARY_SLOT_PATH;
    path[sizeof(path)-2]=(char)('0'+library_active_disc*2+slot);
    const int fd=file_open(path,FIO_O_RDONLY,0);
    if(fd<0)return fd==-2 || fd==-4 ? 0 : -15;
    NpLibraryHeader header,expected;
    uint32_t checksum=2166136261u;
    int result=move_file_words(fd,&header,sizeof(header),0,&checksum);
    if(!result) {
        library_header(&expected,header.generation,library_active_disc);
        const StateFileWord *const a=(const void *)&header,*const b=(const void *)&expected;
        for(unsigned i=0;i<sizeof(header)/4;++i)if(a[i]!=b[i])result=-16;
        if(!header.generation)result=-16;
    }
    if(!result)result=library_payload(fd,0,&checksum);
    NpStateFileFooter footer;
    if(!result)result=move_file_words(fd,&footer,sizeof(footer),0,NULL);
    const int transfer_failed=result==-15 && np_state_file_observation.io_result<0;
    if(!result) {
        const int tail=file_read(fd,(void *)(FILE_TRANSFER_BUFFER|0x20000000u),1);
        if(tail<0)result=-15;
        else if(tail || footer.checksum!=checksum || footer.commit!=STATE_FILE_COMMIT || !library_valid_payload())result=-16;
    } else if(!transfer_failed)result=-16;
    const int closed=file_close(fd);
    if(closed<0 || result==-15)return -15;
    if(!result)*generation=header.generation;
    return 0;
}

static PROBE_FILE_CODE int legacy_slots(uint32_t generations[2]) {
    const int first=read_library_slot(0,&generations[0]);
    const int second=read_library_slot(1,&generations[1]);
    if(!generations[0] && !generations[1])return first || second ? -15 : -1;
    if(!generations[0])return 1;
    if(!generations[1])return 0;
    return (int32_t)(generations[1]-generations[0])>0?1:0;
}

static PROBE_FILE_CODE int load_legacy_checkpoint(void) {
    uint32_t generations[2];
    np_state_file_observation.stage=3;
    const int latest=legacy_slots(generations);
    library_loaded=0;
    if(latest<0)
        return latest==-1 && menu_identity.legacy_slot ? load_checkpoint_file(STATE_RAYMAN) : -15;
    if(latest==0) {
        /* Reading slot 1 may have overwritten the payload in memory. */
        uint32_t checked;
        if(read_library_slot(0,&checked) || checked!=generations[0])return -15;
    }
    checkpoint->pcm_pointer=WORD(PCM_RING_POINTER)&0x0fffffffu;
    audio_observation_enabled=0;
    slot_type=NP_STATE_TEST_SAVE_RAYMAN;
    library_loaded=1;
    np_state_file_observation.stage=4;
    return 0;
}

static int same_state_words(const void *a,const void *b,unsigned bytes) {
    const StateFileWord *left=a,*right=b;
    for(unsigned i=0;i<bytes/4;++i)if(left[i]!=right[i])return 0;
    return 1;
}

static uint32_t preview_checksum(const uint16_t *pixels) {
    uint32_t checksum=2166136261u;
    for(unsigned i=0;i<NP_STATE_PREVIEW_WIDTH*NP_STATE_PREVIEW_HEIGHT;++i)
        checksum=(checksum^pixels[i])*16777619u;
    return checksum;
}

static uint16_t vram_pixel(unsigned x,unsigned y) {
    const uint32_t word=checkpoint->vram[y/VRAM_STRIP_HEIGHT].pixels[
        (y%VRAM_STRIP_HEIGHT)*VRAM_WIDTH/2+(x%VRAM_WIDTH)/2];
    return (uint16_t)(word>>((x&1u)*16));
}

static unsigned vram_byte(unsigned x,unsigned y) {
    return (vram_pixel(x/2,y)>>((x&1u)*8))&255u;
}

static void capture_slot_preview(uint16_t *pixels) {
    static const uint8_t divider[]={10,8,5,4};
    const uint32_t *display=checkpoint->display_commands;
    const unsigned mode=display[0]&255u;
    const unsigned x0=display[1]&1023u,y0=(display[1]>>10)&511u;
    const unsigned hstart=display[2]&4095u,hend=(display[2]>>12)&4095u;
    const unsigned vstart=display[3]&1023u,vend=(display[3]>>10)&1023u;
    unsigned width=((hend-hstart)&4095u)/(mode&0x40u?7u:divider[mode&3u]);
    unsigned height=((vend-vstart)&1023u)*((mode&0x24u)==0x24u?2u:1u);
    if(width>640u)width=640u;
    if(height>512u)height=512u;
    for(unsigned row=0;row<NP_STATE_PREVIEW_HEIGHT;++row) {
        const unsigned y=(y0+(2*row+1)*height/(2*NP_STATE_PREVIEW_HEIGHT))%VRAM_HEIGHT;
        for(unsigned col=0;col<NP_STATE_PREVIEW_WIDTH;++col) {
            const unsigned x=(2*col+1)*width/(2*NP_STATE_PREVIEW_WIDTH);
            uint16_t pixel=0;
            if(width && height && !(checkpoint->gpu_status&GPU_DISPLAY_DISABLED)) {
                if(mode&0x10u) {
                    const unsigned byte=x0*2+x*3;
                    pixel=(uint16_t)((vram_byte(byte,y)>>3)|((vram_byte(byte+1,y)>>3)<<5)|
                        ((vram_byte(byte+2,y)>>3)<<10));
                } else pixel=vram_pixel(x0+x,y);
            }
            *pixels++=pixel|0x8000u;
        }
    }
}

static int slot_file(unsigned slot,unsigned copy,int writing) {
    char path[]=LIBRARY_PAIR_PATH;
    path[sizeof(path)-3]=(char)('0'+slot);
    path[sizeof(path)-2]=(char)('0'+copy);
    return file_open(path,writing?FIO_O_WRONLY|FIO_O_CREAT|FIO_O_TRUNC:FIO_O_RDONLY,0666);
}

static int slot_disc(const NpSlotHeader *header,unsigned slot) {
    if(header->slot!=slot || !header->state.generation ||
       !same_state_words(header->game,menu_identity.key,sizeof(header->game)))return -1;
    for(unsigned disc=0;disc<menu_identity.discs;++disc) {
        NpLibraryHeader expected;
        library_header(&expected,header->state.generation,disc);
        expected.format.version=3;
        if(same_state_words(&expected,&header->state,sizeof(expected)))return (int)disc;
    }
    return -1;
}

/* Read the small catalog prefix unless the selected state must be verified.
 * The bridge checks the commit footer before opening either copy. */
static int read_numbered_slot(unsigned slot,unsigned copy,NpSlotHeader *header,
    uint16_t *pixels,int full) {
    const int fd=slot_file(slot,copy,0);
    if(fd<0)return fd==-2 || fd==-4 ? 0 : fd==-22 ? -16 : -15;
    uint32_t checksum=2166136261u;
    int result=move_file_words(fd,header,sizeof(*header),0,&checksum);
    if(!result && slot_disc(header,slot)<0)result=-16;
    if(!result)result=move_file_words(fd,pixels,sizeof(preview_scratch),0,&checksum);
    if(!result && preview_checksum(pixels)!=header->preview_checksum)result=-16;
    if(!result && full) {
        result=library_payload(fd,0,&checksum);
        NpStateFileFooter footer;
        if(!result)result=move_file_words(fd,&footer,sizeof(footer),0,NULL);
        if(!result && (footer.commit!=STATE_FILE_COMMIT || footer.checksum!=checksum || !library_valid_payload()))result=-16;
        if(!result) {
            const int tail=file_read(fd,(void *)(FILE_TRANSFER_BUFFER|0x20000000u),1);
            if(tail<0) {
                np_state_file_observation.io_result=tail;
                result=-15;
            } else if(tail)result=-16;
        }
    }
    if(result==-15 && np_state_file_observation.io_result>=0)result=-16;
    if(file_close(fd)<0)return -15;
    return result?result:1;
}

static int legacy_present(unsigned disc) {
    for(unsigned copy=0;copy<2;++copy) {
        char path[]=LIBRARY_SLOT_PATH;
        path[sizeof(path)-2]=(char)('0'+disc*2+copy);
        const int fd=file_open(path,FIO_O_RDONLY,0);
        if(fd<0)continue;
        NpLibraryHeader header,expected;
        const int read=move_file_words(fd,&header,sizeof(header),0,NULL);
        const int closed=file_close(fd);
        if(read || closed<0 || !header.generation)continue;
        library_header(&expected,header.generation,disc);
        if(same_state_words(&header,&expected,sizeof(expected)))return 1;
    }
    if(menu_identity.legacy_slot && !disc) {
        const int fd=file_open(rayman_filename,FIO_O_RDONLY,0);
        if(fd>=0){file_close(fd);return 1;}
        const int bench=file_open(rayman_bench_filename,FIO_O_RDONLY,0);
        if(bench>=0){file_close(bench);return 1;}
    }
    return 0;
}

static void show_slot(unsigned slot,unsigned copy,const NpSlotHeader *header,const uint16_t *pixels) {
    NpStateSlotPreview *view=&slot_previews[slot];
    if(view->pixels!=pixels)
        copy_words((uint32_t *)view->pixels,(const uint32_t *)pixels,sizeof(view->pixels)/4);
    view->disc=(uint8_t)slot_disc(header,slot);
    view->status=NP_SLOT_READY;
    slot_versions[slot]=(NpSlotVersion){header->state.generation,copy};
}

static int catalog_copy(unsigned slot,unsigned copy,NpSlotHeader *header,uint16_t *pixels) {
    const int result=read_numbered_slot(slot,copy,header,pixels,0);
    const NpSlotVersion rejected=rejected_versions[slot];
    if(result>0 && rejected.copy==copy && rejected.generation==header->state.generation)return -16;
    return result;
}

const NpStateSlotPreview *np_state_slots_refresh(void) {
    if(!np_state_file_enabled || np_state_rayman_probe.command)return slot_previews;
    for(unsigned slot=0;slot<NP_FILE_STATE_SLOTS;++slot) {
        NpStateSlotPreview *view=&slot_previews[slot];
        NpSlotHeader first,second;
        const int a=catalog_copy(slot,0,&first,view->pixels);
        const int b=catalog_copy(slot,1,&second,preview_scratch);
        if(b>0 && (a<=0 || (int32_t)(second.state.generation-first.state.generation)>0))
            show_slot(slot,1,&second,preview_scratch);
        else if(a>0)show_slot(slot,0,&first,view->pixels);
        else {
            view->status=a<0 || b<0?NP_SLOT_UNREADABLE:NP_SLOT_EMPTY;
            if(slot<menu_identity.discs && legacy_present(slot)) {
                view->status=NP_SLOT_LEGACY;
                view->disc=(uint8_t)slot;
            }
            slot_versions[slot]=(NpSlotVersion){0,0};
        }
    }
    return slot_previews;
}

static int save_numbered_slot(unsigned slot,unsigned copy,uint32_t generation) {
    NpSlotHeader header;
    library_header(&header.state,generation,library_active_disc);
    header.state.format.version=3;
    header.slot=slot;
    capture_slot_preview(preview_scratch);
    header.preview_checksum=preview_checksum(preview_scratch);
    copy_words((uint32_t *)header.game,(const uint32_t *)menu_identity.key,sizeof(header.game)/4);
    NpStateFileFooter footer={2166136261u,STATE_FILE_COMMIT};
    const int fd=slot_file(slot,copy,1);
    if(fd<0)return -15;
    int result=move_file_words(fd,&header,sizeof(header),1,&footer.checksum);
    if(!result)result=move_file_words(fd,preview_scratch,sizeof(preview_scratch),1,&footer.checksum);
    const uint32_t ring=checkpoint->pcm_pointer;
    checkpoint->pcm_pointer=0;
    if(!result)result=library_payload(fd,1,&footer.checksum);
    checkpoint->pcm_pointer=ring;
    if(!result)result=move_file_words(fd,&footer,sizeof(footer),1,NULL);
    const int closed=file_close(fd);
    if(result || closed<0)return -15;
    rejected_versions[slot]=(NpSlotVersion){0,0};
    np_state_file_observation.bytes=sizeof(header)+sizeof(preview_scratch)+header.state.format.core_bytes+
        header.state.format.vram_bytes+sizeof(footer);
    np_state_file_observation.checksum=footer.checksum;
    np_state_file_observation.stage=2;
    return NP_STATE_TEST_OK;
}

static int next_slot_copy(unsigned slot,uint32_t *generation) {
    NpSlotHeader first,second;
    const int a=read_numbered_slot(slot,0,&first,preview_scratch,1);
    const int b=read_numbered_slot(slot,1,&second,preview_scratch,1);
    if(a==-15 || b==-15)return -1;
    const int keep_second=b>0 && (a<=0 || (int32_t)(second.state.generation-first.state.generation)>0);
    const uint32_t newest=keep_second?second.state.generation:a>0?first.state.generation:0;
    *generation=newest==UINT32_MAX?1:newest+1;
    return a>0 && !keep_second?1:0;
}

int np_state_slot_request(unsigned command,unsigned slot) {
    if(slot>=NP_FILE_STATE_SLOTS || np_state_rayman_probe.command)return NP_SLOT_STAY;
    staged_load=0;
    if(command==NP_STATE_TEST_LOAD_RAYMAN) {
        NpStateSlotPreview *view=&slot_previews[slot];
        const int disc=menu_current_disc?menu_current_disc():0;
        if(view->status!=NP_SLOT_READY && view->status!=NP_SLOT_LEGACY)return NP_SLOT_STAY;
        if(disc<0 || disc!=view->disc)return NP_SLOT_WRONG_DISC;
        library_active_disc=(unsigned)disc;
        if(view->status==NP_SLOT_LEGACY) {
            if(load_legacy_checkpoint()){view->status=NP_SLOT_UNREADABLE;return NP_SLOT_STAY;}
        } else {
            NpSlotHeader header;
            const NpSlotVersion selected=slot_versions[slot];
            int result=read_numbered_slot(slot,selected.copy,&header,preview_scratch,1);
            if(result!=1 || header.state.generation!=selected.generation) {
                if(result==-16)rejected_versions[slot]=selected;
                if(read_numbered_slot(slot,selected.copy^1u,&header,preview_scratch,1)==1) {
                    show_slot(slot,selected.copy^1u,&header,preview_scratch);
                    return NP_SLOT_RECOVERED;
                }
                view->status=NP_SLOT_UNREADABLE;
                return NP_SLOT_STAY;
            }
            if(slot_disc(&header,slot)!=disc)return NP_SLOT_WRONG_DISC;
            checkpoint->pcm_pointer=WORD(PCM_RING_POINTER)&0x0fffffffu;
            audio_observation_enabled=0;
            slot_type=NP_STATE_TEST_SAVE_RAYMAN;
            library_loaded=1;
            np_state_file_observation.stage=4;
        }
        staged_disc=(unsigned)disc;
        staged_load=1;
    }
    requested_slot=slot;
    return np_state_bench_menu_request(command)?NP_SLOT_QUEUED:NP_SLOT_STAY;
}
#endif

static PROBE_CODE int capture_audio(void) {
    const unsigned enabled=lock_pcm();
    const uint32_t ring=WORD(PCM_RING_POINTER)&0x0fffffffu;
    const unsigned consumer=WORD(PCM_RING_STATE), producer=WORD(PCM_RING_STATE+4);
    const unsigned queued=WORD(PCM_RING_STATE+8);
    if(!valid_pcm_address(ring) || consumer>=PCM_RING_FRAMES || producer>=PCM_RING_FRAMES ||
       queued>PCM_RING_FRAMES || (consumer+queued)%PCM_RING_FRAMES!=producer) {
        unlock_pcm(enabled);
        return -8;
    }

    COPY_FROM(spu_state,PS1_SPU_STATE);
    COPY_FROM(pcm_ring,ring);
    COPY_FROM(pcm_cursor,PCM_RING_STATE);
    COPY_FROM(pcm_resampler,PCM_RESAMPLER);
    checkpoint->pcm_pointer=ring;
    checkpoint->pcm_recovery=WORD(PCM_RECOVERY);
    checkpoint->pcm_step=WORD(PCM_STEP);
#if NP_AUDIO_GAP_DECLICK
    checkpoint->pcm_ramp=np_audio_records[1];
#endif
    audio_observation_enabled=np_state_file_enabled!=2 &&
        WORD(PS1_RAM+NP_STATE_AUDIO_FLAG_OFFSET)==NP_STATE_AUDIO_TEST_MAGIC;
    if(audio_observation_enabled) {
        for(unsigned i=0;i<3;++i) {
            audio_trace->span[i].mixed_count=0;
            audio_trace->span[i].output_count=0;
        }
        audio_trace->checkpoint_queued=queued;
        audio_trace->active=1;
    }
    unlock_pcm(enabled);
    return 0;
}

static PROBE_CODE void restore_audio(void) {
    const unsigned enabled=lock_pcm();
    COPY_TO(spu_state,PS1_SPU_STATE);
    COPY_TO(pcm_ring,checkpoint->pcm_pointer);
    COPY_TO(pcm_cursor,PCM_RING_STATE);
    COPY_TO(pcm_resampler,PCM_RESAMPLER);
    WORD(PCM_RECOVERY)=checkpoint->pcm_recovery;
    WORD(PCM_STEP)=checkpoint->pcm_step;
#if NP_AUDIO_GAP_DECLICK
    np_audio_records[1]=checkpoint->pcm_ramp;
#endif
    if(audio_observation_enabled)audio_trace->active=3;
    unlock_pcm(enabled);
}

static PROBE_CODE volatile NpTestAudioSpan *audio_span(void) {
    if(!audio_observation_enabled)return 0;
    const unsigned stage=audio_trace->active;
    const unsigned index=stage==3 ? 2 : mailbox->phase==NP_STATE_AUDIO_CHANGED_PHASE ? 1 : 0;
    return &audio_trace->span[index];
}

/* These hooks copy freshly generated samples before publication and the
 * final resampled block handed to native SIF DMA, respectively. */
PROBE_CODE void np_state_audio_mixed(unsigned frames) {
    volatile NpTestAudioSpan *const span=audio_span();
    if(!span)return;
    const unsigned start=span->mixed_count;
    const uint32_t ring=WORD(PCM_RING_POINTER)&0x0fffffffu;
    const unsigned producer=WORD(PCM_RING_STATE+4);
    if(start>=AUDIO_CAPTURE_FRAMES || !valid_pcm_address(ring) ||
       frames>32 || producer>=PCM_RING_FRAMES || frames>PCM_RING_FRAMES-producer)return;
    if(frames>AUDIO_CAPTURE_FRAMES-start)frames=AUDIO_CAPTURE_FRAMES-start;
    copy_words(&span->mixed[start],(const volatile uint32_t *)(uintptr_t)(ring+producer*4),frames);
    __asm__ volatile("sync" ::: "memory");
    span->mixed_count=start+frames;
}

PROBE_CODE void np_state_audio_output(const uint32_t *dma,unsigned count) {
    volatile NpTestAudioSpan *const span=audio_span();
    if(!span)return;
    const unsigned start=span->output_count;
    const uint32_t buffer=dma[0];
    if(start>AUDIO_CAPTURE_FRAMES-PCM_DMA_FRAMES || count!=1 ||
       dma[2]!=PCM_DMA_FRAMES*4 || !valid_pcm_address(buffer))return;
    const volatile uint16_t *const channels=(const void *)(uintptr_t)(buffer|0x20000000u);
    for(unsigned i=0;i<PCM_DMA_FRAMES;++i)
        span->output[start+i]=channels[i]|((uint32_t)channels[PCM_DMA_FRAMES+i]<<16);
    __asm__ volatile("sync" ::: "memory");
    span->output_count=start+PCM_DMA_FRAMES;
}

/* Use the same producer and consumer paths as native PS1 GPU DMA. The GPU
 * worker can complete its read while the guest CPU stays at the boundary. */
static void (*const gpu_control)(uint32_t)=(void *)0x21a568u;
static void (*const set_native_scanout_blend)(const uint32_t *)=(void *)0x21a4f8u;
static void (*const gpu_write)(const uint32_t *,unsigned)=(void *)0x21a808u;
static void (*const gpu_wait_idle)(void)=(void *)0x21a9a0u;
static void (*const gpu_read)(uint32_t *,unsigned)=(void *)0x21ac40u;
static void (*const gpu_upload)(const uint32_t *,unsigned,unsigned,unsigned)=(void *)0x21ad70u;

static PROBE_CODE int wait_gpu_word(unsigned address,uint32_t mask,uint32_t expected) {
    uint32_t start, now;
    __asm__ volatile("mfc0 %0,$9" : "=r"(start));
    while((WORD(address)&mask)!=expected) {
        __asm__ volatile("mfc0 %0,$9" : "=r"(now));
        if(now-start>=0x2000000u)return -6;
    }
    return 0;
}

static PROBE_CODE int set_gpu_dma_direction(unsigned direction) {
    gpu_control(0x04000000u|direction);
    return wait_gpu_word(GPU_STATUS,GPU_DMA_DIRECTION_MASK,direction<<29);
}

static PROBE_CODE int capture_vram(uint32_t status) {
    const unsigned direction=(status&GPU_DMA_DIRECTION_MASK)>>29;
    int result=set_gpu_dma_direction(3); /* VRAM to CPU. */
    for(unsigned strip=0;!result && strip<VRAM_STRIPS;++strip) {
        const uint32_t read[3]={
            0xc0000000u,strip*VRAM_STRIP_HEIGHT<<16,(VRAM_STRIP_HEIGHT<<16)|VRAM_WIDTH
        };
        gpu_write(read,3);
        result=wait_gpu_word(GPU_STATUS,GPU_READY_TO_READ,GPU_READY_TO_READ);
        if(!result) {
            gpu_read(checkpoint->vram[strip].pixels,VRAM_STRIP_WORDS);
            gpu_wait_idle();
        }
    }
    const int reset=set_gpu_dma_direction(direction);
    return result ? result : reset;
}

static PROBE_CODE int restore_vram(void) {
    const uint32_t status=checkpoint->gpu_status;
    const uint32_t disable_mask=0xe6000000u;
    gpu_write(&disable_mask,1);
    for(unsigned strip=0;strip<VRAM_STRIPS;++strip) {
        NpVramStrip *const vram=&checkpoint->vram[strip];
        vram->upload[0]=0;
        vram->upload[1]=0xa0000000u;
        vram->upload[2]=strip*VRAM_STRIP_HEIGHT<<16;
        vram->upload[3]=(VRAM_STRIP_HEIGHT<<16)|VRAM_WIDTH;
        gpu_upload(vram->upload,VRAM_STRIP_WORDS+4,0,0);
    }
    gpu_wait_idle();
    const uint32_t restore_mask=disable_mask|((status&GPU_DRAW_MASK)>>11);
    gpu_write(&restore_mask,1);
    gpu_wait_idle();
    return set_gpu_dma_direction((status&GPU_DMA_DIRECTION_MASK)>>29);
}

static PROBE_CODE void capture_display(void) {
    const uint32_t hstart=WORD(GPU_DISPLAY_HSTART), vstart=WORD(GPU_DISPLAY_VSTART);
    const uint32_t hend=(hstart+WORD(GPU_DISPLAY_HSPAN))&0xfffu;
    const uint32_t vend=(vstart+WORD(GPU_DISPLAY_VSPAN))&0x3ffu;
    checkpoint->display_commands[0]=0x08000000u|(WORD(GPU_DISPLAY_MODE)&0xffu);
    checkpoint->display_commands[1]=0x05000000u|WORD(GPU_DISPLAY_X)|(WORD(GPU_DISPLAY_Y)<<10);
    checkpoint->display_commands[2]=0x06000000u|hstart|(hend<<12);
    checkpoint->display_commands[3]=0x07000000u|vstart|(vend<<10);
}

static PROBE_CODE int set_display_disabled(uint32_t disabled) {
    gpu_control(0x03000000u|(disabled>>23));
    return wait_gpu_word(GPU_STATUS,GPU_DISPLAY_DISABLED,disabled);
}

static PROBE_CODE int restore_display(void) {
    /* The output stays blank until the native worker publishes the saved
     * scanout rectangle and mode for the VRAM that has just been restored. */
    for(unsigned i=0;i<4;++i)gpu_control(checkpoint->display_commands[i]);
    int result=wait_gpu_word(GPU_CONTROL_PENDING,UINT32_MAX,0);
    if(!result)result=wait_gpu_word(GPU_DISPLAY_DIRTY,GPU_DISPLAY_DIRTY_MASK,0);
    if(result)return result;
    result=set_display_disabled(checkpoint->gpu_status&GPU_DISPLAY_DISABLED);
    if(!result)result=wait_gpu_word(GPU_CONTROL_PENDING,UINT32_MAX,0);
    if(!result && (checkpoint->gpu_status&GS_BLEND_SAVED)) {
        /* GP1 can report display enabled while native GS scanout still
         * blends entirely to black. Republish the saved blend before
         * the guest draws another frame. */
        const uint32_t visible=(checkpoint->gpu_status&GS_BLEND_VISIBLE)!=0;
        set_native_scanout_blend(&visible);
    }
    return result;
}

static __attribute__((section("._psxcore_state_probe.text"),noinline)) int capture(unsigned command) {
    /* Snapshot the sound queue at the checkpoint boundary. The host can
     * still consume it while the guest CPU waits for VRAM readback. */
    slot_type=0;
    const int audio=capture_audio();
    if(audio)return audio;
    const uint32_t status=WORD(GPU_STATUS);
    const uint32_t blend=BYTE(GS_PMODE_ALPHA) ? GS_BLEND_VISIBLE : 0;
    const int graphics=capture_vram(status);
    if(graphics) {
        audio_observation_enabled=0;
        return graphics;
    }
    checkpoint->gpu_status=(status&(GPU_DMA_DIRECTION_MASK|GPU_DRAW_MASK|GPU_DISPLAY_DISABLED))|
                           GS_BLEND_SAVED|blend;
    capture_display();
    COPY_FROM(ram,PS1_RAM);
    COPY_FROM(cpu,PS1_CPU);
    COPY_FROM(gte,PS1_GTE);
    COPY_FROM(scratch,PS1_SCRATCH);
    COPY_FROM(spu_ram,PS1_SPU_RAM);
    slot_type=command;
    return NP_STATE_TEST_OK;
}

static __attribute__((section("._psxcore_state_probe.text"),noinline)) int restore(unsigned command) {
    const unsigned pending_cd=command==NP_STATE_TEST_LOAD_DISC;
    const unsigned combined=command==NP_STATE_TEST_LOAD_TIMER_SPU_DMA || command==NP_STATE_TEST_LOAD_EVENTS_FILE;
    const unsigned pending_timer=command==NP_STATE_TEST_LOAD_TIMER || combined;
    const unsigned pending_dma=command==NP_STATE_TEST_LOAD_GPU_DMA;
    const unsigned pending_spu_dma=command==NP_STATE_TEST_LOAD_SPU_DMA || combined;
    if(slot_type!=command-1)return -1;
    if(pending_cd && !can_restore_cd())return -10;
    if(pending_timer && !can_restore_timer())return -11;
    if(pending_dma && !can_restore_dma())return -12;
    if(pending_spu_dma && !can_restore_spu_dma())return -13;
    if(combined && !valid_event(WORD(WORD(EVENT_FREE))))return -14;
    const uint32_t later_pc=WORD(PS1_CPU);
    /* The fixture uses a distinct PC to prove CPU restoration. A real
     * title screen and gameplay can share the same wait routine. */
    if(command!=NP_STATE_TEST_LOAD_RAYMAN && later_pc==checkpoint->cpu[0])return -5;
    if((WORD(PCM_RING_POINTER)&0x0fffffffu)!=checkpoint->pcm_pointer)return -8;
#if NP_STATE_MENU
    uint32_t library_timers[3]={0,0,0};
    if(library_loaded && !prepare_library_timers(library_timers))return -11;
#endif
    const uint32_t disabled=WORD(GPU_STATUS)&GPU_DISPLAY_DISABLED;
    const uint32_t blend=BYTE(GS_PMODE_ALPHA)!=0;
    DISPLAY_OBSERVATION->armed=0;
    DISPLAY_OBSERVATION->first_visible=0;
    int graphics=set_display_disabled(GPU_DISPLAY_DISABLED);
    if(!graphics) {
        DISPLAY_OBSERVATION->armed=1;
        graphics=restore_vram();
    }
    if(!graphics)graphics=restore_display();
    if(graphics) {
#if NP_STATE_MENU
        if(library_loaded)cancel_library_timers(library_timers);
#endif
        DISPLAY_OBSERVATION->armed=0;
        if(!set_display_disabled(disabled) && !wait_gpu_word(GPU_CONTROL_PENDING,UINT32_MAX,0))
            set_native_scanout_blend(&blend);
        return graphics;
    }

    /* Direct RAM writes bypass POPS's self-modifying-code tracking. All 256
     * 8 KiB PS1 RAM pages must be retired before resuming the saved PC. */
    volatile uint8_t *const translated_pages=(void *)0x503a18u;
    for(unsigned i=0;i<256;++i)translated_pages[i]=1;
    invalidate_translations();

    if(pending_cd) {
        const int cd=restore_pending_cd();
        if(cd)return cd;
    }
    if(pending_timer || pending_spu_dma) {
        const int pending=restore_timer_spu_events(pending_timer,pending_spu_dma);
        if(pending)return pending;
    }
    COPY_TO(ram,PS1_RAM);
    COPY_TO(gte,PS1_GTE);
    COPY_TO(scratch,PS1_SCRATCH);
    COPY_TO(spu_ram,PS1_SPU_RAM);
    restore_audio();
    if(pending_dma) {
        const int dma=restore_pending_dma();
        if(dma)return dma;
    }
#if NP_STATE_MENU
    if(library_loaded)restore_library_devices(library_timers);
#endif
    COPY_TO(cpu,PS1_CPU);
    if(command==NP_STATE_TEST_LOAD_RAYMAN) {
        np_state_rayman_probe.saved_pc=checkpoint->cpu[0];
        np_state_rayman_probe.previous_pc=later_pc;
    } else {
        mailbox->saved_pc=checkpoint->cpu[0];
        mailbox->load_pc=later_pc;
    }
    return NP_STATE_TEST_RESTORED;
}

#if NP_HAS_STATE_MENU
static BENCH_CODE void wait_bench_frames(unsigned frames) {
    const uint32_t start=DISPLAY_OBSERVATION->frame;
    for(unsigned i=0;i<256 && DISPLAY_OBSERVATION->frame-start<frames;++i)
        if(np_igr_wait_once(512))break;
}

static BENCH_CODE void finish_menu_checkpoint(int result) {
    volatile NpRaymanProbe *const probe=&np_state_rayman_probe;
    if(result==NP_STATE_TEST_RESTORED) {
        /* Show the exact restored scene before letting the game draw again. */
        wait_bench_frames(15);
    } else {
        const uint32_t previous=BYTE(GS_PMODE_ALPHA)!=0, hidden=0;
        const unsigned flashes=result==NP_STATE_TEST_OK ? 1u : 2u;
        for(unsigned i=0;i<flashes;++i) {
            probe->feedback=result==NP_STATE_TEST_OK ? 1u : 2u;
            set_native_scanout_blend(&hidden);
            wait_bench_frames(flashes==1 ? 30u : 12u);
            set_native_scanout_blend(&previous);
            probe->feedback=0;
            if(i+1<flashes)wait_bench_frames(12);
        }
    }
    probe->menu_pending=0;
}

static BENCH_CODE int menu_checkpoint_ready(uint32_t command) {
    volatile NpRaymanProbe *const probe=&np_state_rayman_probe;
    const uint32_t now=DISPLAY_OBSERVATION->frame;
    if(WORD(IGR_MENU_ACTIVE)) {
        probe->request_frame=now;
        return 0;
    }
    const uint32_t elapsed=now-probe->request_frame;
    if(elapsed>=180u) {
        probe->result=-17;
        finish_menu_checkpoint(-17);
        probe->command=0;
        return 0;
    }
    /* The native flag clears before the GS switches back from the menu.
     * Wait for the game's mode and allow its scanout to settle. */
    if(elapsed<4u || !BYTE(GS_PMODE_ALPHA) || WORD(GS_SCANOUT_MODE)!=probe->game_scanout_mode)return 0;
    /* Rayman's frame-wait loop is the verified restart point for this
     * optical image. Do not snapshot it midway through a guest I/O call. */
#if NP_STATE_MENU
    if(!menu_identity.rayman)return 1;
#endif
    return command!=NP_STATE_TEST_SAVE_RAYMAN ||
           (WORD(PS1_CPU)==RAYMAN_FRAME_WAIT_PC &&
            WORD(PS1_RAM+RAYMAN_FRAME_WAIT_OFFSET)==RAYMAN_FRAME_WAIT_WORD);
}
#endif

static PROBE_REAL_CODE void rayman_probe_tick(void) {
    volatile NpRaymanProbe *const probe=&np_state_rayman_probe;
    const uint32_t command=probe->command;
    if(command!=NP_STATE_TEST_SAVE_RAYMAN && command!=NP_STATE_TEST_LOAD_RAYMAN)return;
#if NP_HAS_STATE_MENU
    if(probe->menu_pending && !menu_checkpoint_ready(command))return;
#endif
    const uint32_t pc=WORD(PS1_CPU);
    if(pc<0x80010000u || pc>=0x80200000u || (pc&3u) ||
       WORD(0x502710u)!=PS1_CPU || WORD(PS1_CPU+0x2d0)!=0x40000000u) {
        probe->admission=1;
        return;
    }
    if(disc_busy() || rpc_active((const void *)POLLED_DISC_CLIENT)) {
        probe->admission=2;
        return;
    }
#if NP_STATE_MENU
    if(!menu_identity.rayman) {
        uint32_t read,ack;
        if(!scan_cd_events(&read,&ack) || read || ack) {
            probe->admission=2;
            return;
        }
    }
    const int disc=menu_current_disc?menu_current_disc():0;
    if(disc<0 || (unsigned)disc>=menu_identity.discs) {
        probe->admission=2;
        return;
    }
    library_active_disc=(unsigned)disc;
#endif
    if(WORD(GPU_COMMAND_SOURCE)!=GPU_NO_LINK || WORD(GPU_TRANSFER_WORDS) ||
       WORD(GPU_CONTROL_PENDING) || (WORD(GPU_DISPLAY_DIRTY)&GPU_DISPLAY_DIRTY_MASK)) {
        probe->admission=3;
        return;
    }
    for(unsigned channel=0;channel<7;++channel) {
        if(WORD(DMA_CHANNELS+channel*16+8)&DMA_BUSY) {
            probe->admission=4;
            return;
        }
    }
    uintptr_t stack;
    __asm__ volatile("move %0,$sp" : "=r" (stack));
    int result=-4;
    if(stack>=NP_STATE_BUFFER_END && WORD(0x4f8b50u)<=NP_STATE_BUFFER_BASE) {
        probe->admission=0;
        if(command==NP_STATE_TEST_SAVE_RAYMAN) {
#if NP_STATE_MENU
            uint32_t generation;
            const int copy=next_slot_copy(requested_slot,&generation);
            if(copy<0)result=-15;
            else {
                result=capture_library_devices()?capture(command):-11;
                if(result==NP_STATE_TEST_OK) {
                    probe->saved_pc=checkpoint->cpu[0];
                    np_state_file_observation.stage=1;
                    result=save_numbered_slot(requested_slot,(unsigned)copy,generation);
                }
            }
#else
            result=capture(command);
            if(result==NP_STATE_TEST_OK) {
                probe->saved_pc=checkpoint->cpu[0];
                result=save_checkpoint_file(STATE_RAYMAN);
            }
#endif
        } else {
#if NP_STATE_MENU
            result=staged_load?(staged_disc==library_active_disc?0:-18):load_legacy_checkpoint();
            staged_load=0;
#else
            result=load_checkpoint_file(STATE_RAYMAN);
#endif
            if(!result)result=restore(command);
        }
    }
    probe->result=result;
#if NP_HAS_STATE_MENU
    if(probe->menu_pending)finish_menu_checkpoint(result);
#endif
    __asm__ volatile("sync" ::: "memory");
    probe->command=0;
    if(result>0) {
        for(unsigned i=0;probe->hold && i<512;++i)
            if(np_igr_wait_once(512))break;
    }
}

#if NP_STATE_MENU
PROBE_REAL_CODE void np_state_menu_disc_tick(void) {
    if(np_state_rayman_probe.command)rayman_probe_tick();
}
#endif

PROBE_DMA_CODE int np_state_probe_tick(void) {
    if(np_state_file_enabled==2) {
        rayman_probe_tick();
        return 0;
    }
    if(mailbox->magic!=NP_STATE_TEST_MAGIC || mailbox->inverse_magic!=~NP_STATE_TEST_MAGIC)
        return 0;

    const unsigned command=mailbox->command;
    if(command==NP_STATE_TEST_DISC)
        return disc_busy() && rpc_active((const void *)POLLED_DISC_CLIENT);
    const unsigned saving_dma=command==NP_STATE_TEST_SAVE_GPU_DMA;
    const unsigned saving_events_file=command==NP_STATE_TEST_SAVE_EVENTS_FILE;
    const unsigned loading_events_file=command==NP_STATE_TEST_LOAD_EVENTS_FILE;
    const unsigned combined=command==NP_STATE_TEST_SAVE_TIMER_SPU_DMA || saving_events_file;
    const unsigned saving_timer=command==NP_STATE_TEST_SAVE_TIMER || combined;
    const unsigned saving_spu_dma=command==NP_STATE_TEST_SAVE_SPU_DMA || combined;
    const unsigned saving_file=command==NP_STATE_TEST_SAVE_FILE || saving_events_file;
    const unsigned loading_file=command==NP_STATE_TEST_LOAD_FILE || loading_events_file;
    const unsigned saving=command==NP_STATE_TEST_SAVE || command==NP_STATE_TEST_SAVE_DISC ||
        saving_timer || saving_dma || saving_spu_dma || saving_file;
    if(!saving && command!=NP_STATE_TEST_LOAD && command!=NP_STATE_TEST_LOAD_DISC &&
       command!=NP_STATE_TEST_LOAD_TIMER && command!=NP_STATE_TEST_LOAD_GPU_DMA &&
       command!=NP_STATE_TEST_LOAD_SPU_DMA && command!=NP_STATE_TEST_LOAD_TIMER_SPU_DMA &&
       !loading_file)return 0;
    if(WORD(EVENT_DISPATCH) ||
        (command!=NP_STATE_TEST_SAVE_DISC &&
         (disc_busy() || rpc_active((const void *)POLLED_DISC_CLIENT))) ||
        WORD(GPU_CONTROL_PENDING) || (WORD(GPU_DISPLAY_DIRTY)&GPU_DISPLAY_DIRTY_MASK) ||
        (!saving_dma && (WORD(GPU_TRANSFER_WORDS) || WORD(GPU_COMMAND_SOURCE)!=GPU_NO_LINK)))return 0;

    /* Only allow the synthetic disc's program to invoke the checkpoint. */
    const uint32_t pc=WORD(PS1_CPU);
    if(WORD(0x502710u)!=PS1_CPU || WORD(PS1_CPU+0x2d0)!=0x40000000u ||
        pc<0x80010000u || pc>=0x80020000u)return 0;
    /* The bound applies only after POPS owns the EE. The bootstrap and IOP
     * reset may use this high memory during handoff before capture is enabled. */
    uintptr_t stack;
    __asm__ volatile("move %0,$sp" : "=r" (stack));
    if(stack<NP_STATE_BUFFER_END || WORD(0x4f8b50u)>NP_STATE_BUFFER_BASE){
        finish(-4);
        return 0;
    }
    /* Start the waveform comparison with a complete native input block. */
    if(command==NP_STATE_TEST_SAVE &&
       WORD(PS1_RAM+NP_STATE_AUDIO_FLAG_OFFSET)==NP_STATE_AUDIO_TEST_MAGIC &&
       (WORD(PCM_RECOVERY) || WORD(PCM_RING_STATE+8)<512u))return 0;
    if(saving_file || loading_file) {
        if(!np_state_file_enabled || WORD(PS1_RAM+NP_STATE_FILE_FIXTURE_OFFSET)!=NP_STATE_FILE_FIXTURE_MAGIC) {
            finish(-15);
            return 0;
        }
    }
    if(loading_file) {
        const int file=load_checkpoint_file(loading_events_file);
        finish(file ? file : restore(command));
        return 0;
    }
    if(command==NP_STATE_TEST_SAVE_DISC) {
        const int cd=capture_pending_cd();
        if(cd<=0) {
            if(cd)finish(cd);
            return 0;
        }
    }
    if(saving_timer || saving_spu_dma) {
        const uint32_t now=event_now();
        const uint32_t spu_event=saving_spu_dma ? pending_spu_dma_event(now) : 0;
        if(saving_spu_dma && !spu_event)return 0;
        if(saving_timer && !capture_pending_timer(now))return 0;
        if(spu_event)capture_pending_spu_dma(spu_event,now);
    }
    if(saving_dma) {
        const int dma=capture_pending_dma();
        if(dma<=0) {
            if(dma)finish(dma);
            return 0;
        }
    }
    const int result=saving ? capture(command) : restore(command);
    if(saving_dma)finish_dma_capture(result);
    if(result!=NP_STATE_TEST_OK && saving) {
        if(saving_timer)np_state_timer_observation.stage=0;
        if(saving_spu_dma)np_state_spu_dma_observation.stage=0;
    }
    finish(saving_file && result==NP_STATE_TEST_OK ? save_checkpoint_file(saving_events_file) : result);
    return 0;
}

PROBE_CODE void np_state_probe_wait_finished(int32_t result) {
    finish(result ? -2 : NP_STATE_TEST_OK);
}
