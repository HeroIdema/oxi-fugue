#include "fugue.h"

#include <string.h>

const uint16_t div_ticks[DIV_COUNT] = {384, 192, 144, 128, 96, 72, 64, 48, 36, 32, 24, 16, 12};
const char *const div_names[DIV_COUNT] = {
    "1/1", "1/2", "1/4.", "1/2T", "1/4", "1/8.", "1/4T", "1/8", "1/16.", "1/8T", "1/16", "1/16T", "1/32"};
const char *const dir_names[DIR_COUNT] = {"FWD", "REV", "BOUNC", "RAND", "DRUNK"};
const char *const root_names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

const scale_t scales[SCALE_COUNT] = {
    {"MAJOR", 7, {0, 2, 4, 5, 7, 9, 11}},   {"MINOR", 7, {0, 2, 3, 5, 7, 8, 10}},
    {"DORIA", 7, {0, 2, 3, 5, 7, 9, 10}},   {"PHRYG", 7, {0, 1, 3, 5, 7, 8, 10}},
    {"LYDIA", 7, {0, 2, 4, 6, 7, 9, 11}},   {"MIXOL", 7, {0, 2, 4, 5, 7, 9, 10}},
    {"HARMI", 7, {0, 2, 3, 5, 7, 8, 11}},   {"MELOD", 7, {0, 2, 3, 5, 7, 9, 11}},
    {"PENTA", 5, {0, 2, 4, 7, 9}},          {"PENMI", 5, {0, 3, 5, 7, 10}},
    {"BLUES", 6, {0, 3, 5, 6, 7, 10}},      {"HIRAJ", 5, {0, 2, 3, 7, 8}},
    {"CHROM", 12, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}},
};

/* ---- Small helpers ---- */

static uint32_t rnd(fugue_t *f, uint32_t n)
{
    f->rng ^= f->rng << 13;
    f->rng ^= f->rng >> 17;
    f->rng ^= f->rng << 5;
    return (f->rng >> 8) % n;
}

static bool chance(fugue_t *f, int percent) { return (int)rnd(f, 100) < percent; }

static int semitone(const fugue_t *f, int degree)
{
    const scale_t *s = &scales[f->scale];
    int octave = degree >= 0 ? degree / s->count : -((s->count - 1 - degree) / s->count);
    return 12 * octave + s->semitones[degree - octave * s->count];
}

int fugue_note(const fugue_t *f, int degree)
{
    int note = 12 * (f->octave + 1) + f->root + semitone(f, degree);
    return note >= 0 && note <= 127 ? note : -1;
}

bool fugue_is_root(const fugue_t *f, int degree) { return degree % scales[f->scale].count == 0; }

int fugue_pattern_of(const fugue_t *f, int head) { return f->heads[head].own ? head : GLOBAL; }

/* ---- Notes ---- */

static void release(fugue_t *f, head_t *h)
{
    for (int i = 0; i < h->sounding_count; i++) {
        uint8_t *held = &f->held[h->sounding_channel][h->sounding[i]];
        if (*held && --*held == 0) f->send((uint8_t)(0x80 | h->sounding_channel), h->sounding[i], 0);
    }
    h->sounding_count = 0;
}

/* ---- Parameter locks ---- */

static const int8_t lock_min[LOCKS] = {1, 5, -14, 0, 0, 0, 0, 0};
static const int8_t lock_max[LOCKS] = {127, 100, 14, 100, 127, 127, 127, 127};

bool fugue_locked(const fugue_t *f, int head, int step, int lock) { return f->heads[head].locks[step][lock] != 0; }

bool fugue_has_locks(const fugue_t *f, int head, int step)
{
    for (int l = 0; l < LOCKS; l++)
        if (fugue_locked(f, head, step, l)) return true;
    return false;
}

int fugue_value(const fugue_t *f, int head, int step, int lock)
{
    const head_t *h = &f->heads[head];
    if (h->locks[step][lock]) return h->locks[step][lock] - LOCK_ZERO;
    switch (lock) {
    case LOCK_VELOCITY: return h->velocity;
    case LOCK_GATE: return h->gate;
    case LOCK_TRANSPOSE: return h->transpose;
    case LOCK_CHANCE: return 100;
    default: return h->cc_value[lock - LOCK_CC];
    }
}

uint8_t fugue_lock_byte(int lock, int value)
{
    if (value < lock_min[lock]) value = lock_min[lock];
    if (value > lock_max[lock]) value = lock_max[lock];
    return (uint8_t)(value + LOCK_ZERO);
}

void fugue_lock(fugue_t *f, int head, int step, int lock, int value)
{
    f->heads[head].locks[step][lock] = fugue_lock_byte(lock, value);
}

void fugue_unlock(fugue_t *f, int head, int step, int lock) { f->heads[head].locks[step][lock] = 0; }

/* Controllers in `mask` that are at a lock go back to where they rest. */
static void cc_rest(fugue_t *f, head_t *h, uint8_t mask)
{
    for (int i = 0; i < CCS; i++) {
        if (!(h->cc_locked & mask & 1u << i)) continue;
        if (h->cc_value[i] != CC_OFF) f->send((uint8_t)(0xB0 | h->cc_channel), h->cc[i], (uint8_t)h->cc_value[i]);
        h->cc_locked &= (uint8_t)~(1u << i);
    }
}

void fugue_set_cc(fugue_t *f, int head, int i, int number)
{
    cc_rest(f, &f->heads[head], (uint8_t)(1u << i));    /* the old one, first */
    f->heads[head].cc[i] = (uint8_t)number;
}

void fugue_set_cc_value(fugue_t *f, int head, int i, int value)
{
    head_t *h = &f->heads[head];
    h->cc_value[i] = (int16_t)value;
    if (value != CC_OFF) f->send((uint8_t)(0xB0 | h->channel), h->cc[i], (uint8_t)value);
}

static void send_locked_ccs(fugue_t *f, int head, int step)
{
    head_t *h = &f->heads[head];
    uint8_t now = 0;
    for (int i = 0; i < CCS; i++)
        if (h->locks[step][LOCK_CC + i]) now |= (uint8_t)(1u << i);
    cc_rest(f, h, h->cc_channel == h->channel ? (uint8_t)~now : 0xFF);
    h->cc_channel = h->channel;
    for (int i = 0; i < CCS; i++)
        if (now & 1u << i) f->send((uint8_t)(0xB0 | h->channel), h->cc[i], (uint8_t)fugue_value(f, head, step, LOCK_CC + i));
    h->cc_locked = now;
}

static void strike(fugue_t *f, int head, int step, uint16_t degrees)
{
    head_t *h = &f->heads[head];
    release(f, h);
    if (!h->on) return;
    int percent = fugue_value(f, head, step, LOCK_CHANCE);
    if (percent < 100 && !chance(f, percent)) {     /* skipped, with its controllers */
        cc_rest(f, h, 0xFF);
        return;
    }
    send_locked_ccs(f, head, step);     /* before the note, so it starts with them */
    int transpose = fugue_value(f, head, step, LOCK_TRANSPOSE);
    uint8_t velocity = (uint8_t)fugue_value(f, head, step, LOCK_VELOCITY);
    h->sounding_channel = h->channel;
    for (int d = 0; d < DEGREES; d++) {
        if (!(degrees & 1u << d)) continue;
        int note = fugue_note(f, d + transpose);
        if (note < 0) continue;
        note += 12 * h->octave;
        if (note < 0 || note > 127) continue;
        uint8_t *held = &f->held[h->channel][note];
        if (*held) f->send((uint8_t)(0x80 | h->channel), (uint8_t)note, 0);   /* strike it again */
        f->send((uint8_t)(0x90 | h->channel), (uint8_t)note, velocity);
        ++*held;
        h->sounding[h->sounding_count++] = (uint8_t)note;
        h->top_note = (uint8_t)note;
    }
    if (h->sounding_count) {
        h->struck_velocity = velocity;
        h->strikes++;
    }
    uint32_t ticks = (uint32_t)div_ticks[h->division] * (uint32_t)fugue_value(f, head, step, LOCK_GATE) / 100;
    h->off_in = (uint16_t)(ticks ? ticks : 1);
}

/* ---- Playheads ---- */

static int next_pos(fugue_t *f, head_t *h, int length)
{
    int pos = h->pos;
    if (pos < 0) {      /* the first step after a start */
        h->bounce = 1;
        return h->direction == DIR_REVERSE ? length - 1 : h->direction == DIR_RANDOM ? (int)rnd(f, (uint32_t)length) : 0;
    }
    if (pos >= length) pos %= length;   /* the pattern got shorter */
    switch (h->direction) {
    case DIR_REVERSE:
        return pos ? pos - 1 : length - 1;
    case DIR_BOUNCE:
        if (pos == length - 1) h->bounce = -1;
        if (pos == 0) h->bounce = 1;
        return pos + h->bounce;
    case DIR_RANDOM:
        return (int)rnd(f, (uint32_t)length);
    case DIR_DRUNK: {
        /* mostly one step either way, sometimes stands still or stumbles two */
        static const int8_t walk[] = {-1, -1, -1, 1, 1, 1, 1, 0, -2, 2};
        return (pos + walk[rnd(f, sizeof(walk))] + length) % length;
    }
    default:
        return pos + 1 < length ? pos + 1 : 0;
    }
}

void fugue_tick(fugue_t *f)
{
    if (!f->running) return;
    /* All note-offs of this tick go first, so a shared note isn't cut right after it starts. */
    for (int i = 0; i < HEADS; i++) {
        head_t *h = &f->heads[i];
        if (h->sounding_count && --h->off_in == 0) release(f, h);
    }
    for (int i = 0; i < HEADS; i++) {
        head_t *h = &f->heads[i];
        /* On the shared grid: a new speed falls into place. One that is off keeps walking, to come back in time. */
        if (f->tick % div_ticks[h->division]) continue;
        const pattern_t *p = &f->patterns[fugue_pattern_of(f, i)];
        h->pos = (int16_t)next_pos(f, h, p->length);
        strike(f, i, h->pos, p->steps[h->pos]);
    }
    f->tick++;
}

void fugue_start(fugue_t *f)
{
    fugue_stop(f);
    f->tick = 0;
    for (int i = 0; i < HEADS; i++) f->heads[i].pos = -1;
    f->running = true;
}

void fugue_stop(fugue_t *f)
{
    for (int i = 0; i < HEADS; i++) {
        release(f, &f->heads[i]);
        cc_rest(f, &f->heads[i], 0xFF);
    }
    f->running = false;
}

void fugue_set_on(fugue_t *f, int head, bool on)
{
    f->heads[head].on = on;
    if (on) return;
    release(f, &f->heads[head]);
    cc_rest(f, &f->heads[head], 0xFF);
}

void fugue_set_own(fugue_t *f, int head, bool own)
{
    pattern_t *mine = &f->patterns[head];
    if (own && !mine->length) *mine = f->patterns[GLOBAL];
    f->heads[head].own = own;
}

/* ---- Making tunes ---- */

/*
 * How it stays musical: an 8-step motif with notes mostly on the beat, moving
 * mostly by step, landing on notes of the home chord on the beats, and turning
 * back after a leap. The tune then repeats, answers, shifts and varies that
 * motif, and ends on the root. Playheads at different speeds keep meeting on
 * chord notes, so they fit together.
 */
#define MOTIF 8
#define REST  (-1)

typedef struct {
    int8_t degree[DEGREES];     /* the degrees to pick from, low to high */
    bool chord[DEGREES];
    int count;
} palette_t;

static void palette(const fugue_t *f, palette_t *p)
{
    static const bool minor[12] = {1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0};
    bool chromatic = scales[f->scale].count == 12;
    p->count = 0;
    /* The 8 degrees the pads show without scrolling; an octave and its root if that is more. */
    int range = scales[f->scale].count + 1 > 8 ? scales[f->scale].count + 1 : 8;
    for (int d = 0; d < range; d++) {
        int s = semitone(f, d) % 12;
        if (chromatic && !minor[s]) continue;   /* a tune needs fewer than 12 notes */
        p->degree[p->count] = (int8_t)d;
        p->chord[p->count++] = s == 0 || s == 3 || s == 4 || s == 7;
    }
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int nearest_chord(fugue_t *f, const palette_t *p, int i)
{
    int way = chance(f, 50) ? 1 : -1;
    for (int d = 0; d < p->count; d++) {
        for (int k = 0; k < 2; k++, way = -way) {
            int j = i + way * d;
            if (j >= 0 && j < p->count && p->chord[j]) return j;
        }
    }
    return i;
}

/* Fills m[from..7], continuing from note *at. */
static void make_motif(fugue_t *f, const palette_t *p, int8_t *m, int from, int *at)
{
    static const uint8_t weight[MOTIF] = {100, 22, 60, 30, 80, 22, 60, 34};
    int last = 0;
    for (int s = from; s < MOTIF; s++) {
        int percent = weight[s] * f->density / 50;
        if (s && !chance(f, clamp(percent, 0, 95))) {
            m[s] = REST;
            continue;
        }
        int move;
        if (last > 2 || last < -2) move = last > 0 ? -1 : 1;     /* after a leap, back by step */
        else if (chance(f, 12)) move = 0;
        else {
            int size = chance(f, 68) ? 1 : chance(f, 70) ? 2 : 3 + (int)rnd(f, 2);
            /* the further from the middle, the likelier to turn back */
            int up = 50 + (p->count / 2 - *at) * 9;
            move = chance(f, clamp(up, 8, 92)) ? size : -size;
        }
        int to = clamp(*at + move, 0, p->count - 1);
        if (s % 4 == 0) to = nearest_chord(f, p, to);
        last = to - *at;
        *at = to;
        m[s] = (int8_t)to;
    }
}

static int last_note(const int8_t *m, int before, int otherwise)
{
    for (int s = before - 1; s >= 0; s--)
        if (m[s] != REST) return m[s];
    return otherwise;
}

static void end_on_root(const fugue_t *f, const palette_t *p, int8_t *m)
{
    int s = MOTIF - 1;
    while (s > 0 && m[s] == REST) s--;
    int best = 0;
    for (int i = 0; i < p->count; i++) {
        int d = i - m[s], b = best - m[s];
        if (fugue_is_root(f, p->degree[i]) && d * d < b * b) best = i;
    }
    m[s] = (int8_t)best;
}

void fugue_randomize(fugue_t *f, int pattern)
{
    pattern_t *pat = &f->patterns[pattern];
    palette_t p;
    palette(f, &p);

    int8_t theme[2][MOTIF];     /* the tune's motif, and a second one for long patterns */
    int at = nearest_chord(f, &p, p.count / 2 - 1 + (int)rnd(f, 3));
    make_motif(f, &p, theme[0], 0, &at);
    make_motif(f, &p, theme[1], 0, &at);

    memset(pat->steps, 0, sizeof(pat->steps));
    int units = pat->length / MOTIF;
    for (int u = 0; u < units; u++) {
        const int8_t *t = theme[u / 4 % 2];
        int8_t m[MOTIF];
        memcpy(m, t, sizeof(m));
        int part = u % 4;
        if (part == 1 || part == 3) {           /* the answer: same start, new ending */
            at = last_note(t, MOTIF / 2, t[0]);
            make_motif(f, &p, m, MOTIF / 2, &at);
        } else if (part == 2) {                 /* the motif again, a little higher or lower */
            int shift = (chance(f, 50) ? 1 : -1) * (1 + (int)rnd(f, 2));
            for (int s = 0; s < MOTIF; s++)
                if (m[s] != REST) m[s] = (int8_t)clamp(m[s] + shift, 0, p.count - 1);
            m[0] = (int8_t)nearest_chord(f, &p, m[0]);
        }
        if (part == 3 || u == units - 1) end_on_root(f, &p, m);
        for (int s = 0; s < MOTIF; s++)
            if (m[s] != REST) pat->steps[u * MOTIF + s] = (uint16_t)(1u << p.degree[m[s]]);
    }
}

void fugue_vary(fugue_t *f, int pattern)
{
    pattern_t *pat = &f->patterns[pattern];
    palette_t p;
    palette(f, &p);
    int changes = pat->length / 8;
    bool changed[STEPS_MAX] = {false};      /* each step once, or a change could undo another */
    for (int tries = 0; changes > 0 && tries < 1000; tries++) {
        int s = (int)rnd(f, pat->length);
        uint16_t *step = &pat->steps[s];
        if (changed[s]) continue;
        if (*step && !(*step & (*step - 1))) {      /* one note: move it, or now and then drop it */
            int d = 0;
            while (!(*step >> d & 1)) d++;
            int i = 0;
            while (i < p.count - 1 && p.degree[i] < d) i++;
            if (s % 4 && chance(f, 20)) {
                *step = 0;
            } else {
                int to = clamp(i + (chance(f, 50) ? 1 : -1) * (1 + (int)rnd(f, 2)), 0, p.count - 1);
                if (s % 4 == 0) to = nearest_chord(f, &p, to);
                if (to == i) continue;
                *step = (uint16_t)(1u << p.degree[to]);
            }
            changed[s] = true;
            changes--;
        } else if (!*step && s && chance(f, 25)) {  /* a gap: pass through it next to the note before */
            int8_t before = REST;
            for (int k = s - 1; k >= 0 && before == REST; k--)
                for (int i = 0; i < p.count; i++)
                    if (pat->steps[k] >> p.degree[i] & 1) before = (int8_t)i;
            if (before == REST) before = (int8_t)nearest_chord(f, &p, p.count / 2);
            *step = (uint16_t)(1u << p.degree[clamp(before + (chance(f, 50) ? 1 : -1), 0, p.count - 1)]);
            changed[s] = true;
            changes--;
        }
    }
}

void fugue_clear(fugue_t *f, int pattern) { memset(f->patterns[pattern].steps, 0, sizeof(f->patterns[pattern].steps)); }

void fugue_init(fugue_t *f, uint32_t seed, void (*send)(uint8_t, uint8_t, uint8_t))
{
    static const struct { uint8_t div, dir; int8_t transpose; } start[HEADS] = {
        {10, DIR_FORWARD, 0}, {7, DIR_FORWARD, -7}, {7, DIR_REVERSE, 2}, {9, DIR_BOUNCE, 4}};
    memset(f, 0, sizeof(*f));
    f->send = send;
    f->rng = seed ? seed : 1;
    f->scale = 1;
    f->octave = 3;
    f->density = 50;
    f->patterns[GLOBAL].length = PAGE_STEPS;
    for (int i = 0; i < HEADS; i++) {
        f->heads[i] = (head_t){.on = i == 0, .division = start[i].div, .direction = start[i].dir,
                               .transpose = start[i].transpose, .channel = (uint8_t)i, .gate = 60,
                               .velocity = 100, .cc = {74, 71, 1, 91},
                               .cc_value = {CC_OFF, CC_OFF, CC_OFF, CC_OFF}, .pos = -1, .bounce = 1};
    }
    fugue_randomize(f, GLOBAL);
}
