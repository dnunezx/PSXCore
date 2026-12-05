#ifndef PSXCORE_CARD_BUS_H
#define PSXCORE_CARD_BUS_H

#include <sio2man.h>
#include <errno.h>
#include <string.h>

enum {
    NP_CARD_PAGE_BYTES = 128,
    NP_CARD_PAGES = 1024,
    NP_CARD_NEW_FLAG = 8,
};

typedef struct {
    void (*start)(void);
    int (*transfer)(sio2_transfer_data_t *);
    void (*end)(void);
} NpCardBus;

static inline int np_card_transfer(const NpCardBus *bus, unsigned char *request,
    unsigned char *reply, unsigned length)
{
    enum { SLOT2_SIO2_PORT = 3 };
    sio2_transfer_data_t packet = {0};
    packet.port_ctrl1[SLOT2_SIO2_PORT] = 0xffc00505;
    packet.port_ctrl2[SLOT2_SIO2_PORT] = 0x000201f4;
    packet.regdata[0] = 0x40 | SLOT2_SIO2_PORT | (length << 8) | (length << 18);
    packet.in_size = packet.out_size = length;
    packet.in = request;
    packet.out = reply;
    memset(reply, 0, length);

    bus->start();
    int result = bus->transfer(&packet);
    bus->end();
    return result > 0 && (packet.stat6c & 0xf000) == 0x1000 ? 0 : -EIO;
}

static inline int np_card_read_frame(const NpCardBus *bus, unsigned frame,
    unsigned char data[NP_CARD_PAGE_BYTES], unsigned *new_card)
{
    unsigned char request[140] = {0x81, 'R', 0, 0, frame >> 8, frame};
    unsigned char reply[sizeof(request)];
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        DelayThread(10000);
        if (np_card_transfer(bus, request, reply, sizeof(request)) < 0 ||
            reply[2] != 0x5a || reply[3] != 0x5d || reply[6] != 0x5c ||
            reply[7] != 0x5d || reply[8] != request[4] || reply[9] != request[5] ||
            reply[139] != 0x47)
            continue;
        unsigned char checksum = reply[8] ^ reply[9];
        for (unsigned i = 0; i < NP_CARD_PAGE_BYTES; ++i)
            checksum ^= reply[10 + i];
        if (checksum == reply[138]) {
            memcpy(data, reply + 10, NP_CARD_PAGE_BYTES);
            if (new_card)
                *new_card = reply[1] & NP_CARD_NEW_FLAG;
            return 0;
        }
    }
    return -EIO;
}

static inline int np_card_write_frame(const NpCardBus *bus, unsigned frame,
    const unsigned char data[NP_CARD_PAGE_BYTES])
{
    unsigned char request[138] = {0x81, 'W', 0, 0, frame >> 8, frame};
    unsigned char reply[sizeof(request)];
    unsigned char checksum = request[4] ^ request[5];
    for (unsigned i = 0; i < NP_CARD_PAGE_BYTES; ++i) {
        request[6 + i] = data[i];
        checksum ^= data[i];
    }
    request[134] = checksum;
    DelayThread(20000);
    /* A missing acknowledgement can mean an uncertain write. Keep the
     * recovery image and let the caller stop the transaction. */
    if (np_card_transfer(bus, request, reply, sizeof(request)) < 0 ||
        reply[2] != 0x5a || reply[3] != 0x5d || reply[135] != 0x5c ||
        reply[136] != 0x5d || reply[137] != 0x47)
        return -EIO;
    /* The read helper waits 10 ms before its first request. Let the card
     * settle for at least 20 ms after a successful write, as PS2SDK does. */
    DelayThread(10000);
    return 0;
}

#endif
