/* Read-only BIN/CUE view of the POPS VCD byte stream. */
#include "psxcore_cue.h"
#include "psxcore_cdtoc.h"
#include "psxcore_hash.h"
#include <limits.h>
#include <string.h>

#define NO_INDEX UINT32_MAX

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int equal(const char *left, const char *right)
{
    while (*left && lower(*left) == lower(*right)) {
        ++left;
        ++right;
    }
    return lower(*left) == lower(*right);
}

static int extension(const char *name, const char *suffix)
{
    size_t length = name ? strlen(name) : 0;
    return length > 4 && equal(name + length - 4, suffix);
}

int np_cue_filename(const char *name)
{
    return extension(name, ".cue");
}

static int space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static char *token(char **next)
{
    char *start = *next;
    while (space(*start))
        ++start;
    if (!*start)
        return NULL;
    char *end = start;
    if (*start == '"') {
        ++start;
        end = start;
        while (*end && *end != '"')
            ++end;
        if (*end != '"' || (end[1] && !space(end[1])))
            return NULL;
    } else {
        while (*end && !space(*end))
            ++end;
    }
    *next = *end ? end + 1 : end;
    *end = 0;
    return start;
}

static int end_of_line(const char *line)
{
    while (space(*line))
        ++line;
    return !*line;
}

static int digit(char c)
{
    return c >= '0' && c <= '9';
}

static int number(const char *s)
{
    if (!s || !digit(s[0]))
        return -1;
    if (!s[1])
        return s[0] - '0';
    return digit(s[1]) && !s[2] ? 10 * (s[0] - '0') + s[1] - '0' : -1;
}

static int msf(const char *s)
{
    if (!s || strlen(s) != 8 || s[2] != ':' || s[5] != ':' ||
        !digit(s[0]) || !digit(s[1]) || !digit(s[3]) || !digit(s[4]) ||
        !digit(s[6]) || !digit(s[7]))
        return -1;
    int minutes = 10 * (s[0] - '0') + s[1] - '0';
    int seconds = 10 * (s[3] - '0') + s[4] - '0';
    int frames = 10 * (s[6] - '0') + s[7] - '0';
    return seconds < 60 && frames < 75 ? (minutes * 60 + seconds) * 75 + frames : -1;
}

static int bin_name(char *name)
{
    if (!extension(name, ".bin"))
        return 0;
    char *part = name;
    for (char *p = name; ; ++p) {
        if (*p == '\\')
            *p = '/';
        if (*p == '/' || !*p) {
            size_t length = (size_t)(p - part);
            if (!length || (length == 1 && part[0] == '.') ||
                (length == 2 && part[0] == '.' && part[1] == '.'))
                return 0;
            if (!*p)
                return 1;
            part = p + 1;
        } else if ((unsigned char)*p < 32 || *p == 127 || *p == ':' ||
            *p == '"' || *p == '*' || *p == '?' || *p == '<' || *p == '>' || *p == '|') {
            return 0;
        }
    }
}

static int read_exact(NpCue *cue, int fd, void *out, unsigned bytes)
{
    unsigned char *buffer = out;
    while (bytes) {
        int got = cue->io->read(cue->context, fd, buffer, bytes);
        if (got <= 0 || (unsigned)got > bytes)
            return -1;
        bytes -= (unsigned)got;
        buffer += got;
    }
    return 0;
}

static int open_bin(NpCue *cue, unsigned file, uint32_t *bytes)
{
    char path[NP_CUE_PATH_BYTES];
    size_t prefix = strlen(cue->directory);
    const char *name = cue->text + cue->bin[file].name;
    size_t length = strlen(name);
    if (length >= sizeof(path) - prefix)
        return -1;
    memcpy(path, cue->directory, prefix);
    memcpy(path + prefix, name, length + 1);
    return cue->io->open(cue->context, path, bytes);
}

static const char *parse(NpCue *cue, char *line)
{
    NpCueTrack *track = NULL;
    int pending_file = 0;
    int32_t index0 = -1;
    while (*line) {
        char *next = line;
        while (*next && *next != '\n')
            ++next;
        if (*next)
            *next++ = 0;
        char *args = line;
        char *command = token(&args);
        line = next;
        if (!command) {
            if (!end_of_line(args))
                return "cue-syntax";
            continue;
        }
        if (equal(command, "REM") || equal(command, "TITLE") || equal(command, "PERFORMER") ||
            equal(command, "CATALOG") || equal(command, "SONGWRITER") || equal(command, "ISRC"))
            continue;

        if (equal(command, "FILE")) {
            char *name = token(&args);
            char *type = token(&args);
            if (!name || !type || !equal(type, "BINARY") || !end_of_line(args) || !bin_name(name))
                return "cue-binary-file";
            if (pending_file || cue->files == NP_CUE_TRACK_LIMIT)
                return "cue-file-order";
            cue->bin[cue->files++].name = (uint16_t)(name - cue->text);
            pending_file = 1;
        } else if (equal(command, "TRACK")) {
            int sequence = number(token(&args));
            char *type = token(&args);
            if (!cue->files || !type || !end_of_line(args) || sequence != (int)cue->tracks + 1 ||
                cue->tracks == NP_CUE_TRACK_LIMIT || (track && track->index1 == NO_INDEX))
                return "cue-track-order";
            int audio = equal(type, "AUDIO");
            if ((!audio && !equal(type, "MODE2/2352")) || audio == !cue->tracks)
                return "cue-track-mode";
            track = &cue->track[cue->tracks++];
            track->file = (uint8_t)(cue->files - 1);
            track->audio = (uint8_t)audio;
            track->index1 = NO_INDEX;
            index0 = -1;
            pending_file = 0;
        } else if (equal(command, "INDEX")) {
            int index = number(token(&args));
            int position = msf(token(&args));
            if (!track || pending_file || !end_of_line(args) || position < 0 ||
                track->index1 != NO_INDEX || track->postgap)
                return "cue-index";
            if (!index && index0 < 0)
                index0 = position;
            else if (index == 1 && index0 <= position) {
                track->index1 = (uint32_t)position;
                track->file_start = index0 < 0 ? track->index1 : (uint32_t)index0;
            } else
                return "cue-index";
        } else if (equal(command, "PREGAP") || equal(command, "POSTGAP")) {
            int gap = msf(token(&args));
            int pre = equal(command, "PREGAP");
            if (!track || pending_file || !track->audio || !end_of_line(args) || gap <= 0)
                return "cue-gap";
            if (pre && track->index1 == NO_INDEX && index0 < 0 && !track->pregap)
                track->pregap = (uint32_t)gap;
            else if (!pre && track->index1 != NO_INDEX && !track->postgap)
                track->postgap = (uint32_t)gap;
            else
                return "cue-gap";
        } else
            return "cue-unsupported-directive";
    }
    if (!track || pending_file || track->index1 == NO_INDEX || cue->track[0].index1)
        return "cue-first-or-last-track";
    return NULL;
}

static unsigned char bcd(unsigned value)
{
    return (unsigned char)((value / 10) * 16 + value % 10);
}

static void write_msf(unsigned char *out, uint32_t frames)
{
    out[0] = bcd(frames / 4500);
    out[1] = bcd(frames / 75 % 60);
    out[2] = bcd(frames % 75);
}

static void write_le32(unsigned char *out, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        out[i] = (unsigned char)(value >> (i * 8));
}

static const char *layout(NpCue *cue, NpSha1 *hash)
{
    for (unsigned i = 0; i < cue->files; ++i) {
        uint32_t bytes;
        int fd = open_bin(cue, i, &bytes);
        if (fd < 0)
            return "cue-bin-open";
        if (cue->io->close(cue->context, fd) < 0)
            return "cue-bin-close";
        if (!bytes || bytes > INT32_MAX || bytes % NP_VCD_SECTOR_BYTES)
            return "cue-bin-size";
        cue->bin[i].bytes = bytes;
        unsigned char encoded_size[4];
        write_le32(encoded_size, bytes);
        np_sha1_update(hash, encoded_size, sizeof(encoded_size));
    }

    unsigned char *header = cue->header;
    header[0] = 0x41;
    header[2] = 0xa0;
    header[7] = 1;
    header[8] = 0x20;
    header[10] = cue->track[cue->tracks - 1].audio ? 1 : 0x41;
    header[12] = 0xa1;
    header[17] = bcd(cue->tracks);
    header[20] = header[10];
    header[22] = 0xa2;

    uint32_t sectors = 0;
    for (unsigned i = 0; i < cue->tracks; ++i) {
        NpCueTrack *track = &cue->track[i];
        const NpCueTrack *next = i + 1 < cue->tracks ? track + 1 : NULL;
        uint32_t file_sectors = cue->bin[track->file].bytes / NP_VCD_SECTOR_BYTES;
        uint32_t end = next && next->file == track->file ? next->file_start : file_sectors;
        int first_in_file = !i || (track - 1)->file != track->file;
        if ((first_in_file && track->file_start) || track->index1 >= end || end > file_sectors)
            return "cue-track-bounds";

        uint32_t index1 = sectors + track->pregap + track->index1 - track->file_start;
        track->start = sectors;
        sectors += track->pregap + end - track->file_start + track->postgap;
        track->end = sectors;
        if (sectors >= 100 * 4500 - 150)
            return "cue-disc-size";

        unsigned char *record = header + 30 + 10 * i;
        record[0] = track->audio ? 1 : 0x41;
        record[2] = bcd(i + 1);
        write_msf(record + 3, index1);
        write_msf(record + 7, index1 + 150);
    }

    write_msf(header + 27, sectors + 150);
    memcpy(header + 0x400, "kHn\x20", 4);
    write_le32(header + 0x408, sectors);
    write_le32(header + 0x40c, sectors);
    cue->image_bytes = NP_VCD_DATA_OFFSET + sectors * NP_VCD_SECTOR_BYTES;
    uint32_t last, tracks;
    if (np_cd_toc_geometry(header, 1024, sectors, &last, &tracks))
        return "cue-toc";
    np_sha1_update(hash, header, sizeof(cue->header));
    np_sha1_final(hash, cue->identity);
    return np_vcd_check(header, sizeof(cue->header), cue->image_bytes, NULL);
}

const char *np_cue_open_with_size_check(NpCue *cue, const char *path, const NpCueIo *io,
    void *context, int (*check_size)(void *context, int fd, uint32_t bytes))
{
    memset(cue, 0, sizeof(*cue));
    cue->fd = -1;
    cue->io = io;
    cue->context = context;

    size_t prefix = 0;
    for (size_t i = 0; path[i]; ++i)
        if (path[i] == '/' || path[i] == '\\')
            prefix = i + 1;
    if (!np_cue_filename(path) || prefix >= sizeof(cue->directory))
        return "cue-path";
    memcpy(cue->directory, path, prefix);

    uint32_t size;
    int fd = io->open(context, path, &size);
    if (fd < 0)
        return "cue-open";
    int result = !size || size > NP_CUE_TEXT_LIMIT ? -1 : read_exact(cue, fd, cue->text, size);
    char trailing;
    if (!result)
        result = check_size ? check_size(context, fd, size) : io->read(context, fd, &trailing, 1);
    if (io->close(context, fd) < 0 || result || memchr(cue->text, 0, size))
        return "cue-text";

    NpSha1 hash;
    np_sha1_init(&hash);
    np_sha1_update(&hash, cue->text, size);
    char *text = cue->text;
    if (size >= 3 && !memcmp(text, "\xef\xbb\xbf", 3))
        text += 3;
    const char *error = parse(cue, text);
    return error ? error : layout(cue, &hash);
}

const char *np_cue_open(NpCue *cue, const char *path, const NpCueIo *io, void *context)
{
    return np_cue_open_with_size_check(cue, path, io, context, NULL);
}

int np_cue_close(NpCue *cue)
{
    if (cue->fd < 0)
        return 0;
    int fd = cue->fd;
    cue->fd = -1;
    return cue->io->close(cue->context, fd);
}

static int read_bin(NpCue *cue, unsigned file, uint32_t offset, void *out, unsigned bytes)
{
    if (cue->fd < 0 || cue->active_file != file) {
        if (np_cue_close(cue) < 0)
            return -1;
        uint32_t measured;
        cue->fd = open_bin(cue, file, &measured);
        if (cue->fd < 0)
            return -1;
        if (measured != cue->bin[file].bytes) {
            np_cue_close(cue);
            return -1;
        }
        cue->active_file = file;
        cue->backing_offset = 0;
    }
    if ((cue->backing_offset != offset && cue->io->seek(cue->context, cue->fd, offset) < 0) ||
        read_exact(cue, cue->fd, out, bytes)) {
        np_cue_close(cue);
        return -1;
    }
    cue->backing_offset = offset + bytes;
    return 0;
}

static void map_span(NpCue *cue, uint32_t position)
{
    unsigned index = 0;
    while (position >= cue->track[index].end * NP_VCD_SECTOR_BYTES)
        ++index;
    const NpCueTrack *track = &cue->track[index];
    uint32_t start = (track->start + track->pregap) * NP_VCD_SECTOR_BYTES;
    uint32_t end = (track->end - track->postgap) * NP_VCD_SECTOR_BYTES;
    cue->span_file = NP_CUE_TRACK_LIMIT;
    if (position < start) {
        cue->span_start = track->start * NP_VCD_SECTOR_BYTES;
        cue->span_end = start;
    } else if (position >= end) {
        cue->span_start = end;
        cue->span_end = track->end * NP_VCD_SECTOR_BYTES;
    } else {
        cue->span_start = start;
        cue->span_file = track->file;
        cue->span_file_offset = track->file_start * NP_VCD_SECTOR_BYTES;
        /* Keep consecutive tracks in the same BIN in one cached read span. */
        while (index + 1 < cue->tracks && !cue->track[index].postgap &&
            cue->track[index + 1].file == track->file && !cue->track[index + 1].pregap) {
            ++index;
            end = (cue->track[index].end - cue->track[index].postgap) * NP_VCD_SECTOR_BYTES;
        }
        cue->span_end = end;
    }
}

int np_cue_read(NpCue *cue, uint32_t offset, void *buffer, unsigned bytes)
{
    if (offset >= cue->image_bytes)
        return 0;
    if (bytes > cue->image_bytes - offset)
        bytes = cue->image_bytes - offset;
    unsigned char *out = buffer;
    unsigned remaining = bytes;
    while (remaining) {
        if (offset < NP_VCD_DATA_OFFSET) {
            uint32_t end = offset < sizeof(cue->header) ? sizeof(cue->header) : NP_VCD_DATA_OFFSET;
            unsigned take = remaining < end - offset ? remaining : end - offset;
            if (offset < sizeof(cue->header))
                memcpy(out, cue->header + offset, take);
            else
                memset(out, 0, take);
            offset += take;
            out += take;
            remaining -= take;
            continue;
        }
        uint32_t position = offset - NP_VCD_DATA_OFFSET;
        if (position < cue->span_start || position >= cue->span_end)
            map_span(cue, position);
        unsigned available = cue->span_end - position;
        unsigned take = remaining < available ? remaining : available;
        if (cue->span_file == NP_CUE_TRACK_LIMIT)
            memset(out, 0, take);
        else if (read_bin(cue, cue->span_file, cue->span_file_offset + position - cue->span_start, out, take))
            return bytes == remaining ? -1 : (int)(bytes - remaining);
        offset += take;
        out += take;
        remaining -= take;
    }
    return (int)bytes;
}
