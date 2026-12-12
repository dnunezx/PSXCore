/* Original bounded, transactional staged-image patch engine. */
#ifndef PSXCORE_PATCH_H
#define PSXCORE_PATCH_H
#include "psxcore_elf.h"
#define NP_PATCH_BYTES 32u
/* Includes file storage, shared runtime adapters and optional diagnostics.
 * Keep bounded headroom beyond the default installer; every entry retains
 * its complete expected bytes and the same transactional apply checks. */
#if (NP_STATE_PROBE && NP_IGR_DISPLAY_MENU) || NP_STATE_MENU
/* The checkpoint probe and Display install independent guarded patches. */
#define NP_PATCH_LIMIT 176u
#else
#define NP_PATCH_LIMIT 160u
#endif
typedef struct {
    uint32_t address, length;
    unsigned char expected[NP_PATCH_BYTES], replacement[NP_PATCH_BYTES];
} NpPatch;
typedef struct { unsigned count; NpPatch items[NP_PATCH_LIMIT]; } NpPatchSet;
const char *np_patch_add(NpPatchSet *set, uint32_t address,
    const void *expected, const void *replacement, size_t length);
/* Checks all bounds, expected bytes and overlap before changing any byte.
 * Caller verifies runtime fingerprint first; this is not an ELF/hash validator. */
const char *np_patch_apply(void *image, size_t size, const NpElf *elf, const NpPatchSet *set);
#endif
