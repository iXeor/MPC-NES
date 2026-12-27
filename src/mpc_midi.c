#include "mpc_midi.h"

int mpc_midi_feed(mpc_midi_parser_t *p, unsigned char byte, unsigned char msg[3])
{
    unsigned char need;
    if (!p || !msg)
        return 0;
    if (byte >= 0xf8)
        return 0;
    if (byte & 0x80) {
        p->status = byte >= 0xf0 ? 0 : byte;
        p->count = 0;
        return 0;
    }
    if (!p->status)
        return 0;
    need = (p->status & 0xe0) == 0xc0 ? 1 : 2;
    p->data[p->count++] = byte;
    if (p->count < need)
        return 0;
    msg[0] = p->status;
    msg[1] = p->data[0];
    msg[2] = need == 2 ? p->data[1] : 0;
    p->count = 0;
    return 1;
}
