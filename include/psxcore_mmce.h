#ifndef PSXCORE_MMCE_H
#define PSXCORE_MMCE_H

#include "psxcore_file.h"
#include <string.h>

/* PS2-mode filesystem transport commands shared with MMCEMAN. */
#define NP_MMCEMAN_PING 1u
#define NP_MMCEMAN_SET_GAME_ID 8u

/* Experimental physical slot 2 to guest slot 1 snapshot transport. */
#define NP_MMCE_CARD_DEVICE "psxcard:"
#define NP_MMCE_CARD_PATH NP_MMCE_CARD_DEVICE "/snapshot"
#define NP_MMCE_CARD_RESET 0x50584d01u
#define NP_MMCE_CARD_PING 0x50584d04u
#define NP_MMCE_SNAPSHOT_CHUNK 1024u
#define NP_FILE_CTL_MMCE_CHUNK 0x50584d02u
#define NP_FILE_CTL_MMCE_FINISH 0x50584d03u
#define NP_CARD_SAVE_PATH_BYTES 64
#define NP_CARD_BAD_SECTOR_OFFSET (16u * 128u)
#define NP_CARD_BAD_SECTOR_BYTES (20u * 128u)

typedef struct {
    uint32_t offset;
    unsigned char data[NP_MMCE_SNAPSHOT_CHUNK];
} NpMmceSnapshotChunk;

static inline int np_card_has_sector_remaps(const unsigned char *list)
{
    for (unsigned offset = 0; offset < NP_CARD_BAD_SECTOR_BYTES; offset += 128) {
        if (memcmp(list + offset, "\xff\xff\xff\xff", 4))
            return 1;
    }
    return 0;
}

static inline int np_mmce_game_id_valid(const char *id)
{
    if (!id || strlen(id) != 10 || id[4] != '-')
        return 0;
    for (unsigned i = 0; i < 4; ++i)
        if (id[i] < 'A' || id[i] > 'Z')
            return 0;
    for (unsigned i = 5; i < 10; ++i)
        if (id[i] < '0' || id[i] > '9')
            return 0;
    return 1;
}

/* Root is a bound massN: name. A null ID selects the physical slot's journal. */
static inline void np_card_save_path(char path[NP_CARD_SAVE_PATH_BYTES],
    const char *root, const char *id, int pending)
{
    memcpy(path, root, 6);
    char *name = path + 6;
    if (id) {
        static const char prefix[] = "/POPS/psxcore-mmce-";
        memcpy(name, prefix, sizeof(prefix) - 1);
        name += sizeof(prefix) - 1;
        memcpy(name, id, 10);
        name += 10;
    } else {
        static const char prefix[] = "/POPS/psxcore-ps1-slot2";
        memcpy(name, prefix, sizeof(prefix) - 1);
        name += sizeof(prefix) - 1;
    }
    strcpy(name, pending ? ".pending.mcd" : ".last.mcd");
}

#endif
