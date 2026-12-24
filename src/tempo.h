/* Turns time, or incoming MIDI clock, into sequencer ticks (PPQN per quarter). No hardware calls. */
#ifndef TEMPO_H
#define TEMPO_H

#include <stdbool.h>
#include <stdint.h>

#include "fugue.h"

#define CLOCK_WINDOW 120            /* MIDI clocks: a second at 300 BPM */
#define CLOCK_AVERAGE_US 1000000u   /* the time to average the tempo over */
#define CLOCK_LOST_US 500000u

typedef struct {
    uint16_t bpm;
    bool external;          /* follow MIDI clock */
    uint32_t last_us;
    uint64_t acc;
    uint32_t pulse_us, interval_us;
    uint8_t owed;           /* ticks still to come before the next MIDI clock */
    uint32_t heard_us[CLOCK_WINDOW + 1];    /* when the last MIDI clocks came, a ring */
    uint8_t heard_at, heard;                /* the next place in it, and how many are in use */
    uint16_t heard_bpm;                     /* for the screen, 0 until known */
} tempo_t;

static inline void tempo_restart(tempo_t *t, uint32_t now)
{
    t->last_us = now;
    t->acc = 60000000u;     /* the first tick is due at once */
    t->owed = 0;
    t->interval_us = 0;
}

/* Internal clock: how many ticks are due. */
static inline int tempo_ticks(tempo_t *t, uint32_t now)
{
    uint32_t dt = now - t->last_us;
    t->last_us = now;
    if (t->external) {      /* the three ticks between two MIDI clocks, spread out */
        int n = 0;
        while (t->owed && t->interval_us &&
               now - t->pulse_us >= t->interval_us * (4u - t->owed) / 4) {
            t->owed--;
            n++;
        }
        return n;
    }
    if (dt > 100000) dt = 100000;
    t->acc += (uint64_t)dt * t->bpm * PPQN;
    int n = (int)(t->acc / 60000000u);
    t->acc %= 60000000u;
    return n;
}

/* A MIDI clock (24 per quarter) arrived: how many ticks to play now. */
static inline int tempo_pulse(tempo_t *t, uint32_t now)
{
    uint32_t dt = now - t->pulse_us;
    int n = t->owed + 1;    /* whatever was still owed, and this one */
    t->interval_us = dt < 500000 ? dt : 0;
    t->pulse_us = now;
    t->owed = PPQN / 24 - 1;
    return n;
}

/* Call for every MIDI clock, also while stopped: works out the tempo for the screen. */
static inline void tempo_listen(tempo_t *t, uint32_t now)
{
    int size = CLOCK_WINDOW + 1;
    if (t->heard && now - t->heard_us[(t->heard_at + size - 1) % size] >= CLOCK_LOST_US) t->heard = 0;
    if (!t->heard) t->heard_bpm = 0;
    t->heard_us[t->heard_at] = now;
    t->heard_at = (uint8_t)((t->heard_at + 1) % size);
    if (t->heard < size) t->heard++;
    int gaps = 0;
    uint32_t span = 0;
    while (gaps < t->heard - 1 && span < CLOCK_AVERAGE_US) {
        gaps++;
        span = now - t->heard_us[(t->heard_at + 2 * size - 1 - gaps) % size];
    }
    if (gaps < 12 || !span) return;     /* too short to tell */
    /* In tenths. The number only moves once it is clearly off, so it doesn't flicker between two. */
    int tenths = (int)((uint64_t)gaps * 25000000u / span), shown = t->heard_bpm * 10;
    if (tenths > 9990) tenths = 9990;
    if (tenths > shown + 7 || tenths < shown - 7) t->heard_bpm = (uint16_t)((tenths + 5) / 10);
}

/* The incoming tempo, or 0 when there is no clock. */
static inline int tempo_heard(const tempo_t *t, uint32_t now)
{
    int size = CLOCK_WINDOW + 1;
    return t->heard && now - t->heard_us[(t->heard_at + size - 1) % size] < CLOCK_LOST_US ? t->heard_bpm : 0;
}

#endif
