#undef NDEBUG
#include <stdio.h>
#include <stdlib.h>
#include "../src/ui.h"
#include "../src/saves.h"
#include "flash.h"

app_t app;
static int on[16][128];
static void send(uint8_t st, uint8_t n, uint8_t v)
{
    int c = st & 15; assert(n < 128 && v < 128);
    if ((st & 0xF0) == 0x90) { assert(!on[c][n]); on[c][n] = 1; } else if ((st & 0xF0) == 0x80) { assert(on[c][n]); on[c][n] = 0; }
}
void app_stop(void) { fugue_stop(&app.f); }
void app_silence(void) { for (int i = 0; i < HEADS; i++) { bool o = app.f.heads[i].on; fugue_set_on(&app.f, i, false); fugue_set_on(&app.f, i, o); } }

static bool covered; static int played;
void app_cover(bool on_) { assert(covered != on_); covered = on_; }
static void tick_inside(void) { assert(covered); for (int i = 0; i < 7; i++) fugue_tick(&app.f); played++; }

static void fresh(uint32_t seed) { memset(&app, 0, sizeof app); memset(on, 0, sizeof on); app.tempo.bpm = 110; fugue_init(&app.f, seed, send); }
static save_status_t finish(void) { save_status_t s; int n = 0; while (1) { s = saves_run(); if (s != SAVE_BUSY) break; assert(++n < 1000); } assert(!covered); return s; }

/* Changes everything a save holds. */
static void scramble(uint32_t seed)
{
    srand(seed); fugue_t *f = &app.f;
    app.tempo.bpm = (uint16_t)(20 + rand() % 281); app.clock_out = rand() % 2; app.ports = (uint8_t)(rand() % PORTS_COUNT);
    f->root = (uint8_t)(rand() % 12); f->scale = (uint8_t)(rand() % SCALE_COUNT); f->octave = (uint8_t)(rand() % 8); f->density = (uint8_t)(10 + rand() % 91);
    f->style = (uint8_t)(rand() % STYLE_COUNT); f->what = (uint8_t)(rand() % WHAT_COUNT); f->accents = rand() % 2;
    f->patterns[GLOBAL].length = (uint8_t)(16 * (1 + rand() % 8)); fugue_randomize(f, GLOBAL);
    for (int i = 0; i < HEADS; i++) {
        head_t *h = &f->heads[i];
        h->division = (uint8_t)(rand() % DIV_COUNT); h->direction = (uint8_t)(rand() % DIR_COUNT); h->transpose = (int8_t)(rand() % 29 - 14);
        h->octave = (int8_t)(rand() % 7 - 3); h->channel = (uint8_t)(rand() % 16); h->gate = (uint8_t)(5 + rand() % 96); h->velocity = (uint8_t)(1 + rand() % 127); h->swing = (uint8_t)(50 + rand() % 26); h->jump = (uint8_t)(rand() % 101);
        for (int c = 0; c < CCS; c++) { fugue_set_cc(f, i, c, rand() % 120); fugue_set_cc_value(f, i, c, rand() % 129 - 1); }
        for (int k = 0; k < 100; k++) fugue_lock(f, i, rand() % 128, rand() % LOCKS, rand() % 200 - 50);
        fugue_set_own(f, i, rand() % 2); if (h->own) { f->patterns[i].length = (uint8_t)(16 * (1 + rand() % 8)); fugue_randomize(f, i); }
        fugue_set_on(f, i, rand() % 2);
    }
}

static void same(const app_t *a, const app_t *b)
{
    assert(a->tempo.bpm == b->tempo.bpm && a->tempo.external == b->tempo.external && a->clock_out == b->clock_out && a->ports == b->ports);
    assert(a->f.root == b->f.root && a->f.scale == b->f.scale && a->f.octave == b->f.octave && a->f.density == b->f.density && a->f.style == b->f.style && a->f.what == b->f.what && a->f.accents == b->f.accents);
    assert(!memcmp(a->f.patterns, b->f.patterns, sizeof a->f.patterns));
    for (int i = 0; i < HEADS; i++) {
        const head_t *x = &a->f.heads[i], *y = &b->f.heads[i];
        assert(x->on == y->on && x->own == y->own && x->division == y->division && x->direction == y->direction && x->transpose == y->transpose);
        assert(x->octave == y->octave && x->channel == y->channel && x->gate == y->gate && x->velocity == y->velocity && x->swing == y->swing && x->jump == y->jump);
        assert(!memcmp(x->cc, y->cc, sizeof x->cc) && !memcmp(x->cc_value, y->cc_value, sizeof x->cc_value) && !memcmp(x->locks, y->locks, sizeof x->locks));
    }
}

int main(void)
{
    static app_t was, other;
    uint32_t base = FLASH_SIZE - 16 * 8192;
    memset(flash, 0xFF, sizeof flash);
    memset(flash, 0x5A, base + 3 * 8192 + 5000);       /* projects of the official firmware, into slot 4 */
    static uint8_t official[FLASH_SIZE - 16 * 8192]; memcpy(official, flash, base);

    fresh(1); assert(saves_init() && saves_newest() == -1 && saves_current() == -1);
    for (int i = 0; i < SLOTS; i++) assert(saves_slot(i) == (i < 4 ? SLOT_FOREIGN : SLOT_EMPTY));
    assert(!saves_load(0) && !saves_load(9) && !saves_undo_load() && saves_run() == SAVE_IDLE && !erases);

    /* there and back, for 40 different states, also after switching off */
    for (uint32_t k = 1; k <= 40; k++) {
        erases_left = 32; int slot = (int)(4 + k % 12);
        fresh(k); scramble(k); was = app; assert(saves_start(slot) && !saves_start(slot) && !saves_load(slot));
        app.tempo.bpm = 20; assert(finish() == SAVE_DONE); app.tempo.bpm = was.tempo.bpm;     /* saved as it was at the press */
        assert(saves_slot(slot) == SLOT_USED && saves_current() == slot && saves_newest() == slot);
        same(&app, &was);
        fresh(999); saves_init(); assert(saves_newest() == slot && saves_load(slot)); same(&app, &was);
    }
    for (int i = 0; i < SLOTS; i++) assert(saves_slot(i) == (i < 4 ? SLOT_FOREIGN : SLOT_USED));

    /* loading while playing: goes on, nothing hangs, and undo swaps back and forth */
    fresh(5); scramble(77); for (int i = 0; i < HEADS; i++) app.f.heads[i].on = true;
    fugue_start(&app.f); for (int i = 0; i < 500; i++) fugue_tick(&app.f);
    was = app; assert(saves_load(6) && app.f.running && app.f.tick == was.f.tick); other = app;
    for (int i = 0; i < 2000; i++) { fugue_tick(&app.f); if (i % 300 == 0) saves_load(4 + i / 300); }
    assert(saves_load(6)); same(&app, &other); app.f.root = (uint8_t)(app.f.root ? 0 : 1); assert(saves_undo_load()); assert(saves_undo_load()); app.f.root = other.f.root; same(&app, &other);
    fugue_stop(&app.f); for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++) assert(!on[c][n]);
    /* the interrupt plays on during every flash call of a save and a load: what is saved is still right, nothing hangs */
    for (uint32_t k = 1; k <= 60; k++) {
        erases_left = 32; fresh(k); scramble(k); fugue_start(&app.f); interrupt = tick_inside; played = 0;
        was = app; assert(saves_start(12) && finish() == SAVE_DONE && played > 20); same(&app, &was); assert(app.f.tick > was.f.tick + 100);
        scramble(k + 500); assert(saves_load(12)); same(&app, &was); assert(app.f.running); interrupt = NULL;
        for (int i = 0; i < 300; i++) fugue_tick(&app.f);
        fugue_stop(&app.f); for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++) assert(!on[c][n]);
    }
    fresh(5);
    /* taking or giving away the clock stops it */
    erases_left = 32; app.tempo.external = true; assert(saves_start(15)); assert(finish() == SAVE_DONE);
    app.tempo.external = false; fugue_start(&app.f); assert(saves_load(15) && !app.f.running && app.tempo.external); app.tempo.external = false;

    /* the erase limit: refused before anything changes, or waits in the middle */
    erases_left = 0; assert(saves_start(8)); assert(finish() == SAVE_TOO_OFTEN && saves_slot(8) == SLOT_USED && saves_load(8));
    erases_left = 1; scramble(5); was = app; assert(saves_start(8)); for (int i = 0; i < 50; i++) assert(saves_run() == SAVE_BUSY);
    erases_left = 32; assert(finish() == SAVE_DONE); fresh(3); assert(saves_load(8)); same(&app, &was);

    /* power fails at every point of a save: never a wrong load, the others stay, and it can be saved again */
    for (int p = 0; p < 30; p++) {
        erases_left = 32; power = p; assert(saves_start(9)); save_status_t s = finish(); power = -1;
        assert(s == SAVE_DONE || s == SAVE_FAILED); if (p == 29) assert(s == SAVE_DONE);
        fresh(4); assert(saves_init()); if (saves_load(9)) assert(app.f.patterns[GLOBAL].length >= 16);
        assert(saves_slot(8) == SLOT_USED && saves_slot(10) == SLOT_USED && saves_load(8));
        assert(saves_start(9) && finish() == SAVE_DONE);
    }

    /* a save from v0.2.0-alpha: 5500 bytes, without levels, swing and the randomiser's settings */
    enum { OLD = 5500 };
    erases_left = 32; fresh(8); scramble(8); assert(saves_start(11) && finish() == SAVE_DONE); was = app;
    uint8_t *old = flash + base + 11 * 8192; old[6] = OLD & 255; old[7] = OLD >> 8; memset(old + OLD, 0xFF, 8192 - OLD);
    uint32_t crc = ~0u; for (int i = 0; i < OLD; i++) { if (i >= 12 && i < 16) continue; crc ^= old[i]; for (int b = 0; b < 8; b++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0); } crc = ~crc; memcpy(old + 12, &crc, 4);
    scramble(9); assert(saves_init() && saves_slot(11) == SLOT_USED && saves_load(11));
    for (int i = 0; i < HEADS; i++) { assert(app.f.heads[i].swing == 50 && app.f.heads[i].jump == 0 && app.f.heads[i].velocity == was.f.heads[i].velocity && !memcmp(app.f.heads[i].locks, was.f.heads[i].locks, sizeof was.f.heads[i].locks)); }
    for (int i = 0; i < PATTERNS; i++) { assert(!memcmp(app.f.patterns[i].steps, was.f.patterns[i].steps, sizeof was.f.patterns[i].steps)); for (int k = 0; k < STEPS_MAX; k++) assert(!app.f.patterns[i].levels[k]); }
    assert(app.f.style == STYLE_TUNE && !app.f.accents && app.f.what == WHAT_ALL);

    /* damage: one flipped bit anywhere is noticed */
    for (int k = 0; k < 300; k++) {
        uint32_t at = base + 8 * 8192 + (uint32_t)rand() % 6100; flash[at] ^= 4; saves_init(); assert(saves_slot(8) == SLOT_FOREIGN && !saves_load(8)); flash[at] ^= 4;
    }
    assert(!memcmp(official, flash, base));             /* the rest of the flash is untouched */
    for (uint32_t a = base; a < base + 4 * 8192; a++) assert(flash[a] == (a < base + 3 * 8192 + 5000 ? 0x5A : 0xFF));
    puts("saves passed");
}
