/*
 * The sequencer: one global pattern plus one per playhead, and four playheads
 * that walk them at their own speed and in their own direction. No hardware
 * calls, so test/ runs it on a computer.
 *
 * Patterns hold scale degrees, not notes: changing key or scale keeps the tune.
 */
#ifndef FUGUE_H
#define FUGUE_H

#include <stdbool.h>
#include <stdint.h>

#define HEADS       4
#define STEPS_MAX   128
#define PAGE_STEPS  16
#define DEGREES     16      /* bit n of a step is scale degree n */
#define PPQN        96
#define PATTERNS    (HEADS + 1)     /* 0-3: the playheads' own, then the global one */
#define GLOBAL      HEADS

typedef struct {
    uint16_t steps[STEPS_MAX];
    uint8_t levels[STEPS_MAX];  /* percent of the playhead's velocity, 0 for plain */
    uint8_t length;         /* 16, 32 ... 128 */
} pattern_t;

typedef enum { DIR_FORWARD, DIR_REVERSE, DIR_BOUNCE, DIR_RANDOM, DIR_DRUNK, DIR_COUNT } direction_t;

#define SWING_MIN 50
#define SWING_MAX 75

#define DIV_COUNT 13
extern const uint16_t div_ticks[DIV_COUNT];
extern const char *const div_names[DIV_COUNT];
extern const char *const dir_names[DIR_COUNT];

/* How to randomise, and what of a pattern to change. */
typedef enum { STYLE_TUNE, STYLE_CHORD, STYLE_ARP, STYLE_BASS, STYLE_STABS, STYLE_EUCLID, STYLE_COUNT } style_t;
typedef enum { WHAT_ALL, WHAT_PITCH, WHAT_RHYTHM, WHAT_VELOCITY, WHAT_COUNT } what_t;
extern const char *const style_names[STYLE_COUNT];
extern const char *const what_names[WHAT_COUNT];

#define SCALE_COUNT 13
typedef struct { const char *name; uint8_t count; uint8_t semitones[12]; } scale_t;
extern const scale_t scales[SCALE_COUNT];
extern const char *const root_names[12];

/*
 * Parameter locks: a playhead's own value for one step, whichever pattern it
 * plays. 0 is no lock; otherwise the value + LOCK_ZERO, so transpose fits too.
 */
#define CCS 4
typedef enum { LOCK_VELOCITY, LOCK_GATE, LOCK_TRANSPOSE, LOCK_CHANCE, LOCK_CC, LOCKS = LOCK_CC + CCS } lock_t;
#define LOCK_ZERO 15
#define CC_OFF    (-1)

typedef struct {
    bool on;
    bool own;               /* plays its own pattern, or else the global one */
    uint8_t division;       /* div_ticks[] */
    uint8_t direction;
    int8_t transpose;       /* scale degrees */
    int8_t octave;          /* on top of that, and of a transpose lock */
    uint8_t channel;        /* 0-15 */
    uint8_t gate;           /* percent of a step */
    uint8_t velocity;
    uint8_t swing;          /* percent of two steps that the first one takes: 50 is straight, 66 triplets */
    uint8_t jump;           /* percent of its steps that play an octave higher */
    uint8_t cc[CCS];        /* controller numbers */
    int16_t cc_value[CCS];  /* where a controller rests between locks, or CC_OFF: stays at its last lock */
    uint8_t locks[STEPS_MAX][LOCKS];

    int16_t pos;            /* the step it is on, -1 before the first */
    int8_t bounce;          /* +1 or -1 */
    uint32_t number;        /* of the last step it took on the grid of division `numbered` */
    uint8_t numbered;
    uint8_t sounding[DEGREES], sounding_count, sounding_channel;
    uint8_t strikes;        /* counts the steps that played, for the CV outputs */
    uint8_t top_note, struck_velocity;      /* the highest note of the last one */
    uint16_t off_in;        /* ticks until its notes end */
    uint8_t cc_locked;      /* bit n: controller n is at a lock */
    uint8_t cc_channel;     /* and where that was sent */
} head_t;

typedef struct {
    pattern_t patterns[PATTERNS];
    head_t heads[HEADS];
    uint8_t root, scale, octave;
    uint8_t density;        /* percent, for randomising */
    uint8_t style, what;
    bool accents;           /* random velocities too */
    bool running;
    uint32_t tick;
    uint32_t rng;
    uint8_t held[16][128];  /* playheads holding each note, so a shared channel never cuts a note short */
    void (*send)(uint8_t status, uint8_t note, uint8_t velocity);
} fugue_t;

void fugue_init(fugue_t *f, uint32_t seed, void (*send)(uint8_t, uint8_t, uint8_t));
void fugue_start(fugue_t *f);       /* from the top */
void fugue_stop(fugue_t *f);
void fugue_tick(fugue_t *f);        /* PPQN times per quarter note, while running */

void fugue_set_on(fugue_t *f, int head, bool on);
void fugue_set_own(fugue_t *f, int head, bool own);     /* the first time, its own starts as a copy of the global one */

bool fugue_locked(const fugue_t *f, int head, int step, int lock);
bool fugue_has_locks(const fugue_t *f, int head, int step);
int fugue_value(const fugue_t *f, int head, int step, int lock);    /* the lock, or else the playhead's own value */
void fugue_lock(fugue_t *f, int head, int step, int lock, int value);   /* clamped to its range */
uint8_t fugue_lock_byte(int lock, int value);   /* as in locks[][] */
void fugue_unlock(fugue_t *f, int head, int step, int lock);
void fugue_set_cc(fugue_t *f, int head, int i, int number);
void fugue_set_cc_value(fugue_t *f, int head, int i, int value);    /* sends it too */

int fugue_pattern_of(const fugue_t *f, int head);
int fugue_note(const fugue_t *f, int degree);           /* MIDI note, or -1 if out of range */
bool fugue_is_root(const fugue_t *f, int degree);

void fugue_randomize(fugue_t *f, int pattern);          /* in the current key, by style and what */
void fugue_vary(fugue_t *f, int pattern);               /* small changes to the tune that is there */
void fugue_clear(fugue_t *f, int pattern);

#endif
