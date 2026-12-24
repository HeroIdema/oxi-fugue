#include "fugue.h"

#include <string.h>

const uint16_t div_ticks[DIV_COUNT] = {384, 192, 144, 128, 96, 72, 64, 48, 36, 32, 24, 16, 12};
const char *const div_names[DIV_COUNT] = {
    "1/1", "1/2", "1/4.", "1/2T", "1/4", "1/8.", "1/4T", "1/8", "1/16.", "1/8T", "1/16", "1/16T", "1/32"};
const char *const dir_names[DIR_COUNT] = {"FWD", "REV", "BOUNC", "RAND", "DRUNK"};
const char *const style_names[STYLE_COUNT] = {"TUNE", "CHORD", "ARP", "BASS", "STABS", "EUCLI"};
const char *const what_names[WHAT_COUNT] = {"ALL", "PITCH", "RHYTH", "VELOC"};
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
    case LOCK_VELOCITY: {
        int level = f->patterns[fugue_pattern_of(f, head)].levels[step];
        int velocity = level ? h->velocity * level / 100 : h->velocity;
        return velocity < 1 ? 1 : velocity > 127 ? 127 : velocity;
    }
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

/* length: ticks until the playhead's next step */
static void strike(fugue_t *f, int head, int step, uint16_t degrees, int length)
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
    bool jump = degrees && h->jump && chance(f, h->jump);
    h->sounding_channel = h->channel;
    for (int d = 0; d < DEGREES; d++) {
        if (!(degrees & 1u << d)) continue;
        int note = fugue_note(f, d + transpose);
        if (note < 0) continue;
        note += 12 * h->octave;
        if (note < 0 || note > 127) continue;
        if (jump && note + 12 <= 127) note += 12;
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
    uint32_t ticks = (uint32_t)length * (uint32_t)fugue_value(f, head, step, LOCK_GATE) / 100;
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
        /*
         * On the shared grid: a new speed falls into place. Swing delays every
         * second step of the grid. Steps are numbered, so that none plays twice
         * or gets lost when the swing changes. A playhead that is off keeps
         * walking, to come back in time.
         */
        uint32_t pair = 2u * div_ticks[h->division], second = pair * h->swing / 100, phase = f->tick % pair;
        uint32_t number = f->tick / pair * 2 + (phase >= second);
        if (h->numbered != h->division) {
            h->numbered = h->division;
            h->number = number - (phase == 0 || phase == second);
        }
        if ((int32_t)(number - h->number) <= 0) continue;
        h->number = number;
        const pattern_t *p = &f->patterns[fugue_pattern_of(f, i)];
        h->pos = (int16_t)next_pos(f, h, p->length);
        strike(f, i, h->pos, p->steps[h->pos], (int)(phase >= second ? pair - phase : second - phase));
    }
    f->tick++;
}

void fugue_start(fugue_t *f)
{
    fugue_stop(f);
    f->tick = 0;
    for (int i = 0; i < HEADS; i++) {
        f->heads[i].pos = -1;
        f->heads[i].number = UINT32_MAX;
        f->heads[i].numbered = f->heads[i].division;
    }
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

/* A motif that repeats, answers, shifts and comes home. */
static void random_tune(fugue_t *f, const palette_t *p, pattern_t *pat)
{
    int8_t theme[2][MOTIF];     /* the tune's motif, and a second one for long patterns */
    int at = nearest_chord(f, p, p->count / 2 - 1 + (int)rnd(f, 3));
    make_motif(f, p, theme[0], 0, &at);
    make_motif(f, p, theme[1], 0, &at);

    int units = pat->length / MOTIF;
    for (int u = 0; u < units; u++) {
        const int8_t *t = theme[u / 4 % 2];
        int8_t m[MOTIF];
        memcpy(m, t, sizeof(m));
        int part = u % 4;
        if (part == 1 || part == 3) {           /* the answer: same start, new ending */
            at = last_note(t, MOTIF / 2, t[0]);
            make_motif(f, p, m, MOTIF / 2, &at);
        } else if (part == 2) {                 /* the motif again, a little higher or lower */
            int shift = (chance(f, 50) ? 1 : -1) * (1 + (int)rnd(f, 2));
            for (int s = 0; s < MOTIF; s++)
                if (m[s] != REST) m[s] = (int8_t)clamp(m[s] + shift, 0, p->count - 1);
            m[0] = (int8_t)nearest_chord(f, p, m[0]);
        }
        if (part == 3 || u == units - 1) end_on_root(f, p, m);
        for (int s = 0; s < MOTIF; s++)
            if (m[s] != REST) pat->steps[u * MOTIF + s] = (uint16_t)(1u << p->degree[m[s]]);
    }
}

/* ---- Styles that follow chords ---- */

typedef struct {
    int root;                   /* scale degree; all are in degrees, not places in the palette */
    int notes[DEGREES], count;  /* its notes on the pads, low to high */
} chord_t;

static uint16_t bit(int degree) { return (uint16_t)(1u << degree); }

/* The triad on a degree of a 7-note scale. Other scales only have their home chord. */
static void get_chord(const fugue_t *f, const palette_t *p, int root, chord_t *c)
{
    bool seven = scales[f->scale].count == 7;
    /* Without a perfect fifth it sounds unstable: stay home. */
    if (!seven || semitone(f, root + 4) - semitone(f, root) != 7) root = 0;
    c->root = root;
    c->count = 0;
    for (int i = 0; i < p->count; i++) {
        int above = (p->degree[i] - root + 7) % 7;
        if (seven ? above == 0 || above == 2 || above == 4 : p->chord[i]) c->notes[c->count++] = p->degree[i];
    }
}

/*
 * Four chords that go well after each other, each for 8 steps, or 16 in long
 * patterns. Playheads that share the pattern are in different places, so they
 * would play different chords at once: then it stays on the home chord.
 */
static void progression(fugue_t *f, const palette_t *p, chord_t chords[4], bool shared)
{
    static const uint8_t ways[][4] = {{0, 5, 3, 4}, {0, 3, 5, 4}, {0, 3, 0, 4}, {0, 5, 2, 6}, {0, 4, 5, 3}, {0, 0, 3, 4}};
    const uint8_t *way = ways[rnd(f, sizeof(ways) / sizeof(ways[0]))];
    for (int i = 0; i < 4; i++) get_chord(f, p, shared ? 0 : way[i], &chords[i]);
}

static const chord_t *chord_at(const chord_t chords[4], const pattern_t *pat, int step)
{
    return &chords[step / (pat->length <= 32 ? 8 : 16) % 4];
}

/* Up, down or broken within an octave, on nearly every step. */
static void close_arp(fugue_t *f, const chord_t chords[4], pattern_t *pat)
{
    int shape = (int)rnd(f, 5);
    bool plays[MOTIF];      /* the same gaps every time */
    for (int s = 0; s < MOTIF; s++) plays[s] = s == 0 || chance(f, clamp(35 + f->density, 0, s % 2 ? 95 : 100));
    for (int s = 0; s < pat->length; s++) {
        const chord_t *c = chord_at(chords, pat, s);
        int n = c->count, k = s % MOTIF, turn = 2 * n - 2;
        int broken[4] = {0, n - 1, 1, n - 1};
        int i = shape == 0 ? k % n : shape == 1 ? n - 1 - k % n
              : shape == 2 ? (k % turn < n ? k % turn : turn - k % turn)
              : shape == 3 ? broken[k % 4] : (k * 2) % n;
        if (plays[k]) pat->steps[s] = bit(c->notes[i]);
    }
}

/* Wide and open: every other note of the chord over two octaves, spread evenly in time, so playheads leave each other room. */
static void wide_arp(fugue_t *f, const chord_t chords[4], pattern_t *pat)
{
    int size = scales[f->scale].count, shape = (int)rnd(f, 4), start = (int)rnd(f, 2);
    int hits = clamp(f->density * 14 / 100 - 1 + (int)rnd(f, 3), 3, 16), turn_ = (int)rnd(f, 16);
    for (int s = 0, k = start; s < pat->length; s++) {
        if ((s % 16 * hits + (s % 16 ? turn_ : 0)) % 16 >= hits && s % 16) continue;
        const chord_t *c = chord_at(chords, pat, s);
        int notes[DEGREES], n = 0;
        for (int octave = 0; octave < DEGREES; octave += size)
            for (int i = 0; i < c->count; i++) {
                int d = c->notes[i] % size + octave;
                bool twice = false;
                for (int j = 0; j < i; j++) twice = twice || c->notes[j] % size == c->notes[i] % size;
                if (!twice && d < DEGREES && semitone(f, d) <= 24) notes[n++] = d;
            }
        for (int i = 1; i < n; i++)     /* low to high */
            for (int j = i; j > 0 && notes[j - 1] > notes[j]; j--) {
                int swap = notes[j];
                notes[j] = notes[j - 1];
                notes[j - 1] = swap;
            }
        int up = (n + 1) / 2, at = k % n;
        int skip = at < up ? 2 * at : 2 * (n - 1 - at) + 1;     /* 0 2 4 6 5 3 1 */
        if (shape == 1) skip = n - 1 - skip;                    /* from the top */
        if (shape == 2) skip = k * 3 % n;                       /* leaps */
        if (shape == 3) skip = k % 2 ? n - 1 - k / 2 % up : k / 2 % up;     /* low and high in turn */
        if (shape == 2 && n % 3 == 0) skip = (k * 3 + k / (n / 3)) % n;
        pat->steps[s] = bit(notes[skip]);
        k++;
    }
}

static void random_arp(fugue_t *f, const palette_t *p, pattern_t *pat, bool shared)
{
    chord_t chords[4];
    progression(f, p, chords, shared);
    if (chance(f, 50)) close_arp(f, chords, pat);
    else wide_arp(f, chords, pat);
}

static void random_bass(fugue_t *f, const palette_t *p, pattern_t *pat, bool shared)
{
    static const uint8_t weight[MOTIF] = {100, 8, 28, 50, 22, 10, 50, 22};
    chord_t chords[4];
    progression(f, p, chords, shared);
    int8_t line[MOTIF];     /* REST, 0 the root, 1 the fifth, 2 the octave */
    for (int s = 0; s < MOTIF; s++) {
        line[s] = s && !chance(f, clamp(weight[s] * f->density / 50, 0, 95)) ? REST : 0;
        if (s && line[s] == 0) line[s] = (int8_t)(chance(f, 55) ? 0 : chance(f, 65) ? 1 : 2);
    }
    for (int s = 0; s < pat->length; s++) {
        const chord_t *c = chord_at(chords, pat, s);
        int what = line[s % MOTIF], root = c->root, fifth = c->notes[0], octave = root;
        if (what == REST) continue;
        for (int i = 0; i < c->count; i++) {
            if ((semitone(f, c->notes[i]) - semitone(f, root) + 12) % 12 == 7) {
                fifth = c->notes[i];
                break;
            }
        }
        if (root + scales[f->scale].count <= p->degree[p->count - 1]) octave = root + scales[f->scale].count;
        pat->steps[s] = bit(what == 0 ? root : what == 1 ? fifth : octave);
    }
}

/* Short riffs of one chord note at a time, the same figure on every chord. */
static void random_stabs(fugue_t *f, const palette_t *p, pattern_t *pat, bool shared)
{
    /* Bit n: a hit on step n of 8. From sparse to busy. */
    static const uint8_t rhythms[] = {0x01, 0x01, 0x41, 0x09, 0x44, 0x21, 0x49, 0x29, 0x4A, 0x49, 0x6D, 0x55};
    int count = sizeof(rhythms);
    chord_t chords[4];
    progression(f, p, chords, shared);
    int middle = f->density * count / 110;
    uint8_t rhythm = rhythms[clamp(middle - 2 + (int)rnd(f, 5), 0, count - 1)];
    uint8_t answer = rhythms[clamp(middle - 2 + (int)rnd(f, 5), 0, count - 1)];
    uint8_t figure[MOTIF];      /* which note of the chord; often the same one again */
    for (int s = 0, note = (int)rnd(f, 3); s < MOTIF; s++) {
        figure[s] = (uint8_t)note;
        if (chance(f, 40)) note = (int)rnd(f, 3);
    }
    for (int s = 0; s < pat->length; s++) {
        if (!((s / MOTIF % 2 ? answer : rhythm) >> s % MOTIF & 1)) continue;
        const chord_t *c = chord_at(chords, pat, s);
        pat->steps[s] = bit(c->notes[figure[s % MOTIF] % c->count]);
    }
}

/* Hits spread as evenly as they can be, with a few notes that go round at their own length. */
static void random_euclid(fugue_t *f, const palette_t *p, pattern_t *pat)
{
    int hits = clamp(f->density * 14 / 100 - 1 + (int)rnd(f, 3), 3, 13);
    int cell[5], size = 3 + (int)rnd(f, 3), at = nearest_chord(f, p, (int)rnd(f, (uint32_t)p->count));
    for (int i = 0; i < size; i++) {
        cell[i] = p->degree[at];
        at = clamp(at + (chance(f, 50) ? 1 : -1) * (1 + (int)rnd(f, 3)), 0, p->count - 1);
        if (chance(f, 65)) at = nearest_chord(f, p, at);
    }
    for (int s = 0, n = 0; s < pat->length; s++)
        if (s % 16 * hits % 16 < hits) pat->steps[s] = bit(cell[n++ % size]);
}

/* A groove: strong beats louder, the same every bar but for a little human error. */
static void random_levels(fugue_t *f, pattern_t *pat)
{
    uint8_t groove[16];
    for (int s = 0; s < 16; s++)
        groove[s] = (uint8_t)(s % 8 == 0 ? 104 + rnd(f, 14) : s % 4 == 0 ? 88 + rnd(f, 20) : s % 2 == 0 ? 66 + rnd(f, 28) : 48 + rnd(f, 32));
    for (int s = 0; s < STEPS_MAX; s++) pat->levels[s] = (uint8_t)(groove[s % 16] - 4 + (int)rnd(f, 9));
}

void fugue_randomize(fugue_t *f, int pattern)
{
    static pattern_t new;       /* too big for the stack */
    pattern_t *pat = &f->patterns[pattern];
    bool empty = true;
    int readers = 0;
    for (int i = 0; i < HEADS; i++) readers += f->heads[i].on && fugue_pattern_of(f, i) == pattern;
    bool shared = readers > 1;
    for (int s = 0; s < pat->length; s++) empty = empty && !pat->steps[s];

    if (f->what != WHAT_VELOCITY || empty) {
        palette_t p;
        palette(f, &p);
        memset(&new, 0, sizeof(new));
        new.length = pat->length;
        switch (f->style) {
        case STYLE_CHORD: {     /* a tune of nothing but the home chord: fits with itself however it is shifted */
            palette_t c = {.count = 0};
            for (int i = 0; i < p.count; i++) {
                if (!p.chord[i]) continue;
                c.degree[c.count] = p.degree[i];
                c.chord[c.count++] = true;
            }
            random_tune(f, &c, &new);
            break;
        }
        case STYLE_ARP: random_arp(f, &p, &new, shared); break;
        case STYLE_BASS: random_bass(f, &p, &new, shared); break;
        case STYLE_STABS: random_stabs(f, &p, &new, shared); break;
        case STYLE_EUCLID: random_euclid(f, &p, &new); break;
        default: random_tune(f, &p, &new); break;
        }
        if (f->what == WHAT_PITCH && !empty) {          /* the old rhythm with the new notes */
            for (int s = 0; s < pat->length; s++) {
                if (!pat->steps[s]) continue;
                int from = s;
                while (!new.steps[from]) from = (from + 1) % pat->length;
                pat->steps[s] = new.steps[from];
            }
        } else if (f->what == WHAT_RHYTHM && !empty) {  /* the old notes, in order, on the new rhythm */
            int from = -1;
            for (int s = 0; s < pat->length; s++) {
                if (!new.steps[s]) continue;
                do from = (from + 1) % pat->length;
                while (!pat->steps[from]);
                new.steps[s] = pat->steps[from];
            }
            memcpy(pat->steps, new.steps, sizeof(pat->steps));
        } else {
            memcpy(pat->steps, new.steps, sizeof(pat->steps));
            if (!f->accents) memset(pat->levels, 0, sizeof(pat->levels));
        }
    }
    if (f->accents || f->what == WHAT_VELOCITY) random_levels(f, pat);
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
            int above = 0, size = scales[f->scale].count;       /* octaves higher than the palette goes */
            while (d - above > p.degree[p.count - 1]) above += size;
            d -= above;
            int i = 0;
            while (i < p.count - 1 && p.degree[i] < d) i++;
            if (s % 4 && chance(f, 20)) {
                *step = 0;
            } else {
                int to = clamp(i + (chance(f, 50) ? 1 : -1) * (1 + (int)rnd(f, 2)), 0, p.count - 1);
                if (s % 4 == 0) to = nearest_chord(f, &p, to);
                if (to == i) continue;
                if (p.degree[to] + above >= DEGREES) continue;
                *step = bit(p.degree[to] + above);
            }
            changed[s] = true;
            changes--;
        } else if (*step && scales[f->scale].count < 12) {  /* a chord: all of it one up or down */
            int top = p.degree[p.count - 1];
            bool can_up = !(*step >> top), can_down = !(*step & 1);
            if (!can_up && !can_down) continue;
            bool up = can_up && (!can_down || chance(f, 50));
            *step = up ? (uint16_t)(*step << 1) : *step >> 1;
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

void fugue_clear(fugue_t *f, int pattern)
{
    memset(f->patterns[pattern].steps, 0, sizeof(f->patterns[pattern].steps));
    memset(f->patterns[pattern].levels, 0, sizeof(f->patterns[pattern].levels));
}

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
                               .transpose = start[i].transpose, .channel = (uint8_t)i, .gate = 60, .swing = SWING_MIN,
                               .velocity = 100, .cc = {74, 71, 1, 91},
                               .cc_value = {CC_OFF, CC_OFF, CC_OFF, CC_OFF}, .pos = -1, .bounce = 1};
    }
    fugue_randomize(f, GLOBAL);
}
