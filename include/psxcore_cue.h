#ifndef PSXCORE_CUE_H
#define PSXCORE_CUE_H

#include "psxcore_vcd.h"

#define NP_CUE_TEXT_LIMIT (16u * 1024u)
#define NP_CUE_TRACK_LIMIT 99u
#define NP_CUE_PATH_BYTES 264u

typedef struct {
    /* Open a regular read-only file and report its size. Return a handle or a negative error. */
    int (*open)(void *context, const char *path, uint32_t *bytes);
    int (*close)(void *context, int fd);
    int (*seek)(void *context, int fd, uint32_t offset);
    int (*read)(void *context, int fd, void *out, unsigned bytes);
} NpCueIo;

typedef struct {
    uint32_t bytes;
    uint16_t name;
} NpCueFile;

typedef struct {
    uint32_t start, end, file_start, index1;
    uint32_t pregap, postgap;
    uint8_t file, audio;
} NpCueTrack;

/* Caller owns the storage. Each open uses at most one live backing descriptor. */
typedef struct {
    const NpCueIo *io;
    void *context;
    int fd;
    unsigned active_file;
    uint32_t backing_offset;
    uint32_t image_bytes;
    uint32_t span_start, span_end, span_file_offset;
    unsigned span_file;
    unsigned files, tracks;
    char directory[NP_CUE_PATH_BYTES];
    char text[NP_CUE_TEXT_LIMIT + 1];
    NpCueFile bin[NP_CUE_TRACK_LIMIT];
    NpCueTrack track[NP_CUE_TRACK_LIMIT];
    unsigned char header[NP_VCD_HEADER_BYTES], identity[20];
} NpCue;

int np_cue_filename(const char *name);
const char *np_cue_open(NpCue *cue, const char *path, const NpCueIo *io, void *context);
/* For transports that cannot read at EOF. Return zero if the open CUE still
 * has exactly the measured size, or nonzero on mismatch or I/O failure. */
const char *np_cue_open_with_size_check(NpCue *cue, const char *path, const NpCueIo *io,
    void *context, int (*check_size)(void *context, int fd, uint32_t bytes));
int np_cue_close(NpCue *cue);
void np_cue_serial(NpCue *cue, char out[16], int *dashed);
/* Read at a byte offset in the virtual VCD, with ordinary short reads at EOF. */
int np_cue_read(NpCue *cue, uint32_t offset, void *buffer, unsigned bytes);

#endif
