#include "midiout.h"

#include "midi.h"

/*
 * Whatever is handed to the driver can't be overtaken any more. So it gets
 * only as much as the wire carries in the next moment, and the rest waits
 * here. When a queue fills up, new notes and controllers are left out but
 * note-offs still fit, so no note hangs.
 */
#define QUEUE       512
#define QUEUE_KEEP  160     /* room only note-offs may use */
#define FAST        32

typedef struct {
    midi_port_t port;
    uint32_t byte_us;       /* how long one byte takes */
    uint32_t ahead_us;      /* hand over more once less than this is under way */
    uint8_t data[QUEUE][3];
    uint32_t head, tail;
    uint8_t fast[FAST];
    uint32_t fast_head, fast_tail;
    uint32_t busy_until;
    bool busy;
} out_t;

/* TRS: 31250 baud. USB: a packet of 16 messages per millisecond, of which this uses about 10. */
static out_t outs[2] = {
    {.port = MIDI_TRS_OUT, .byte_us = 320, .ahead_us = 400},
    {.port = MIDI_USB, .byte_us = 33, .ahead_us = 500},
};

void midiout_send(bool trs, bool usb, uint8_t status, uint8_t data1, uint8_t data2)
{
    const bool wanted[2] = {trs, usb && midi_usb_connected()};
    for (int i = 0; i < 2; i++) {
        out_t *o = &outs[i];
        if (!wanted[i]) continue;
        if (status >= 0xF8) {
            if (o->fast_head - o->fast_tail < FAST) o->fast[o->fast_head++ % FAST] = status;
            continue;
        }
        uint8_t kind = status & 0xF0;
        bool can_miss = kind == 0x90 || (kind == 0xB0 && data1 < 120);
        if (QUEUE - (o->head - o->tail) <= (can_miss ? QUEUE_KEEP : 0u)) continue;
        uint8_t *m = o->data[o->head++ % QUEUE];
        m[0] = status;
        m[1] = data1;
        m[2] = data2;
    }
}

static bool put(out_t *o, uint32_t now, const uint8_t *bytes, uint32_t len)
{
    if (!midi_write(o->port, bytes, len)) return false;
    if (!o->busy) o->busy_until = now;
    o->busy_until += len * o->byte_us;
    o->busy = true;
    return true;
}

void midiout_flush(uint32_t now)
{
    for (int i = 0; i < 2; i++) {
        out_t *o = &outs[i];
        if (o->port == MIDI_USB && !midi_usb_connected()) {
            o->tail = o->head;
            o->fast_tail = o->fast_head;
            continue;
        }
        if (o->busy && (int32_t)(o->busy_until - now) <= 0) o->busy = false;
        while (o->fast_tail != o->fast_head && put(o, now, &o->fast[o->fast_tail % FAST], 1)) o->fast_tail++;
        if (o->fast_tail != o->fast_head) continue;
        while (o->tail != o->head && (!o->busy || o->busy_until - now < o->ahead_us) && put(o, now, o->data[o->tail % QUEUE], 3)) o->tail++;
    }
}
