#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/fugue.h"
#include "../src/tempo.h"
#include "../src/cvout.h"
#include "cv.h"

/* the CV driver */
static int cv_mv[8], gate_now, gate_rises[4], dac_ok = 1;
bool cv_init(void) { return dac_ok; }
bool cv_calibrated(void) { return true; }
void cv_set_mv(int c, int32_t mv) { assert(c >= 0 && c < 8 && mv >= CV_MIN_MV && mv <= CV_MAX_MV); cv_mv[c] = mv; }
void gates_set(uint8_t m) { assert(m < 16); for (int i = 0; i < 4; i++) gate_rises[i] += (m & ~gate_now) >> i & 1; gate_now = m; }

static int on[16][128], cc[16][128], ons, offs, ccs, last_vel;
static uint8_t log_note[4096]; static int logged;
static void send(uint8_t st, uint8_t n, uint8_t v)
{
    int c = st & 15;
    if ((st & 0xF0) == 0xB0) { assert(n < 120 && v < 128); cc[c][n] = v; ccs++; return; }
    if ((st & 0xF0) == 0x90) { assert(v && !on[c][n]); on[c][n] = 1; ons++; last_vel = v; if (logged < 4096) log_note[logged++] = n; }
    else { assert((st & 0xF0) == 0x80 && on[c][n]); on[c][n] = 0; offs++; }
}
static int sounding(void) { int k = 0; for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++) k += on[c][n]; return k; }
static fugue_t f; static uint32_t now_us;
static void run(int ticks) { while (ticks--) fugue_tick(&f); }

static void walk(int dir, int len, const int *want, int n)
{
    fugue_init(&f, 5, send);
    f.patterns[GLOBAL].length = (uint8_t)len;
    f.heads[0].direction = (uint8_t)dir;
    fugue_start(&f);
    for (int i = 0; i < n; i++) { run(24); assert(f.heads[0].pos == want[i]); }
    fugue_stop(&f);
}

int main(void)
{
    walk(DIR_FORWARD, 4, (int[]){0,1,2,3,0,1}, 6);
    walk(DIR_REVERSE, 4, (int[]){3,2,1,0,3,2}, 6);
    walk(DIR_BOUNCE, 4, (int[]){0,1,2,3,2,1,0,1}, 8);

    /* random covers everything, drunk stays close */
    fugue_init(&f, 9, send); f.heads[0].direction = DIR_RANDOM; f.heads[1].direction = DIR_DRUNK; f.heads[1].division = 10;
    fugue_start(&f); int seen = 0, prev = -1;
    for (int i = 0; i < 2000; i++) { run(24); seen |= 1 << f.heads[0].pos; int p = f.heads[1].pos;
        assert(p >= 0 && p < 16); if (prev >= 0) { int d = abs(p - prev); assert(d <= 2 || d >= 14); } prev = p; }
    assert(seen == 0xFFFF);
    fugue_stop(&f); assert(!sounding());

    /* speeds: steps taken in one bar */
    fugue_init(&f, 3, send); f.patterns[GLOBAL].length = 128;
    int divs[4] = {10, 7, 9, 4}, want[4] = {15, 7, 11, 3};
    for (int i = 0; i < 4; i++) { f.heads[i].division = (uint8_t)divs[i]; f.heads[i].direction = DIR_FORWARD; }
    fugue_start(&f); run(384); for (int i = 0; i < 4; i++) assert(f.heads[i].pos == want[i]);
    fugue_stop(&f);

    /* everything at random, changed while playing, heads sharing a channel: no stuck or doubled notes */
    for (uint32_t seed = 1; seed <= 300; seed++) {
        fugue_init(&f, seed, send); srand(seed);
        fugue_start(&f);
        for (int k = 0; k < 400; k++) {
            head_t *h = &f.heads[rand() % 4]; int i = (int)(h - f.heads);
            switch (rand() % 24) {
            case 23: h->jump = (uint8_t)(rand() % 101); break;
            case 20: h->swing = (uint8_t)(50 + rand() % 26); break;
            case 21: f.style = (uint8_t)(rand() % STYLE_COUNT); f.what = (uint8_t)(rand() % WHAT_COUNT); f.accents = rand() % 2; break;
            case 22: fugue_clear(&f, fugue_pattern_of(&f, i)); break;
            case 19: h->octave = (int8_t)(rand() % 7 - 3); break;
            case 13: case 14: case 15: fugue_lock(&f, i, rand() % 128, rand() % LOCKS, rand() % 300 - 100); break;
            case 16: fugue_unlock(&f, i, rand() % 128, rand() % LOCKS); break;
            case 17: fugue_set_cc(&f, i, rand() % CCS, rand() % 120); break;
            case 18: fugue_set_cc_value(&f, i, rand() % CCS, rand() % 129 - 1); break;
            case 0: fugue_set_on(&f, i, rand() % 2); break;
            case 1: fugue_set_own(&f, i, rand() % 2); break;
            case 2: h->division = (uint8_t)(rand() % DIV_COUNT); break;
            case 3: h->direction = (uint8_t)(rand() % DIR_COUNT); break;
            case 4: h->transpose = (int8_t)(rand() % 29 - 14); break;
            case 5: h->channel = (uint8_t)(rand() % 2); break;
            case 6: h->gate = (uint8_t)(rand() % 100 + 1); break;
            case 7: f.scale = (uint8_t)(rand() % SCALE_COUNT); break;
            case 8: f.root = (uint8_t)(rand() % 12); f.octave = (uint8_t)(rand() % 8); break;
            case 9: f.patterns[fugue_pattern_of(&f, i)].length = (uint8_t)(16 * (1 + rand() % 8)); break;
            case 10: fugue_randomize(&f, fugue_pattern_of(&f, i)); break;
            case 11: fugue_vary(&f, fugue_pattern_of(&f, i)); break;
            case 12: f.patterns[fugue_pattern_of(&f, i)].steps[rand() % 128] ^= (uint16_t)(1 << rand() % 16); break;
            default: f.density = (uint8_t)(rand() % 100 + 1);
            }
            run(rand() % 60);
        }
        fugue_stop(&f); assert(!sounding());
        for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++) assert(!f.held[c][n]);
    }
    assert(ons == offs);

    /* tunes: in key, right length, starts with a note, ends on the root, mostly small moves */
    long moves = 0, small = 0, notes = 0, steps = 0, beats = 0, chordal = 0;
    for (uint32_t seed = 1; seed <= 3000; seed++) {
        fugue_init(&f, seed * 7919, send);
        f.scale = (uint8_t)(seed % SCALE_COUNT); f.patterns[GLOBAL].length = (uint8_t)(16 * (1 + seed % 8));
        fugue_randomize(&f, GLOBAL);
        pattern_t *p = &f.patterns[GLOBAL]; int last = -1, n = 0;
        assert(p->steps[0]);
        for (int s = 0; s < 128; s++) {
            uint16_t v = p->steps[s]; assert(!(v & (v - 1))); if (s >= p->length) assert(!v);
            if (s < p->length) steps++;
            if (!v) continue;
            int d = __builtin_ctz(v); n++; assert(d < 8 || f.scale == SCALE_COUNT - 1);
            if (s % 4 == 0) { int st = fugue_note(&f, d) % 12; beats++; chordal += st == 0 || st == 3 || st == 4 || st == 7; }
            if (last >= 0) { moves++; small += abs(fugue_note(&f, d) - fugue_note(&f, last)) <= 4; } last = d;
        }
        assert(n >= p->length / 8); assert(fugue_is_root(&f, last)); notes += n;
        uint16_t was[128]; memcpy(was, p->steps, sizeof was); fugue_vary(&f, GLOBAL); int diff = 0;
        for (int s = 0; s < 128; s++) diff += was[s] != p->steps[s];
        assert(diff > 0 && diff <= p->length / 8);
    }
    printf("tunes: %ld%% of steps have notes, %ld%% of moves are a third or less, %ld%% of beats are chord notes\n",
           100 * notes / steps, 100 * small / moves, 100 * chordal / beats);

    /* locks: only on their playhead and step, over the shared pattern, and back again after */
    fugue_init(&f, 1, send); fugue_clear(&f, GLOBAL); fugue_set_on(&f, 1, true); f.heads[1].division = 10; f.heads[1].transpose = 0;
    for (int s = 0; s < 16; s++) f.patterns[GLOBAL].steps[s] = 1;
    memset(cc, -1, sizeof cc); fugue_set_cc_value(&f, 0, 0, 40); assert(cc[0][74] == 40);
    fugue_lock(&f, 0, 2, LOCK_VELOCITY, 33); fugue_lock(&f, 0, 2, LOCK_TRANSPOSE, -14); fugue_lock(&f, 0, 2, LOCK_CC, 0);
    fugue_lock(&f, 0, 2, LOCK_CC + 1, 90); fugue_lock(&f, 0, 2, LOCK_GATE, 10);
    int base = fugue_note(&f, 0), before; fugue_start(&f);
    for (int s = 0; s < 5; s++) {
        run(1); int locked = s == 2;
        assert(on[0][base] == !locked && on[0][base - 24] == locked && on[1][base]);
        assert(cc[0][74] == (locked ? 0 : 40) && cc[1][74] == -1);
        assert(cc[0][71] == (s < 2 ? -1 : 90));      /* no resting value: stays */
        run(4); assert(on[0][base - 24] == 0 && on[0][base] == !locked); run(19);
    }
    fugue_stop(&f);
    /* octave: this playhead only, with a transpose lock too, and never outside MIDI's range */
    f.heads[0].octave = 1; fugue_start(&f); run(1); assert(on[0][base + 12] && !on[0][base] && on[1][base]);
    run(48); assert(on[0][base - 12]); fugue_stop(&f);
    f.octave = 7; f.heads[0].octave = 3; before = ons; f.heads[1].on = false; fugue_start(&f); run(24); assert(ons == before); fugue_stop(&f);
    f.octave = 3; f.heads[0].octave = 0; f.heads[1].on = true;
    /* chance: 0 never, 50 about half; stopping on a lock puts the controller back */
    fugue_lock(&f, 1, 0, LOCK_CHANCE, 0); f.heads[0].on = false; before = ons; fugue_start(&f); run(24); assert(ons == before); fugue_stop(&f);
    for (int s = 0; s < 16; s++) fugue_lock(&f, 1, s, LOCK_CHANCE, 50);
    before = ons; fugue_start(&f); run(24 * 4000); fugue_stop(&f); assert(ons - before > 1800 && ons - before < 2200);
    f.heads[0].on = true; fugue_lock(&f, 0, 0, LOCK_CC, 99); fugue_start(&f); run(1); assert(cc[0][74] == 99); fugue_stop(&f); assert(cc[0][74] == 40);
    fugue_lock(&f, 0, 0, LOCK_VELOCITY, 1); fugue_set_on(&f, 1, false); fugue_start(&f); run(1); assert(last_vel == 1); fugue_stop(&f);
    fugue_unlock(&f, 0, 0, LOCK_VELOCITY); assert(fugue_value(&f, 0, 0, LOCK_VELOCITY) == 100 && !fugue_locked(&f, 0, 0, LOCK_VELOCITY));

    /* CV: nothing until it is on; then pitch, velocity and a fresh gate for every note, chords by their top note */
    fugue_init(&f, 1, send); fugue_clear(&f, GLOBAL); now_us = 0xFFFFF000u; f.heads[0].gate = 100; fugue_set_on(&f, 1, true); f.heads[1].transpose = 7;
    f.patterns[GLOBAL].steps[0] = 1; f.patterns[GLOBAL].steps[1] = 1 | 1 << 7; f.patterns[GLOBAL].steps[2] = 1;
    fugue_lock(&f, 0, 1, LOCK_VELOCITY, 127);
    fugue_start(&f); run(1); cvout_update(&f, now_us); assert(!gate_now && !cv_mv[0] && cvout_state() == CVOUT_OFF); fugue_stop(&f);
    dac_ok = 0; cvout_enable(&f, true); assert(cvout_state() == CVOUT_ERROR); cvout_update(&f, now_us); dac_ok = 1;
    cvout_enable(&f, true); assert(cvout_state() == CVOUT_ON);
    fugue_start(&f);
    for (int k = 0; k < 24 * 4; k++) {
        fugue_tick(&f);
        for (int u = 0; u < 20; u++) {      /* 5 ms per tick */
            cvout_update(&f, now_us);
            int s = k / 24, settled = k % 24 || u >= 4;
            assert((gate_now & 1) == (s < 3 && settled));
            if (s < 3) assert(cv_mv[0] == (s == 1 ? 2000 : 1000) && cv_mv[4] == (s == 1 ? 5000 : 3937));
            now_us += 250;
        }
        if (k == 0) assert(cv_mv[1] == 2000 && gate_now == 3);
    }
    assert(gate_rises[0] == 3);
    fugue_set_on(&f, 0, false); fugue_stop(&f); cvout_update(&f, now_us); assert(!gate_now);
    f.heads[0].on = true; f.heads[0].octave = 3; f.octave = 7; f.root = 0; fugue_lock(&f, 0, 0, LOCK_TRANSPOSE, -14); fugue_start(&f); run(1); cvout_update(&f, now_us);
    assert(f.heads[0].top_note == 108 && cv_mv[0] == 5000); fugue_stop(&f);      /* too high: folded down */
    f.octave = 0; f.heads[0].octave = 0; fugue_unlock(&f, 0, 0, LOCK_TRANSPOSE); f.root = 1; fugue_start(&f); run(1); cvout_update(&f, now_us);
    assert(f.heads[0].top_note == 13 && cv_mv[0] == -1917);
    cvout_enable(&f, false); assert(!gate_now && !cv_mv[0] && !cv_mv[4] && cvout_state() == CVOUT_OFF);
    cvout_enable(&f, true); cvout_update(&f, now_us); assert(cv_mv[0] == -1917); fugue_stop(&f); cvout_enable(&f, false);

    /* swing: the second of two steps comes later, the pair stays in time; changing it never drops or doubles a step */
    fugue_init(&f, 1, send); f.heads[0].swing = 66; f.heads[1].on = true; f.heads[1].division = 10; fugue_start(&f);
    int at[2] = {-1, -1}, took[2] = {0, 0}, first[2][6];
    for (int t = 0; t < 24 * 6; t++) { run(1); for (int i = 0; i < 2; i++) if (f.heads[i].pos != at[i]) { at[i] = f.heads[i].pos; first[i][took[i]++] = t; } }
    for (int k = 0; k < 6; k++) assert(first[1][k] == k * 24 && first[0][k] == k / 2 * 48 + k % 2 * 31);
    fugue_stop(&f);
    for (uint32_t seed = 1; seed <= 100; seed++) {
        fugue_init(&f, seed, send); srand(seed); f.patterns[GLOBAL].length = 128; f.heads[0].division = (uint8_t)(rand() % DIV_COUNT); fugue_start(&f);
        int d = div_ticks[f.heads[0].division], total = 100 * 2 * d;
        for (int t = 0; t < total; t++) { int p = f.heads[0].pos; if (rand() % 5 == 0) f.heads[0].swing = (uint8_t)(50 + rand() % 26); run(1); int m = (f.heads[0].pos - p + 128) % 128; assert(m <= 1);
            if ((t + 1) % (2 * d) == 0) assert(f.heads[0].pos == ((t + 1) / d - 1) % 128); }
        fugue_stop(&f);
    }

    /* the random styles, in every scale, length and density */
    for (uint32_t seed = 1; seed <= 6000; seed++) {
        fugue_init(&f, seed * 7919, send); pattern_t *p = &f.patterns[GLOBAL];
        f.scale = (uint8_t)(seed % SCALE_COUNT); f.style = (uint8_t)(seed / 13 % STYLE_COUNT); f.density = (uint8_t)(10 + seed % 19 * 5); p->length = (uint8_t)(16 * (1 + seed / 7 % 8));
        fugue_randomize(&f, GLOBAL); int n = 0, most = 0;
        assert(p->steps[0] || f.style == STYLE_STABS);
        for (int s = 0; s < 128; s++) {
            uint16_t v = p->steps[s]; assert(!p->levels[s]); if (s >= p->length) { assert(!v); continue; }
            int notes_here = __builtin_popcount(v); n += !!v; if (notes_here > most) most = notes_here;
            for (int d = 0; d < 16; d++) if (v >> d & 1) {
                assert(d < 8 || f.scale == SCALE_COUNT - 1 || f.style == STYLE_ARP);
                int st = fugue_note(&f, d) % 12; if (f.style == STYLE_CHORD) assert(st == 0 || st == 3 || st == 4 || st == 7);
            }
        }
        assert(n >= p->length / 16 && most == 1);
        /* one thing at a time */
        pattern_t was = *p; f.style = (uint8_t)(rand() % STYLE_COUNT); f.what = WHAT_PITCH; fugue_randomize(&f, GLOBAL);
        for (int s = 0; s < 128; s++) assert(!p->steps[s] == !was.steps[s]);
        was = *p; f.what = WHAT_RHYTHM; fugue_randomize(&f, GLOBAL); int from = -1;
        for (int s = 0; s < p->length; s++) if (p->steps[s]) { do from = (from + 1) % p->length; while (!was.steps[from]); assert(p->steps[s] == was.steps[from]); }
        was = *p; f.what = WHAT_VELOCITY; fugue_randomize(&f, GLOBAL); assert(!memcmp(was.steps, p->steps, sizeof was.steps));
        for (int s = 0; s < p->length; s++) { assert(p->levels[s] >= 40 && p->levels[s] <= 125); if (s % 8 == 0 && s % 16 + 1 < 16) assert(p->levels[s] > p->levels[s + 1]); }
        was = *p; f.what = WHAT_PITCH; fugue_randomize(&f, GLOBAL); assert(!memcmp(was.levels, p->levels, sizeof was.levels));       /* keeps the groove */
        fugue_vary(&f, GLOBAL); f.what = WHAT_ALL; fugue_randomize(&f, GLOBAL); assert(!p->levels[0]);
        fugue_clear(&f, GLOBAL); f.what = WHAT_PITCH; fugue_randomize(&f, GLOBAL); int some = 0; for (int s = 0; s < p->length; s++) some += !!p->steps[s]; assert(some);   /* nothing to keep: all new */
    }
    /* octave jumps: as often as asked, exactly an octave, only that playhead, and the pattern stays */
    for (int pct = 0; pct <= 100; pct += 25) {
        fugue_init(&f, 5, send); fugue_clear(&f, GLOBAL); for (int s = 0; s < 16; s++) f.patterns[GLOBAL].steps[s] = 1; pattern_t was = f.patterns[GLOBAL];
        f.heads[1].on = true; f.heads[1].division = f.heads[0].division; f.heads[1].transpose = 0; f.heads[0].jump = (uint8_t)pct; int low = fugue_note(&f, 0), up = 0; fugue_start(&f);
        for (int k = 0; k < 4000; k++) { run(1); assert(f.heads[1].top_note == low && (f.heads[0].top_note == low || f.heads[0].top_note == low + 12)); up += f.heads[0].top_note != low; run(23); }
        assert(up >= 40 * pct - 150 && up <= 40 * pct + 150 && (pct || !up)); assert(!memcmp(&was, &f.patterns[GLOBAL], sizeof was)); fugue_stop(&f);
    }
    /* never past the last MIDI note */
    f.octave = 7; f.heads[0].octave = 3; f.heads[0].jump = 100; f.patterns[GLOBAL].steps[0] = 0xFFFF; fugue_start(&f); run(24); fugue_stop(&f); f.octave = 3;

    /* shared by playheads: the chord styles stay on one chord; alone they move */
    for (int st = STYLE_ARP; st <= STYLE_STABS; st++) { int moves[2] = {0, 0}, wide = 0; for (uint32_t seed = 1; seed <= 300; seed++) { int both = seed % 2;
        fugue_init(&f, seed * 7919, send); f.style = (uint8_t)st; f.patterns[GLOBAL].length = 32; f.heads[1].on = both; if (!both && seed % 3 == 0) { f.heads[1].on = true; fugue_set_own(&f, 1, true); }
        fugue_randomize(&f, GLOBAL); bool other = false; int hi = 0;
        for (int s = 0; s < 32; s++) for (int d = 0; d < 16; d++) if (f.patterns[GLOBAL].steps[s] >> d & 1) { int q = fugue_note(&f, d) % 12; other = other || (q != 0 && q != 3 && q != 7); if (d > hi) hi = d; }
        moves[both] += other; wide += hi >= 8;
        for (int v = 0; v < 20; v++) fugue_vary(&f, GLOBAL); }
        assert(moves[1] == 0 && moves[0] > 100); if (st == STYLE_ARP) assert(wide > 100 && wide < 200); }
    /* levels scale the playhead's velocity; a lock wins */
    fugue_init(&f, 1, send); fugue_clear(&f, GLOBAL); f.patterns[GLOBAL].steps[0] = 1; f.patterns[GLOBAL].levels[0] = 50; f.heads[0].velocity = 90;
    fugue_start(&f); run(1); assert(last_vel == 45); f.patterns[GLOBAL].levels[0] = 120; f.heads[0].velocity = 127; fugue_start(&f); run(1); assert(last_vel == 127);
    fugue_lock(&f, 0, 0, LOCK_VELOCITY, 9); fugue_start(&f); run(1); assert(last_vel == 9); fugue_stop(&f);

    /* own pattern starts as a copy, then is independent */
    fugue_init(&f, 1, send); fugue_set_own(&f, 2, true); assert(!memcmp(&f.patterns[2], &f.patterns[GLOBAL], sizeof(pattern_t)));
    uint16_t g = f.patterns[GLOBAL].steps[3]; f.patterns[2].steps[3] ^= 1; assert(f.patterns[GLOBAL].steps[3] == g);
    fugue_set_own(&f, 2, false); fugue_set_own(&f, 2, true); assert(f.patterns[2].steps[3] == (g ^ 1));

    /* tempo: a minute of 120 BPM, across the timer's wrap; and MIDI clock gives 4 ticks each */
    tempo_t t = {.bpm = 120}; uint32_t now = 0xFFF00000u; tempo_restart(&t, now); long n = 0;
    for (int i = 0; i < 60000000 / 437; i++) { now += 437; n += tempo_ticks(&t, now); }
    assert(n >= 120 * 96 - 1 && n <= 120 * 96 + 1);
    t = (tempo_t){.bpm = 120, .external = true}; tempo_restart(&t, now); n = 0;
    for (int i = 0; i < 2400; i++) { n += tempo_pulse(&t, now); for (int k = 0; k < 20; k++) { now += 1041; n += tempo_ticks(&t, now); } }
    assert(n >= 2400 * 4 - 3 && n <= 2400 * 4);

    /* the tempo of an incoming clock, with up to 1 ms of jitter, across the timer's wrap: right, and steady */
    for (int bpm = 30; bpm <= 300; bpm += 3) {
        t = (tempo_t){.bpm = 90, .external = true}; uint32_t t0 = 0xFFFE0000u; int changes = 0, was = 0;
        assert(!tempo_heard(&t, t0));
        for (int i = 0; i < 1000; i++) {
            now = t0 + (uint32_t)(i * 2500000ll / bpm) + (uint32_t)(rand() % 1000);
            tempo_listen(&t, now); int h = tempo_heard(&t, now);
            if (i > 100) { assert(abs(h - bpm) <= 1); changes += h != was; } was = h;
        }
        assert(changes <= 2 && tempo_heard(&t, now + 400000) && !tempo_heard(&t, now + 500000));
        for (int i = 0; i < 100; i++) { now += 2500000 / 77; tempo_listen(&t, now); }     /* a new tempo */
        assert(abs(tempo_heard(&t, now) - 77) <= 1);
        now += 5000000; tempo_listen(&t, now); assert(!tempo_heard(&t, now));              /* back after a pause: not the old one */
    }

    if (getenv("SHOW")) for (int st = 0; st < STYLE_COUNT; st++) for (uint32_t sd = 1; sd <= 2; sd++) { fugue_init(&f, sd * 991 + (uint32_t)st, send); f.style = (uint8_t)st; f.patterns[GLOBAL].length = 32; fugue_randomize(&f, GLOBAL); printf("%-6s", style_names[st]);
        for (int i = 0; i < 32; i++) { uint16_t v = f.patterns[GLOBAL].steps[i]; char b[16] = "."; int o = 0; for (int d = 0; d < 16; d++) if (v >> d & 1) o += snprintf(b + o, sizeof b - (size_t)o, "%s", root_names[fugue_note(&f, d) % 12]); printf("%-*s", 3, b); if (i % 8 == 7) printf("| "); } puts(""); }
    puts("all tests passed");
}
