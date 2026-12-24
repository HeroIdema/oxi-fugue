#include "cvout.h"

#include "cv.h"

static cvout_state_t state;
static bool ready;              /* cv_init() is done */
static uint8_t gates, strikes[HEADS];
static bool settling[HEADS];
static uint32_t since[HEADS];

cvout_state_t cvout_state(void) { return state; }

/* 1 V per octave. Notes the outputs can't reach move by octaves. */
static int32_t pitch_mv(int note)
{
    while (note < CV_ZERO_NOTE + CV_MIN_MV * 12 / 1000) note += 12;
    while (note > CV_ZERO_NOTE + CV_MAX_MV * 12 / 1000) note -= 12;
    int32_t scaled = (note - CV_ZERO_NOTE) * 1000;
    return (scaled + (scaled < 0 ? -6 : 6)) / 12;
}

void cvout_enable(const fugue_t *f, bool on)
{
    if (on == (state == CVOUT_ON || state == CVOUT_UNCALIBRATED)) return;
    if (!on) {
        gates_set(gates = 0);
        for (int i = 0; i < CV_COUNT; i++) cv_set_mv(i, 0);
        state = CVOUT_OFF;
        return;
    }
    if (!ready && !cv_init()) {     /* sets everything to 0 V, gates low */
        state = CVOUT_ERROR;
        return;
    }
    ready = true;
    gates_set(gates = 0);
    for (int i = 0; i < HEADS; i++) {
        /* A note that is sounding already comes in now, the rest wait for their next one. */
        strikes[i] = (uint8_t)(f->heads[i].strikes - (f->heads[i].sounding_count ? 1 : 0));
        settling[i] = false;
    }
    state = cv_calibrated() ? CVOUT_ON : CVOUT_UNCALIBRATED;
}

void cvout_update(const fugue_t *f, uint32_t now_us)
{
    if (state != CVOUT_ON && state != CVOUT_UNCALIBRATED) return;
    uint8_t mask = 0;
    for (int i = 0; i < HEADS; i++) {
        const head_t *h = &f->heads[i];
        if (h->strikes != strikes[i]) {
            strikes[i] = h->strikes;
            cv_set_mv(i, pitch_mv(h->top_note));
            cv_set_mv(HEADS + i, h->struck_velocity * 5000 / 127);
            settling[i] = true;
            since[i] = now_us;
        } else if (settling[i] && now_us - since[i] >= CV_SETTLE_US) {
            settling[i] = false;
        }
        if (h->sounding_count && !settling[i]) mask |= (uint8_t)(1u << i);
    }
    if (mask != gates) gates_set(gates = mask);
}
