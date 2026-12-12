#ifndef PSXCORE_STATE_PROBE_H
#define PSXCORE_STATE_PROBE_H
#include <stdint.h>

/* Mailbox used only by the synthetic PS1 checkpoint test disc. */
#define NP_STATE_TEST_RAM_OFFSET UINT32_C(0x001f0000)
/* The diagnostic bootstrap caps the native EE heap at this address. */
#define NP_STATE_BUFFER_BASE UINT32_C(0x01b00000)
#define NP_STATE_BUFFER_END UINT32_C(0x01ef0000)
#define NP_STATE_TEST_MAGIC UINT32_C(0x4e505354)
#define NP_STATE_AUDIO_FLAG_OFFSET UINT32_C(0x001f2004)
#define NP_STATE_AUDIO_TEST_MAGIC UINT32_C(0x41554453)
#define NP_STATE_AUDIO_CHANGED_PHASE 22
#define NP_STATE_TEST_WORDS 1024
#define NP_STATE_TEST_REGISTER UINT32_C(0x75381753)
#define NP_STATE_FILE_FIXTURE_OFFSET UINT32_C(0x001f2008)
#define NP_STATE_FILE_FIXTURE_MAGIC UINT32_C(0x4e505346)
#define NP_STATE_TEST_MUTATED UINT32_C(0x46210462)

enum {
    NP_STATE_TEST_OK=1,
    NP_STATE_TEST_RESTORED=2,
    NP_STATE_TEST_SAVE=1,
    NP_STATE_TEST_LOAD=2,
    NP_STATE_TEST_DISC=3,
    NP_STATE_TEST_SAVE_DISC=4,
    NP_STATE_TEST_LOAD_DISC=5,
    NP_STATE_TEST_SAVE_TIMER=6,
    NP_STATE_TEST_LOAD_TIMER=7,
    NP_STATE_TEST_SAVE_GPU_DMA=8,
    NP_STATE_TEST_LOAD_GPU_DMA=9,
    NP_STATE_TEST_SAVE_SPU_DMA=10,
    NP_STATE_TEST_LOAD_SPU_DMA=11,
    NP_STATE_TEST_SAVE_TIMER_SPU_DMA=12,
    NP_STATE_TEST_LOAD_TIMER_SPU_DMA=13,
    NP_STATE_TEST_SAVE_FILE=14,
    NP_STATE_TEST_LOAD_FILE=15,
    NP_STATE_TEST_SAVE_EVENTS_FILE=16,
    NP_STATE_TEST_LOAD_EVENTS_FILE=17,
    NP_STATE_TEST_SAVE_RAYMAN=18,
    NP_STATE_TEST_LOAD_RAYMAN=19
};

typedef struct {
    uint32_t magic, inverse_magic;
    uint32_t command;
    int32_t result;
    uint32_t phase, detail, replay, sectors;
    uint32_t saved_pc, load_pc, checks;
    uint32_t words[NP_STATE_TEST_WORDS];
} NpStateTestMailbox;

extern unsigned char np_state_file_disc_sha256[32];
extern unsigned np_state_file_enabled;

void np_state_probe_pad_entry(void);

typedef int (*NpStateMenuRequest)(unsigned command);
int np_state_bench_menu_request(unsigned command);
typedef struct {
    unsigned char key[32], legacy_key[32];
    unsigned char disc_keys[4][32];
    uint32_t rayman, legacy_slot, discs;
} NpStateMenuIdentity;
typedef int (*NpStateMenuDiscSlot)(void);
typedef void (*NpStateMenuBind)(const NpStateMenuIdentity *identity,
    volatile uint32_t *audio_records,volatile uint32_t *dma_raster_cost,NpStateMenuDiscSlot current_disc);

#define NP_STATE_PREVIEW_WIDTH 64u
#define NP_STATE_PREVIEW_HEIGHT 48u
enum { NP_SLOT_EMPTY, NP_SLOT_READY, NP_SLOT_LEGACY, NP_SLOT_UNREADABLE };
enum { NP_SLOT_STAY, NP_SLOT_QUEUED, NP_SLOT_RECOVERED, NP_SLOT_WRONG_DISC };
typedef struct {
    _Alignas(4) uint16_t pixels[NP_STATE_PREVIEW_WIDTH*NP_STATE_PREVIEW_HEIGHT];
    uint8_t status, disc;
    uint16_t reserved;
} NpStateSlotPreview;
const NpStateSlotPreview *np_state_slots_refresh(void);
int np_state_slot_request(unsigned command,unsigned slot);

void np_state_cd_assert_irq(unsigned line);
void np_state_timer_assert_irq(unsigned line);
void np_state_dma_assert_irq(unsigned line);

_Static_assert(sizeof(NpStateTestMailbox)==4140, "PS1 test mailbox layout");
#endif
