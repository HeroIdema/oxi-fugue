/* Drives the real UI with stand-ins for the hardware: checks the buttons, and draws the panel to a PPM. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "controls.h"
#include "display.h"
#include "leds.h"
#include "../src/ui.h"
#include "../src/cvout.h"
#include "cv.h"
#include "../src/saves.h"
#include "flash.h"
bool cv_init(void) { return true; }
bool cv_calibrated(void) { return true; }
void cv_set_mv(int c, int32_t mv) { (void)c; (void)mv; }
void gates_set(uint8_t m) { (void)m; }

app_t app;
static uint8_t oled[8][128], pads[8][16][3];
static bool held[16][8], down[BTN_COUNT], leds[LED_BUTTON_COUNT];
static control_event_t queue[8]; static int queued; static int enc[4];
static uint32_t ms;
void display_write(int p, int c, const uint8_t *d, size_t n) { memcpy(&oled[p][c], d, n); }
void leds_clear(void) { memset(pads, 0, sizeof pads); }
void leds_set(int x, int y, uint8_t r, uint8_t g, uint8_t b) { pads[y][x][0] = r; pads[y][x][1] = g; pads[y][x][2] = b; }
bool leds_show(void) { return true; }
bool leds_busy(void) { return false; }
void leds_button(button_led_t l, bool on) { leds[l] = on; }
bool pad_pressed(int x, int y) { return held[x][y]; }
bool button_pressed(button_t b) { return down[b]; }
bool controls_read(control_event_t *e) { if (!queued) return false; *e = queue[--queued]; return true; }
int enc_read(int i) { int v = enc[i]; enc[i] = 0; return v; }
uint32_t system_micros(void) { return 123456 + ms * 1000; }
uint32_t system_millis(void) { return ms; }
void app_play(void) { fugue_start(&app.f); }
void app_stop(void) { fugue_stop(&app.f); }
void app_silence(void) {}
void app_cover(bool on) { (void)on; }
static void send(uint8_t a, uint8_t b, uint8_t c) { (void)a; (void)b; (void)c; }

static void tap(button_t b) { queue[queued++] = (control_event_t){.pressed = true, .button = b}; ui_input(); }
static void with(button_t hold, button_t b) { down[hold] = true; tap(b); down[hold] = false; }
static void touch(int x, int y, bool on) { held[x][y] = on; queue[queued++] = (control_event_t){.is_pad = true, .pressed = on, .x = (uint8_t)x, .y = (uint8_t)y, .time = ms}; ui_input(); }
static void pad(int x, int y) { touch(x, y, true); ms += 80; touch(x, y, false); }
static void turn(int i, int by) { enc[i] = by; ui_input(); }
static void draw(void) { for (int i = 0; i < 5; i++) ui_draw(); }

#define W 1000
#define H 520
#define SHOTS 12
static uint8_t img[H * SHOTS / 2][W * 2][3];
static void rect(int s, int x, int y, int w, int h, const uint8_t *c)
{
    int ox = s % 2 * W, oy = s / 2 * H;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) memcpy(img[oy + y + j][ox + x + i], c, 3);
}
static void shot(int s)
{
    draw();
    const uint8_t back[3] = {24, 24, 26}, dark[3] = {5, 5, 8}, lit[3] = {225, 235, 255};
    rect(s, 4, 4, W - 8, H - 8, back); rect(s, 14, 14, 128 * 3 + 12, 64 * 3 + 12, dark);
    for (int y = 0; y < 64; y++) for (int x = 0; x < 128; x++) if (oled[y / 8][x] >> y % 8 & 1) rect(s, 20 + x * 3, 20 + y * 3, 3, 3, lit);
    for (int y = 0; y < 8; y++) for (int x = 0; x < 16; x++) {
        uint8_t c[3]; for (int k = 0; k < 3; k++) { int v = pads[y][x][k]; c[k] = (uint8_t)(v ? 34 + v * 221 / 76 : 34); }
        rect(s, 20 + x * 60, 232 + y * 34, 54, 29, c);
    }
}

int main(int argc, char **argv)
{
    app.tempo.bpm = 110; fugue_init(&app.f, 991, send); ui_init();
    fugue_t *f = &app.f; pattern_t *g = &f->patterns[GLOBAL];

    /* Mute + 1-4 */
    draw(); assert(leds[LED_SEQ1] && !leds[LED_SEQ2]);
    for (int i = 1; i < 4; i++) with(BTN_MUTE, (button_t[]){BTN_SEQ1, BTN_SEQ2, BTN_SEQ3, BTN_SEQ4}[i]);
    for (int i = 0; i < 4; i++) assert(f->heads[i].on);
    with(BTN_MUTE, BTN_SEQ1); assert(!f->heads[0].on); with(BTN_MUTE, BTN_SEQ1); assert(f->heads[0].on);
    draw(); assert(leds[LED_SEQ1_SEL] && !leds[LED_SEQ2_SEL]);      /* muting doesn't select */
    /* pages: extend, never shorten without End */
    tap(BTN_UP); assert(g->length == 32); tap(BTN_LEFT); assert(g->length == 32);
    with(BTN_SHIFT, BTN_RIGHT); assert(g->length == 128); down[BTN_END] = true; tap(BTN_LEFT); down[BTN_END] = false; assert(g->length == 16);
    /* pads, undo, clear */
    uint16_t was = g->steps[5]; pad(5, 7); assert(g->steps[5] == (was ^ 1)); pad(5, 7); assert(g->steps[5] == was);
    pattern_t before = *g; tap(BTN_RANDOM); assert(memcmp(&before, g, sizeof before)); tap(BTN_UNDO); assert(!memcmp(&before, g, sizeof before));
    with(BTN_SHIFT, BTN_PASTE); assert(!g->steps[0]); tap(BTN_UNDO); assert(g->steps[0]);
    /* menus */
    tap(BTN_LFO); assert(cvout_state() == CVOUT_OFF); with(BTN_SHIFT, BTN_LFO); draw(); assert(cvout_state() == CVOUT_ON && leds[LED_CVOUT]);
    with(BTN_SHIFT, BTN_LFO); draw(); assert(cvout_state() == CVOUT_OFF && !leds[LED_CVOUT]);
    turn(0, 1); assert(f->heads[0].division == 11); turn(0, -1); turn(3, 40); assert(f->heads[0].channel == 15); turn(3, -40);
    down[BTN_SHIFT] = true; turn(0, 3); turn(0, -3); down[BTN_SHIFT] = false; assert(f->heads[0].division == 10);

    down[BTN_SHIFT] = true; turn(1, 1); assert(f->heads[0].octave == 1 && !f->heads[1].octave); turn(1, 9); assert(f->heads[0].octave == 3); turn(1, -3);
    shot(8); down[BTN_SHIFT] = false; assert(f->heads[0].octave == 0 && f->heads[0].direction == DIR_FORWARD);
    tap(BTN_MOD); app_play(); for (int i = 0; i < 24 * 6 + 1; i++) fugue_tick(f);
    shot(0);                                            /* global pattern, four heads */
    tap(BTN_SEQ3); tap(BTN_SEQ3); turn(1, 1); tap(BTN_RANDOM); assert(f->heads[2].own && memcmp(&f->patterns[2], g, sizeof *g));
    shot(1);                                            /* head 3's own pattern */
    tap(BTN_BACK); turn(1, 2); turn(2, 1); with(BTN_MUTE, BTN_SEQ4); shot(2);
    tap(BTN_BACK); shot(3);

    /* locks: hold and turn, on head 1 only, without touching the note */
    tap(BTN_SEQ1); assert(!f->heads[0].own); uint16_t kept = g->steps[4]; uint8_t (*l)[LOCKS] = f->heads[0].locks;
    touch(4, 3, true); turn(0, -40); turn(3, -10); tap(BTN_SHIFT); turn(0, 30); shot(5); tap(BTN_SHIFT); shot(4);
    int page_length = g->length; tap(BTN_UP); assert(g->length == page_length);          /* pages wait while a step is held */
    ms += 50; touch(4, 3, false);
    assert(g->steps[4] == kept && fugue_value(f, 0, 4, LOCK_VELOCITY) == 60 && fugue_value(f, 0, 4, LOCK_CHANCE) == 50 && fugue_value(f, 0, 4, LOCK_CC) == 94);
    assert(f->heads[0].velocity == 100 && !fugue_has_locks(f, 1, 4) && !fugue_has_locks(f, 0, 5));
    touch(4, 0, true); ms += 1000; touch(4, 0, false); assert(g->steps[4] == kept);      /* only looking */
    touch(4, 0, true); tap(BTN_ENC1); touch(4, 0, false); assert(!l[4][LOCK_VELOCITY] && l[4][LOCK_CHANCE] && g->steps[4] == kept);
    touch(8, 0, true); touch(9, 1, true); turn(2, 7); touch(8, 0, false); touch(9, 1, false);   /* two at once */
    assert(l[8][LOCK_TRANSPOSE] && l[9][LOCK_TRANSPOSE] && fugue_value(f, 0, 9, LOCK_TRANSPOSE) == 7);
    shot(6);
    with(BTN_SHIFT, BTN_PASTE); assert(!l[4][LOCK_CHANCE] && !g->steps[0]); tap(BTN_UNDO); assert(l[4][LOCK_CHANCE] && g->steps[0]);
    tap(BTN_RANDOM); touch(4, 0, true); turn(1, 1); touch(4, 0, false); tap(BTN_UNDO); assert(l[4][LOCK_GATE]);  /* undoing a tune keeps locks */
    touch(4, 0, true); tap(BTN_PASTE); touch(4, 0, false); assert(!fugue_has_locks(f, 0, 4) && fugue_has_locks(f, 0, 8) && g->steps[0]);
    /* the CC choice stays for the next step, and a quick Shift tap leaves the note alone */
    kept = g->steps[2]; touch(2, 0, true); tap(BTN_SHIFT); touch(2, 0, false); assert(g->steps[2] == kept);
    touch(3, 0, true); turn(2, 1); touch(3, 0, false); assert(l[3][LOCK_CC + 2] && !l[3][LOCK_TRANSPOSE]);
    touch(3, 0, true); tap(BTN_ENC3); tap(BTN_SHIFT); touch(3, 0, false); assert(!fugue_has_locks(f, 0, 3));
    held[3][3] = true; touch(3, 3, true); held[3][3] = false; ms += 1000; ui_input(); turn(0, 1); assert(!fugue_has_locks(f, 0, 3)); turn(0, -1);  /* lost release */
    tap(BTN_SEQ1); tap(BTN_SEQ1); turn(0, 65); down[BTN_SHIFT] = true; turn(1, 5); down[BTN_SHIFT] = false;
    touch(2, 0, true); turn(0, 1); touch(2, 0, false); assert(l[2][LOCK_CC]);
    assert(f->heads[0].cc_value[0] == 64 && f->heads[0].cc[1] == 76 && f->heads[0].cc_value[1] == CC_OFF); shot(7);
    app.tempo.external = true; tap(BTN_BACK); for (int i = 0; i < 60; i++) { ms += 20; tempo_listen(&app.tempo, system_micros()); }
    turn(0, 5); assert(app.tempo.bpm == 110 && tempo_heard(&app.tempo, system_micros()) == 125); shot(9); app.tempo.external = false;

    /* save and load: hold and tap; anything already there takes two taps */
    ms += 5000; memset(flash, 0xFF, sizeof flash); memset(flash + FLASH_SIZE - 16 * 8192 + 5 * 8192, 0x5A, 8192); saves_init();
#define SAVE() do { save_status_t s_; while ((s_ = saves_run()) == SAVE_BUSY) {} if (s_ != SAVE_IDLE) ui_saved(s_); } while (0)
    pattern_t kept_tune = *g; bool ran = f->running;
    pad(2, 0); pad(2, 0); assert(!erases);              /* without Save it is just a pad */
    down[BTN_SAVE] = true; tap(BTN_SAVE); pad(2, 3); assert(saves_run() == SAVE_IDLE);     /* only the top row */
    pad(2, 0); SAVE(); assert(saves_slot(2) == SLOT_USED && saves_current() == 2); draw(); assert(leds[LED_SAVE]);
    pad(3, 0); SAVE(); assert(saves_slot(3) == SLOT_USED);
    int n = erases; pad(2, 0); SAVE(); assert(erases == n); pad(4, 0); SAVE(); assert(saves_slot(4) == SLOT_USED);     /* another pad forgets the question */
    n = erases; pad(5, 0); SAVE(); assert(erases == n && saves_slot(5) == SLOT_FOREIGN); shot(10);
    ui_input(); down[BTN_SAVE] = false; ui_input(); down[BTN_SAVE] = true; tap(BTN_SAVE); pad(5, 0); SAVE(); assert(erases == n);      /* and so does letting go */
    down[BTN_SAVE] = false; ui_input(); assert(!memcmp(&kept_tune, g, sizeof *g) && f->running == ran);
    tap(BTN_RANDOM); int bpm = app.tempo.bpm; app.tempo.bpm = 77; pattern_t unsaved = *g;
    down[BTN_LOAD] = true; tap(BTN_LOAD); pad(7, 0); pad(5, 0); assert(app.tempo.bpm == 77); pad(2, 0); shot(11); down[BTN_LOAD] = false; ui_input();
    assert(!memcmp(&kept_tune, g, sizeof *g) && app.tempo.bpm == bpm && f->running == ran);
    tap(BTN_UNDO); assert(!memcmp(&unsaved, g, sizeof *g) && app.tempo.bpm == 77); tap(BTN_UNDO); assert(!memcmp(&kept_tune, g, sizeof *g));
    tap(BTN_RANDOM); tap(BTN_UNDO); assert(!memcmp(&kept_tune, g, sizeof *g));      /* the last thing done is what is undone */
    if (argc > 1) { FILE *o = fopen(argv[1], "wb"); fprintf(o, "P6 %d %d 255\n", W * 2, H * SHOTS / 2); fwrite(img, 1, sizeof img, o); fclose(o); }
    puts("buttons and menus passed");
}
