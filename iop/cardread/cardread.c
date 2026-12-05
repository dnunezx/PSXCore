/* Read PS1 pages through SIO2 in the bootstrap IOP, before POPS takes over. */
#include "irx_imports.h"
#include "psxcore_mmce.h"
#include "card_bus.h"

IRX_ID("psxcore_cardread", 1, 0);

static const NpCardBus bus = {sio2_mc_transfer_init, sio2_transfer, sio2_transfer_reset};
static unsigned next_frame;
static int opened;

static int card_init(iop_device_t *device)
{
    (void)device;
    return 0;
}

static int card_open(iop_file_t *file, const char *name, int flags, int mode)
{
    (void)mode;
    if (file->unit || strcmp(name, "/snapshot"))
        return -ENOENT;
    if (flags != FIO_O_RDONLY)
        return -EROFS;
    if (opened)
        return -EBUSY;
    next_frame = 0;
    opened = 1;
    return 0;
}

static int card_close(iop_file_t *file)
{
    (void)file;
    opened = 0;
    return 0;
}

static int card_read(iop_file_t *file, void *buffer, int size)
{
    (void)file;
    if (size < 0 || size % NP_CARD_PAGE_BYTES)
        return -EINVAL;

    unsigned char *out = buffer;
    int total = 0;
    while (total < size && next_frame < NP_CARD_PAGES) {
        if (np_card_read_frame(&bus, next_frame, out + total, NULL) < 0) {
            printf("PSXCORE MMCE read failed at frame %u\n", next_frame);
            return -EIO;
        }
        ++next_frame;
        total += NP_CARD_PAGE_BYTES;
    }
    return total;
}

static int card_devctl(iop_file_t *file, const char *name, int command,
    void *arg, unsigned arg_size, void *out, unsigned out_size)
{
    (void)arg;
    (void)out;
    if (file->unit || *name || arg_size || out_size || opened)
        return -EINVAL;

    unsigned char request[] = {0x81, 0x20, 0, 0, 0, 0};
    unsigned char reply[sizeof(request)];
    if ((unsigned)command == NP_MMCE_CARD_PING)
        return !np_card_transfer(&bus, request, reply, sizeof(request)) &&
            reply[2] == 0 && reply[3] == 0 && reply[4] == 0x27 && reply[5] == 0xff ? 0 : -ENODEV;
    if ((unsigned)command != NP_MMCE_CARD_RESET)
        return -EINVAL;
    /* On sd2psXtd, PS1 MMCE reset exits temporary PS1 mode. */
    request[1] = 0x27;
    return np_card_transfer(&bus, request, reply, sizeof(request));
}

static int deny(void)
{
    return -EROFS;
}

static s64 deny64(void)
{
    return -EROFS;
}

static iop_device_ops_t ops = {
    .init = card_init, .deinit = card_init, .open = card_open, .close = card_close,
    .read = card_read, .devctl = card_devctl,
    .format = (void *)deny, .write = (void *)deny, .lseek = (void *)deny,
    .ioctl = (void *)deny, .remove = (void *)deny, .mkdir = (void *)deny,
    .rmdir = (void *)deny, .dopen = (void *)deny, .dclose = (void *)deny,
    .dread = (void *)deny, .getstat = (void *)deny, .chstat = (void *)deny,
    .rename = (void *)deny, .chdir = (void *)deny, .sync = (void *)deny,
    .mount = (void *)deny, .umount = (void *)deny, .lseek64 = (void *)deny64,
    .ioctl2 = (void *)deny, .symlink = (void *)deny, .readlink = (void *)deny,
};

static iop_device_t device = {"psxcard", IOP_DT_FS | IOP_DT_FSEXT, 1, "PSXCore card reader", &ops};

int _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return iomanX_AddDrv(&device) == 0 ? MODULE_RESIDENT_END : MODULE_NO_RESIDENT_END;
}
