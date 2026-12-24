/* Turns time, or incoming MIDI clock, into sequencer ticks (PPQN per quarter). No hardware calls. */
#ifndef TEMPO_H
#define TEMPO_H

#include <stdbool.h>
#include <stdint.h>

#include "fugue.h"

typedef struct {
    uint16_t bpm;
    bool external;          /* follow MIDI clock */
    uint32_t last_us;
    uint64_t acc;
    uint32_t pulse_us, interval_us;
    uint8_t owed;           /* ticks still to come before the next MIDI clock */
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

#endif
