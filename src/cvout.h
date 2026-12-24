/*
 * The playheads on the CV and gate outputs: pitch on CV 1-4, notes on gates
 * 1-4, velocity on CV 5-8. Follows the sequencer's state; off until turned on.
 */
#ifndef CVOUT_H
#define CVOUT_H

#include "fugue.h"

#define CV_ZERO_NOTE    36      /* the MIDI note at 0 V: most tunes then stay above it, for gear that ignores negative voltages */
#define CV_SETTLE_US    1000u   /* the gate waits this long for the pitch, and is low meanwhile, so every note triggers */

typedef enum { CVOUT_OFF, CVOUT_ON, CVOUT_UNCALIBRATED, CVOUT_ERROR } cvout_state_t;

cvout_state_t cvout_state(void);
void cvout_enable(const fugue_t *f, bool on);
void cvout_update(const fugue_t *f, uint32_t now_us);   /* often, from the main loop */

#endif
