#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../src/midiout.h"
#include "midi.h"

/* A driver with the SDK's 256-byte buffer, and wires at their real speed. */
static uint32_t now, wire[2]; static bool usb = true;
static uint32_t clock_sent[2][10000], worst[2]; static int clocks_in[2], clocks_out[2], got[2], last[2], offs_out[2];
bool midi_usb_connected(void) { return usb; }
bool midi_write(midi_port_t port, const uint8_t *b, size_t n)
{
    int i = port == MIDI_USB; uint32_t us = i ? 25 : 320;
    if ((int32_t)(wire[i] - now) < 0) wire[i] = now;
    if ((wire[i] - now) / us + n > 256) return false;
    wire[i] += (uint32_t)n * us;
    if (b[0] >= 0xF8) { assert(n == 1); uint32_t late = wire[i] - clock_sent[i][clocks_out[i]++]; if (late > worst[i]) worst[i] = late; }
    else { assert(n == 3); got[i]++; if ((b[0] & 0xF0) == 0x80) offs_out[i]++; else { int id = b[1] | b[2] << 7; assert(id > last[i] || last[i] - id > 8000); last[i] = id; } }
    return true;
}
static void clock_now(void) { for (int i = 0; i < 2; i++) clock_sent[i][clocks_in[i]++] = now; midiout_send(true, true, 0xF8, 0, 0); }

int main(void)
{
    /* clocks at 300 BPM through bursts far worse than a load: late by one message at most, everything else in order */
    now = 0xFFF00000u; wire[0] = wire[1] = now; last[0] = last[1] = -1; int id = 0, sent = 0;
    for (int t = 0; t < 40000; t++) {
        now += (uint32_t)(50 + rand() % 200);
        if (t % 55 == 0) clock_now();
        if (t % 1500 == 0) for (int k = 0; k < 64; k++) { midiout_send(true, true, 0x90, (uint8_t)(id & 127), (uint8_t)(id >> 7 & 127)); id++; sent++; }
        midiout_flush(now);
    }
    for (int k = 0; k < 3000; k++) { now += 200; midiout_flush(now); }
    assert(clocks_out[0] == clocks_in[0] && clocks_out[1] == clocks_in[1] && got[0] == sent && got[1] == sent);
    printf("clock at worst %.2f ms late on TRS, %.2f ms on USB\n", worst[0] / 1000.0, worst[1] / 1000.0);
    assert(worst[0] <= 2000 && worst[1] <= 1000);

    /* too much at once: notes are left out, note-offs never */
    for (int k = 0; k < 600; k++) { midiout_send(true, true, 0x90, (uint8_t)(id & 127), (uint8_t)(id >> 7 & 127)); id++; }
    for (int k = 0; k < 160; k++) midiout_send(true, true, 0x80, 1, 0);
    for (int k = 0; k < 8000; k++) { now += 200; midiout_flush(now); }
    assert(offs_out[0] == 160 && offs_out[1] == 160 && got[0] < sent + 600);
    /* unplugged USB forgets, TRS goes on; and only the chosen port gets it */
    usb = false; int g0 = got[0], g1 = got[1]; midiout_send(true, true, 0x80, 1, 0); midiout_flush(now); usb = true; midiout_flush(now); assert(got[0] == g0 + 1 && got[1] == g1);
    now += 9000; midiout_send(false, true, 0x80, 1, 0); midiout_flush(now); assert(got[0] == g0 + 1 && got[1] == g1 + 1);
    puts("MIDI out passed");
}
