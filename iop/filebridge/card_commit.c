#include "irx_imports.h"
#include "../cardread/card_bus.h"
#include "card_commit.h"
#include "psxcore_mmce.h"

static int wrote_to_card;

/* POPS loads its own SIO2MAN and PADMAN after transfer. Resolve the three
 * memory-card operations from the checked POPS runtime's native module.
 * Using its start/end routines keeps transfers serialized with PADMAN. */
static int native_card_bus(NpCardBus *bus)
{
    iop_library_t request = {.version = 0x203, .name = "sio2man"};
    const uintptr_t *exports = QueryLibraryEntryTable(&request);
    lc_internals_t *core = GetLoadcoreInternalData();
    if (!exports || !core)
        return -ENODEV;
    ModuleInfo_t *module = core->image_info;
    for (unsigned i = 0; module && i < 256; ++i, module = module->next) {
        uintptr_t base = module->text_start;
        if (!base || base > 0x200000 - 0xfc0 || (base & 3) ||
            module->version != 0x205 || module->text_size != 0xf10 ||
            (uintptr_t)exports != base + 0xc44)
            continue;
        const iop_library_t *library = (const void *)(base + 0xc30);
        if (library->version != 0x203 || memcmp(library->name, "sio2man", 8) ||
            exports[24] != base + 0x924 || exports[25] != base + 0xa64 ||
            exports[26] != base + 0xabc)
            return -ENODEV;
        bus->start = (void (*)(void))exports[24];
        bus->transfer = (int (*)(sio2_transfer_data_t *))exports[25];
        bus->end = (void (*)(void))exports[26];
        return 0;
    }
    return -ENODEV;
}

static int check_card(const NpCardBus *bus, const unsigned char *snapshot,
    unsigned *new_card)
{
    unsigned char page[NP_CARD_PAGE_BYTES];
    for (unsigned frame = 0; frame < NP_CARD_PAGES; ++frame) {
        unsigned flag;
        if (np_card_read_frame(bus, frame, page, &flag) < 0)
            return -EIO;
        if ((!frame && wrote_to_card && flag) || (frame && flag != *new_card) ||
            memcmp(page, snapshot + frame * NP_CARD_PAGE_BYTES, sizeof(page)))
            return -ENODEV;
        *new_card = flag;
    }
    return 0;
}

/* The PS1 directory occupies pages 1–15. Put new data on the card before
 * publishing its directory. The staged image stays intact on any error. */
static int write_range(const NpCardBus *bus, int fd, unsigned first, unsigned end,
    unsigned char *snapshot, unsigned *new_card, unsigned *changed)
{
    unsigned char block[NP_MMCE_SNAPSHOT_CHUNK], observed[NP_CARD_PAGE_BYTES];
    unsigned offset = first * NP_CARD_PAGE_BYTES;
    if (iomanX_lseek(fd, offset, 0) != (int)offset)
        return -EIO;
    unsigned stride = sizeof(block) / NP_CARD_PAGE_BYTES;
    for (unsigned base = first; base < end; base += stride) {
        if (iomanX_read(fd, block, sizeof(block)) != sizeof(block))
            return -EIO;
        for (unsigned i = 0; i < stride; ++i) {
            unsigned frame = base + i;
            unsigned char *prior = snapshot + frame * NP_CARD_PAGE_BYTES;
            const unsigned char *next = block + i * NP_CARD_PAGE_BYTES;
            if (!memcmp(prior, next, NP_CARD_PAGE_BYTES))
                continue;

            unsigned flag;
            if (np_card_read_frame(bus, frame, observed, &flag) < 0 ||
                flag != *new_card || memcmp(prior, observed, sizeof(observed)))
                return -ENODEV;
            if (np_card_write_frame(bus, frame, next) < 0 ||
                np_card_read_frame(bus, frame, observed, &flag) < 0 ||
                flag || memcmp(next, observed, sizeof(observed)))
                return -EIO;
            *new_card = 0;
            wrote_to_card = 1;
            memcpy(prior, next, NP_CARD_PAGE_BYTES);
            ++*changed;
        }
    }
    return 0;
}

int np_commit_physical_card(const char *pending, unsigned char *snapshot, int standard_card)
{
    NpCardBus bus;
    int error = native_card_bus(&bus);
    if (error)
        return error;
    int fd = iomanX_open(pending, FIO_O_RDONLY, 0);
    if (fd < 0)
        return fd;

    unsigned new_card = 0, changed = 0;
    if (standard_card) {
        unsigned char list[NP_CARD_BAD_SECTOR_BYTES];
        if (iomanX_lseek(fd, NP_CARD_BAD_SECTOR_OFFSET, 0) != NP_CARD_BAD_SECTOR_OFFSET ||
            iomanX_read(fd, list, sizeof(list)) != sizeof(list))
            error = -EIO;
        else if (memcmp(list, snapshot + NP_CARD_BAD_SECTOR_OFFSET, sizeof(list)))
            error = -EINVAL;
    }
    if (!error)
        error = check_card(&bus, snapshot, &new_card);
    if (!error)
        error = write_range(&bus, fd, 16, NP_CARD_PAGES, snapshot, &new_card, &changed);
    if (!error)
        error = write_range(&bus, fd, 0, 16, snapshot, &new_card, &changed);
    int closed = iomanX_close(fd);
    return error ? error : closed < 0 ? closed : (int)changed;
}
