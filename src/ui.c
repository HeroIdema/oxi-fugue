#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "controls.h"
#include "cvout.h"
#include "display.h"
#include "font.h"
#include "leds.h"
#include "saves.h"
#include "system.h"

typedef enum { MENU_HEAD1, MENU_HEAD2, MENU_HEAD3, MENU_SONG1, MENU_SONG2, MENU_RANDOM } menu_t;

static int selected;        /* playhead */
static int view_page;       /* 16 steps each */
static int scroll;          /* lowest degree on the pads */
static bool follow = true;  /* the pads follow the selected playhead */
static menu_t menu;

static pattern_t clipboard, undo;
static int undo_pattern = -1;
static uint8_t undo_locks[STEPS_MAX][LOCKS];
static int undo_locks_head = -1;        /* only a clear changes these */

/*
 * A short tap on a pad switches its note. Holding pads instead shows and sets
 * the locks of those steps, on whatever row and with or without a note.
 */
#define HOLD_MS 300
static bool pad_down[PADS_COLUMNS][PADS_ROWS];
static uint32_t pad_time[PADS_COLUMNS][PADS_ROWS];
static bool edited;         /* locks were changed since the first pad went down: no taps */
static bool lock_ccs;       /* the encoders lock controllers, not note settings: a tap on Shift, so two hands are enough */
static int last_column;     /* pressed last: the step on the screen */

/*
 * Holding Save or Load turns the top row of pads into the 16 slots. Replacing
 * something other than the current slot takes a second tap.
 */
static button_t slot_button;            /* BTN_SAVE or BTN_LOAD while slots are shown */
static bool slots_shown;
static int asked = -1;                  /* the slot that needs the second tap */
static char message[2][22];
static uint32_t message_until;

#define SPLASH_MS   2000                /* the version, at power-on */
static uint32_t splash_until;

#define CLEAR_MS    1000                /* hold Init this long to clear */
static bool clearing;
static uint32_t clear_since;

/* A tap on Random randomises when it is let go. Holding it, or turning an encoder meanwhile, opens its menu instead. */
static bool random_down;
static uint32_t random_since;

static const uint8_t head_color[HEADS][3] = {{76, 6, 0}, {0, 64, 6}, {0, 14, 76}, {66, 0, 50}};

static int shown(void) { return fugue_pattern_of(&app.f, selected); }
static pattern_t *shown_pattern(void) { return &app.f.patterns[shown()]; }
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void remember(void)
{
    undo = *shown_pattern();
    undo_pattern = shown();
    undo_locks_head = -1;
}

/* The notes on the pads, and the selected playhead's locks. */
static void clear(void)
{
    remember();
    fugue_clear(&app.f, shown());
    memcpy(undo_locks, app.f.heads[selected].locks, sizeof(undo_locks));
    undo_locks_head = selected;
    memset(app.f.heads[selected].locks, 0, sizeof(undo_locks));
}

static void randomize(bool vary)
{
    remember();
    app.f.rng ^= system_micros() | 1u;
    if (!app.f.rng) app.f.rng = 1;
    if (vary) fugue_vary(&app.f, shown());
    else {
        fugue_randomize(&app.f, shown());
        scroll = 0;     /* where the new tune is */
    }
}

/* ---- Input ---- */

static bool column_held(int x)
{
    for (int y = 0; y < PADS_ROWS; y++)
        if (pad_down[x][y]) return true;
    return false;
}

/* The step on the screen while pads are held, or -1. */
static int held_step(void)
{
    int found = -1;
    for (int x = 0; x < PADS_COLUMNS; x++)
        if (column_held(x) && (found < 0 || x == last_column)) found = x;
    return found < 0 ? -1 : view_page * PAGE_STEPS + found;
}

static int lock_of(int encoder)
{
    return lock_ccs ? LOCK_CC + encoder : encoder;
}

/* by 0 removes the lock */
static void edit_locks(int lock, int by)
{
    fugue_t *f = &app.f;
    for (int x = 0; x < PADS_COLUMNS; x++) {
        if (!column_held(x)) continue;
        int step = view_page * PAGE_STEPS + x;
        int value = fugue_value(f, selected, step, lock);
        if (value == CC_OFF && lock >= LOCK_CC) value = 64;     /* nowhere to start from: the middle */
        if (by) fugue_lock(f, selected, step, lock, value + by * (lock == LOCK_GATE || lock == LOCK_CHANCE ? 5 : 1));
        else fugue_unlock(f, selected, step, lock);
    }
    edited = true;
}

static void say(const char *first, int slot, const char *second)
{
    snprintf(message[0], sizeof(message[0]), first, slot + 1);
    snprintf(message[1], sizeof(message[1]), "%s", second);
    message_until = system_millis() + 2000;
}

static void slot_pad(int slot)
{
    slot_t what = saves_slot(slot);
    if (slot_button == BTN_LOAD) {
        if (saves_load(slot)) {
            undo_pattern = -1;
            say("LOADED %d", slot, "UNDO BRINGS BACK");
        } else say(what == SLOT_USED ? "CAN'T LOAD %d" : what == SLOT_EMPTY ? "SLOT %d IS EMPTY" : "SLOT %d IS NOT FUGUE", slot, "");
        return;
    }
    if (asked != slot && (what == SLOT_FOREIGN || (what == SLOT_USED && slot != saves_current()))) {
        asked = slot;
        say(what == SLOT_USED ? "SLOT %d IS USED" : "SLOT %d OFFICIAL DATA", slot, "TAP AGAIN TO REPLACE");
        return;
    }
    asked = -1;
    if (saves_start(slot)) say("SAVING %d", slot, "");
    else say("CAN'T SAVE NOW", slot, "");
}

static void pad(const control_event_t *e)
{
    if (slots_shown) {
        if (e->pressed && e->y == 0) slot_pad(e->x);
        return;
    }
    int step = view_page * PAGE_STEPS + e->x;
    if (e->pressed) {
        if (step >= shown_pattern()->length) return;
        if (held_step() < 0) edited = false;
        pad_down[e->x][e->y] = true;
        pad_time[e->x][e->y] = e->time;
        last_column = e->x;
    } else if (pad_down[e->x][e->y]) {
        pad_down[e->x][e->y] = false;
        if (!edited && e->time - pad_time[e->x][e->y] < HOLD_MS)
            shown_pattern()->steps[step] ^= (uint16_t)(1u << (scroll + PADS_ROWS - 1 - e->y));
    }
}

static void page_button(int page)
{
    pattern_t *p = shown_pattern();
    int length = (page + 1) * PAGE_STEPS;
    if (button_pressed(BTN_END)) p->length = (uint8_t)length;       /* exactly this, shorter too */
    else if (p->length < length) p->length = (uint8_t)length;
    follow = false;
    view_page = page;
}

static void head_button(int head)
{
    if (button_pressed(BTN_MUTE)) {
        fugue_set_on(&app.f, head, !app.f.heads[head].on);
    } else if (head != selected) {
        selected = head;
        if (menu > MENU_HEAD3 && menu != MENU_RANDOM) menu = MENU_HEAD1;   /* there you go from one to the next */
    } else {
        menu = menu < MENU_HEAD3 ? menu + 1 : MENU_HEAD1;
        lock_ccs = menu == MENU_HEAD3;
    }
}

static void press(button_t b)
{
    bool shift = button_pressed(BTN_SHIFT);
    if (slots_shown) return;
    if (held_step() >= 0) {     /* what is held must stay what it is: only these work */
        switch (b) {
        case BTN_ENC1: edit_locks(lock_of(0), 0); return;
        case BTN_ENC2: edit_locks(lock_of(1), 0); return;
        case BTN_ENC3: edit_locks(lock_of(2), 0); return;
        case BTN_ENC4: edit_locks(lock_of(3), 0); return;
        case BTN_SHIFT:
            lock_ccs = !lock_ccs;
            edited = true;
            return;
        case BTN_PASTE:
            for (int l = 0; l < LOCKS; l++) edit_locks(l, 0);
            return;
        case BTN_PLAY: case BTN_STOP: break;
        case BTN_SEQ1: case BTN_SEQ2: case BTN_SEQ3: case BTN_SEQ4:
            if (button_pressed(BTN_MUTE)) break;
            return;
        default: return;
        }
    }
    switch (b) {
    case BTN_SEQ1: head_button(0); break;
    case BTN_SEQ2: head_button(1); break;
    case BTN_SEQ3: head_button(2); break;
    case BTN_SEQ4: head_button(3); break;
    case BTN_LEFT:  page_button(shift ? 4 : 0); break;
    case BTN_UP:    page_button(shift ? 5 : 1); break;
    case BTN_DOWN:  page_button(shift ? 6 : 2); break;
    case BTN_RIGHT: page_button(shift ? 7 : 3); break;
    case BTN_PLAY: app_play(); break;
    case BTN_STOP: app_stop(); break;
    case BTN_BACK:
        menu = menu < MENU_SONG1 ? MENU_SONG1 : menu < MENU_RANDOM ? menu + 1 : MENU_HEAD1;
        break;
    case BTN_LFO:       /* "cv gate" is its Shift function on the panel */
        if (shift) cvout_enable(&app.f, cvout_state() == CVOUT_OFF || cvout_state() == CVOUT_ERROR);
        break;
    case BTN_MOD: follow = !follow; break;
    case BTN_RANDOM:
        if (shift) randomize(true);
        else {
            random_down = true;
            random_since = system_millis();
        }
        break;
    case BTN_SAVE:
    case BTN_LOAD:
        slot_button = b;
        slots_shown = true;
        asked = -1;
        message_until = system_millis();
        break;
    case BTN_COPY: clipboard = *shown_pattern(); break;
    case BTN_PASTE:
        if (shift) clear();
        else if (clipboard.length) {
            remember();
            *shown_pattern() = clipboard;
        }
        break;
    case BTN_INIT:
        clearing = true;
        clear_since = system_millis();
        break;
    case BTN_UNDO:
        if (undo_pattern < 0) {
            if (saves_undo_load()) say("LOAD UNDONE", 0, "");
        } else {                    /* again to redo */
            pattern_t now = app.f.patterns[undo_pattern];
            app.f.patterns[undo_pattern] = undo;
            undo = now;
            for (int s = 0; undo_locks_head >= 0 && s < STEPS_MAX; s++)
                for (int l = 0; l < LOCKS; l++) {
                    uint8_t *lock = &app.f.heads[undo_locks_head].locks[s][l], was = *lock;
                    *lock = undo_locks[s][l];
                    undo_locks[s][l] = was;
                }
        }
        break;
    default: break;
    }
}

static void turn(int encoder, int by)
{
    fugue_t *f = &app.f;
    head_t *h = &f->heads[selected];
    if (slots_shown) return;
    if (held_step() >= 0) {
        edit_locks(lock_of(encoder), by);
        return;
    }
    if (menu == MENU_HEAD3) {
        if (button_pressed(BTN_SHIFT)) fugue_set_cc(f, selected, encoder, clamp(h->cc[encoder] + by, 0, 119));
        else fugue_set_cc_value(f, selected, encoder, clamp(h->cc_value[encoder] + by, CC_OFF, 127));
        return;
    }
    if (button_pressed(BTN_SHIFT)) {
        if (encoder == 0) scroll = clamp(scroll + by, 0, DEGREES - PADS_ROWS);
        if (encoder == 1) h->octave = (int8_t)clamp(h->octave + by, -3, 3);
        if (encoder == 2) h->jump = (uint8_t)clamp(h->jump + by * 5, 0, 100);
        if (encoder == 3) h->swing = (uint8_t)clamp(h->swing + by, SWING_MIN, SWING_MAX);
        return;
    }
    switch (menu * 4 + encoder) {
    case 0: h->division = (uint8_t)clamp(h->division + by, 0, DIV_COUNT - 1); break;
    case 1: h->direction = (uint8_t)clamp(h->direction + by, 0, DIR_COUNT - 1); break;
    case 2: h->transpose = (int8_t)clamp(h->transpose + by, -14, 14); break;
    case 3: h->channel = (uint8_t)clamp(h->channel + by, 0, 15); break;
    case 4: fugue_set_on(f, selected, by > 0); break;
    case 5: fugue_set_own(f, selected, by > 0); break;
    case 6: h->gate = (uint8_t)clamp(h->gate + by * 5, 5, 100); break;
    case 7: h->velocity = (uint8_t)clamp(h->velocity + by, 1, 127); break;
    case MENU_SONG1 * 4:
        if (!app.tempo.external) app.tempo.bpm = (uint16_t)clamp(app.tempo.bpm + by, 20, 300);
        break;
    case MENU_SONG1 * 4 + 1: f->root = (uint8_t)clamp(f->root + by, 0, 11); break;
    case MENU_SONG1 * 4 + 2: f->scale = (uint8_t)clamp(f->scale + by, 0, SCALE_COUNT - 1); break;
    case MENU_SONG1 * 4 + 3: f->octave = (uint8_t)clamp(f->octave + by, 0, 7); break;
    case MENU_RANDOM * 4: f->style = (uint8_t)clamp(f->style + by, 0, STYLE_COUNT - 1); break;
    case MENU_RANDOM * 4 + 1: f->density = (uint8_t)clamp(f->density + by * 5, 10, 100); break;
    case MENU_RANDOM * 4 + 2: f->accents = by > 0; break;
    case MENU_RANDOM * 4 + 3: f->what = (uint8_t)clamp(f->what + by, 0, WHAT_COUNT - 1); break;
    case MENU_SONG2 * 4: cvout_enable(f, by > 0); break;
    case MENU_SONG2 * 4 + 1:
        if (app.tempo.external != (by > 0)) {
            app_stop();
            app.tempo.external = by > 0;
        }
        break;
    case MENU_SONG2 * 4 + 2: app.clock_out = by > 0; break;
    case MENU_SONG2 * 4 + 3:
        app_silence();
        app.ports = (uint8_t)clamp(app.ports + by, 0, PORTS_COUNT - 1);
        break;
    default: break;
    }
}

void ui_input(void)
{
    control_event_t e;
    while (controls_read(&e)) {
        if (e.pressed) {
            splash_until = system_millis();
            clearing = false;       /* another button or pad: not meant */
            if (random_down) randomize(false);      /* before what comes next */
            random_down = false;
        }
        if (e.is_pad) pad(&e);
        else if (e.pressed) press(e.button);
    }
    if (slots_shown && !button_pressed(slot_button)) slots_shown = false;
    if (random_down && !button_pressed(BTN_RANDOM)) {
        random_down = false;
        randomize(false);
    }
    if (random_down && system_millis() - random_since >= HOLD_MS) {
        random_down = false;
        menu = MENU_RANDOM;
    }
    if (clearing && !button_pressed(BTN_INIT)) clearing = false;
    if (clearing && system_millis() - clear_since >= CLEAR_MS) {
        clearing = false;
        clear();
        say("PATTERN CLEARED", 0, "UNDO BRINGS BACK");
    }
    /* A release that got lost must not hold a step forever. */
    for (int x = 0; x < PADS_COLUMNS; x++)
        for (int y = 0; y < PADS_ROWS; y++)
            if (pad_down[x][y] && !pad_pressed(x, y) && system_millis() - pad_time[x][y] > 2 * HOLD_MS) pad_down[x][y] = false;
    for (int i = 0; i < ENC_COUNT; i++) {
        int by = enc_read(i);
        if (by && random_down) {
            random_down = false;
            menu = MENU_RANDOM;
        }
        if (by) turn(i, by);
    }
    const head_t *h = &app.f.heads[selected];
    if (held_step() >= 0) return;       /* the pads stay put */
    if (follow && app.f.running && h->pos >= 0) view_page = h->pos / PAGE_STEPS;
    int pages = shown_pattern()->length / PAGE_STEPS;
    if (view_page >= pages) view_page = pages - 1;
}

/* ---- Pads and button LEDs ---- */

static void draw_slots(void)
{
    leds_clear();
    bool blink = system_millis() / 150 % 2;
    for (int i = 0; i < SLOTS; i++) {
        slot_t what = saves_slot(i);
        if (i == asked && blink) continue;
        if (what == SLOT_FOREIGN) leds_set(i, 0, 40, 0, 0);
        else if (what == SLOT_EMPTY) leds_set(i, 0, 5, 5, 5);
        else leds_set(i, 0, i == saves_current() ? 60 : 0, i == saves_current() ? 60 : 30, i == saves_current() ? 60 : 0);
    }
    leds_show();
}

static void draw_pads(void)
{
    if (slots_shown) {
        draw_slots();
        return;
    }
    const fugue_t *f = &app.f;
    const pattern_t *p = shown_pattern();
    for (int x = 0; x < PADS_COLUMNS; x++) {
        int step = view_page * PAGE_STEPS + x;
        /* Every playhead that reads the pattern on the pads, mixed where they meet. */
        int light[3] = {0}, here = 0;
        for (int i = 0; i < HEADS; i++) {
            const head_t *h = &f->heads[i];
            if (!h->on || h->pos != step || fugue_pattern_of(f, i) != shown()) continue;
            for (int c = 0; c < 3; c++) light[c] += head_color[i][c];
            here++;
        }
        bool locked = step < p->length && fugue_has_locks(f, selected, step), held = column_held(x);
        for (int y = 0; y < PADS_ROWS; y++) {
            int degree = scroll + PADS_ROWS - 1 - y;
            bool note = step < p->length && p->steps[step] >> degree & 1;
            /* notes above or below what the pads show */
            bool beyond = step < p->length && ((y == 0 && p->steps[step] >> (degree + 1)) || (y == PADS_ROWS - 1 && p->steps[step] & ((1u << degree) - 1)));
            int rgb[3], level = p->levels[step] ? 30 + p->levels[step] * 7 / 10 : 100;       /* louder is brighter */
            for (int c = 0; c < 3; c++) {
                if (note && here) rgb[c] = light[c] / here + 24;                /* being played */
                else if (note) rgb[c] = (shown() == GLOBAL ? 26 : head_color[shown()][c] * 2 / 5) * level / 100;
                else if (held) rgb[c] = 9;
                else if (here) rgb[c] = light[c] / here / 7;
                else if (beyond) rgb[c] = 5;
                else if (locked) rgb[c] = c == 0 ? 7 : c == 1 ? 3 : 0;          /* amber: the selected playhead has locks here */
                else rgb[c] = fugue_is_root(f, degree) ? 1 : 0;                 /* the key's root, to find your way */
            }
            leds_set(x, y, (uint8_t)clamp(rgb[0], 0, LEDS_MAX_LEVEL), (uint8_t)clamp(rgb[1], 0, LEDS_MAX_LEVEL),
                     (uint8_t)clamp(rgb[2], 0, LEDS_MAX_LEVEL));
        }
    }
    leds_show();
}

static void draw_buttons(void)
{
    static const button_led_t number[HEADS] = {LED_SEQ1, LED_SEQ2, LED_SEQ3, LED_SEQ4};
    static const button_led_t bar[HEADS] = {LED_SEQ1_SEL, LED_SEQ2_SEL, LED_SEQ3_SEL, LED_SEQ4_SEL};
    static const button_led_t page_led[4] = {LED_16, LED_32, LED_48, LED_64};
    for (int i = 0; i < HEADS; i++) {
        leds_button(number[i], app.f.heads[i].on);
        leds_button(bar[i], i == selected);
    }
    /* Lit: in the pattern. Blinking: on the pads. Shift shows 80-128. */
    bool shift = button_pressed(BTN_SHIFT), blink = system_millis() / 250 % 2;
    int pages = shown_pattern()->length / PAGE_STEPS;
    for (int i = 0; i < 4; i++) {
        int page = i + (shift ? 4 : 0);
        leds_button(page_led[i], page < pages && (page != view_page || blink));
    }
    leds_button(LED_PLAY, app.f.running);
    leds_button(LED_STOP, !app.f.running);
    leds_button(LED_SHIFT, shift);
    leds_button(LED_MUTE, button_pressed(BTN_MUTE));
    leds_button(LED_FOLLOW, follow);
    leds_button(LED_CVOUT, cvout_state() == CVOUT_ON || cvout_state() == CVOUT_UNCALIBRATED);
    leds_button(LED_BACK, menu <= MENU_HEAD3);
    leds_button(LED_CONFIG, menu > MENU_HEAD3);
    leds_button(LED_RANDOM, true);
    leds_button(LED_UNDO, undo_pattern >= 0);
    leds_button(LED_SAVE, slots_shown && slot_button == BTN_SAVE);
    leds_button(LED_LOAD, slots_shown && slot_button == BTN_LOAD);
    leds_button(LED_COPY, true);
    leds_button(LED_PASTE, !shift && clipboard.length);
    leds_button(LED_CLEAR, shift);
    leds_button(LED_INIT, true);
}

/* ---- Screen ---- */

static uint8_t frame[DISPLAY_PAGES][DISPLAY_WIDTH];

static void pixel(int x, int y)
{
    if (x >= 0 && x < DISPLAY_WIDTH && y >= 0 && y < DISPLAY_HEIGHT) frame[y / 8][x] |= (uint8_t)(1u << y % 8);
}

static void box(int x, int y, int w, int h)
{
    for (int i = 0; i < w; i++)
        for (int j = 0; j < h; j++) pixel(x + i, y + j);
}

static void text(int x, int y, const char *s)
{
    for (; *s; s++, x += FONT_WIDTH + 1) {
        char c = *s < FONT_FIRST || *s > FONT_LAST ? '?' : *s;
        for (int i = 0; i < FONT_WIDTH; i++)
            for (int j = 0; j < FONT_HEIGHT; j++)
                if (font[c - FONT_FIRST][i] >> j & 1) pixel(x + i, y + j);
    }
}

static void item(int column, const char *label, const char *value)
{
    text(column * 32 + 1, 13, label);
    text(column * 32 + 1, 22, value);
}

/* Swaps light and dark, for a value that is locked. */
static void invert(int x, int y, int w)
{
    for (int i = x < 0 ? 0 : x; i < x + w && i < DISPLAY_WIDTH; i++)
        for (int j = y; j < y + 9; j++) frame[j / 8][i] ^= (uint8_t)(1u << j % 8);
}

static const char *number(char *s, const char *format, int v)
{
    snprintf(s, 12, format, v);
    return s;
}

static void draw_locks(int step)
{
    static const char *const labels[LOCK_CC] = {"VEL", "GATE", "TRANS", "PROB"};
    static const char *const formats[LOCK_CC] = {"%d", "%d%%", "%+d", "%d%%"};
    const head_t *h = &app.f.heads[selected];
    char s[48], n[12], label[12];
    snprintf(s, sizeof(s), "STEP %d HEAD %d %s", step + 1, selected + 1, lock_ccs ? "CC" : "NOTE");
    text(0, 0, s);
    box(0, 9, DISPLAY_WIDTH, 1);
    for (int i = 0; i < 4; i++) {
        int lock = lock_of(i), value = fugue_value(&app.f, selected, step, lock);
        if (lock >= LOCK_CC) item(i, number(label, "CC%d", h->cc[i]), value == CC_OFF ? "-" : number(n, "%d", value));
        else item(i, labels[lock], number(n, formats[lock], value));
        if (fugue_locked(&app.f, selected, step, lock)) invert(i * 32, 21, 31);
    }
}

static const char *const cv_names[] = {"OFF", "ON", "UNCAL", "ERROR"};

static void draw_menu(void)
{
    const fugue_t *f = &app.f;
    const head_t *h = &f->heads[selected];
    char s[48], n[12];
    int pages = shown_pattern()->length / PAGE_STEPS;
    if (menu <= MENU_HEAD3)
        snprintf(s, sizeof(s), "HEAD %d %-3s %-6s %d/%d", selected + 1, h->on ? "ON" : "OFF",
                 h->own ? "OWN" : "GLOBAL", view_page + 1, pages);
    else
        snprintf(s, sizeof(s), "%s %s %s", menu == MENU_RANDOM ? "RANDOM" : "SONG", root_names[f->root], scales[f->scale].name);
    text(0, 0, s);
    box(0, 9, DISPLAY_WIDTH, 1);

    if (button_pressed(BTN_SHIFT) && menu != MENU_HEAD3) {     /* what the encoders do with Shift */
        char rows[24];
        snprintf(rows, sizeof(rows), "%d-%d", scroll + 1, scroll + PADS_ROWS);
        item(0, "ROWS", rows);
        item(1, "OCT", number(n, "%+d", h->octave));
        item(2, "JUMP", number(n, "%d%%", h->jump));
        item(3, "SWING", number(n, "%d%%", h->swing));
        return;
    }
    switch (menu) {
    case MENU_HEAD1:
        item(0, "SPEED", div_names[h->division]);
        item(1, "DIR", dir_names[h->direction]);
        item(2, "TRANS", number(n, "%+d", h->transpose));
        item(3, "CHAN", number(n, "%d", h->channel + 1));
        break;
    case MENU_HEAD2:
        item(0, "HEAD", h->on ? "ON" : "OFF");
        item(1, "NOTES", h->own ? "OWN" : "GLOB");
        item(2, "GATE", number(n, "%d%%", h->gate));
        item(3, "VEL", number(n, "%d", h->velocity));
        break;
    case MENU_HEAD3:
        for (int i = 0; i < CCS; i++) {
            char label[12];
            item(i, number(label, "CC%d", h->cc[i]), h->cc_value[i] == CC_OFF ? "-" : number(n, "%d", h->cc_value[i]));
        }
        break;
    case MENU_SONG1: {
        /* Following: the tempo that comes in, or -- without a clock. */
        int bpm = app.tempo.external ? tempo_heard(&app.tempo, system_micros()) : app.tempo.bpm;
        item(0, app.tempo.external ? "SYNC" : "TEMPO", bpm ? number(n, "%d", bpm) : "--");
        item(1, "KEY", root_names[f->root]);
        item(2, "SCALE", scales[f->scale].name);
        item(3, "OCT", number(n, "%d", f->octave));
        break;
    }
    case MENU_RANDOM:
        item(0, "STYLE", style_names[f->style]);
        item(1, "DENS", number(n, "%d%%", f->density));
        item(2, "VELOC", f->accents ? "ON" : "OFF");
        item(3, "WHAT", what_names[f->what]);
        break;
    default:
        item(0, "CV", cv_names[cvout_state()]);
        item(1, "CLOCK", app.tempo.external ? "MIDI" : "INT");
        item(2, "CKOUT", app.clock_out ? "ON" : "OFF");
        item(3, "PORT", app.ports == PORTS_USB ? "USB" : app.ports == PORTS_TRS ? "TRS" : "BOTH");
        break;
    }
}

static bool draw_power(void)
{
    int ms = app_power_held();
    if (ms < 0) return false;
    text(0, 0, "SWITCHING OFF");
    box(0, 9, DISPLAY_WIDTH, 1);
    box(0, 18, clamp(DISPLAY_WIDTH - ms * DISPLAY_WIDTH / POWER_OFF_MS, 0, DISPLAY_WIDTH), 16);   /* what is left */
    text(0, 44, "RELEASE TO STAY ON");
    return true;
}

static bool draw_splash(void)
{
    if ((int32_t)(splash_until - system_millis()) <= 0) return false;
    char s[32];
    text(0, 0, "FUGUE MACHINE");
    box(0, 9, DISPLAY_WIDTH, 1);
    text(0, 18, version_name);
    snprintf(s, sizeof(s), "BUILD %s", version_build);
    text(0, 30, s);
    if (saves_current() >= 0) {
        snprintf(s, sizeof(s), "LOADED %d", saves_current() + 1);
        text(0, 50, s);
    }
    return true;
}

static bool draw_message(void)
{
    if (clearing) {
        text(0, 0, "HOLD TO CLEAR");
        box(0, 9, DISPLAY_WIDTH, 1);
        box(0, 15, clamp((int)((system_millis() - clear_since) * DISPLAY_WIDTH / CLEAR_MS), 0, DISPLAY_WIDTH), 10);
        return true;
    }
    bool fresh = (int32_t)(message_until - system_millis()) > 0;
    if (!slots_shown && !fresh) return false;
    if (slots_shown) text(0, 0, slot_button == BTN_SAVE ? "SAVE: TAP TOP ROW" : "LOAD: TAP TOP ROW");
    box(0, 9, DISPLAY_WIDTH, 1);
    if (fresh || asked >= 0) {
        text(0, 13, message[0]);
        text(0, 22, message[1]);
    }
    return true;
}

static void draw_lanes(void)
{
    const fugue_t *f = &app.f;
    char n[12];
    /* One lane per playhead: where it is in its pattern, whatever the pads show. */
    for (int i = 0; i < HEADS; i++) {
        const head_t *l = &f->heads[i];
        int y = 32 + i * 8, length = f->patterns[fugue_pattern_of(f, i)].length;
        if (i == selected) box(0, y, 1, 7);
        text(3, y, number(n, "%d", i + 1));
        text(11, y, l->own ? "O" : "G");
        if (!l->on) {
            text(20, y, "OFF");
            continue;
        }
        for (int x = 20; x < DISPLAY_WIDTH; x += 4) pixel(x, y + 3);
        if (l->pos >= 0) box(20 + (l->pos % length) * 104 / (length - 1), y, 4, 7);
    }
}

void ui_draw(void)
{
    /* The screen and the pads take turns, so neither holds up the clock for long. */
    static int turn_;
    if (turn_ == 0) {
        if (!leds_busy()) draw_pads();
        draw_buttons();
        memset(frame, 0, sizeof(frame));
        if (!draw_power() && !draw_splash()) {
            if (draw_message()) {}
            else if (held_step() >= 0) draw_locks(held_step());
            else draw_menu();
            draw_lanes();
        }
    } else {
        for (int page = (turn_ - 1) * 2; page < turn_ * 2; page++) display_write(page, 0, frame[page], DISPLAY_WIDTH);
    }
    turn_ = (turn_ + 1) % (DISPLAY_PAGES / 2 + 1);
}

void ui_saved(int status)
{
    if (status == SAVE_DONE) say("SAVED %d", saves_current(), "");
    if (status == SAVE_TOO_OFTEN) say("NOT SAVED: TOO MANY", 0, "WAIT 30 SECONDS");
    if (status == SAVE_FAILED) say("SAVING FAILED", 0, "TRY ANOTHER SLOT");
}

void ui_init(void)
{
    selected = view_page = scroll = 0;
    splash_until = system_millis() + SPLASH_MS;
    menu = MENU_HEAD1;
}
