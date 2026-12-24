/* Fugue machine for the OXI ONE MK1: MIDI out, clock and the main loop. See README.md. */
#include "board.h"
#include "controls.h"
#include "cvout.h"
#include "debug.h"
#include "display.h"
#include "leds.h"
#include "midi.h"
#include "midiout.h"
#include "saves.h"
#include "system.h"
#include "ui.h"

app_t app;

static void send(uint8_t status, uint8_t data1, uint8_t data2)
{
    midiout_send(app.ports != PORTS_USB, app.ports != PORTS_TRS, status, data1, data2);
}

/* ---- Transport ---- */

static void send_clock(uint8_t status)
{
    if (app.clock_out && !app.tempo.external) send(status, 0, 0);
}

static void ticks(int n)
{
    while (n-- > 0 && app.f.running) {
        if (app.f.tick % (PPQN / 24) == 0) send_clock(0xF8);
        fugue_tick(&app.f);
    }
}

void app_play(void)
{
    if (app.tempo.external) return;     /* the other device starts it */
    send_clock(0xFA);
    fugue_start(&app.f);
    tempo_restart(&app.tempo, system_micros());
}

void app_stop(void)
{
    if (app.f.running) send_clock(0xFC);
    fugue_stop(&app.f);
    app_silence();
}

void app_silence(void)
{
    for (int i = 0; i < HEADS; i++) {
        bool on = app.f.heads[i].on;
        fugue_set_on(&app.f, i, false);
        fugue_set_on(&app.f, i, on);
    }
    /* All notes off, in case the synth missed one. */
    for (uint8_t c = 0; c < 16; c++) send((uint8_t)(0xB0 | c), 123, 0);
}

static void midi_in(void)
{
    midi_msg_t m;
    while (midi_read(&m)) {
        if (!app.tempo.external) continue;
        switch (m.data[0]) {
        case 0xFA:
            fugue_start(&app.f);
            tempo_restart(&app.tempo, system_micros());
            break;
        case 0xFB: app.f.running = true; break;
        case 0xFC: app_stop(); break;
        case 0xF8:
            tempo_listen(&app.tempo, system_micros());
            if (app.f.running) ticks(tempo_pulse(&app.tempo, system_micros()));
            break;
        default: break;
        }
    }
}

/* ---- Playing on while the main loop is busy ---- */

static uint32_t played_at, longest_pause;
static uint8_t covered;     /* after a load: loops until its longest pause is known */

/* Everything that has to be on time. */
static void play(void)
{
    uint32_t now = system_micros();
    if (now - played_at > longest_pause) longest_pause = now - played_at;
    played_at = now;
    midi_in();
    if (app.f.running) ticks(tempo_ticks(&app.tempo, system_micros()));
    cvout_update(&app.f, system_micros());
    midiout_flush(system_micros());
}

/*
 * The external flash holds up the main loop for up to tens of milliseconds.
 * Meanwhile TIM4, which the SDK doesn't use, calls play() every 0.25 ms. Its
 * priority is below all of the SDK's interrupts, so MIDI and CV work as ever.
 * Between cover on and off, the main loop must leave alone what play() uses.
 */
#define COVER_US        250
#define COVER_PRIORITY  10

void TIM4_IRQHandler(void)
{
    TIM4->SR = 0;
    play();
}

void app_cover(bool on)
{
    if (on) {
        TIM4->CNT = 0;
        TIM4->SR = 0;
        NVIC_ClearPendingIRQ(TIM4_IRQn);
        NVIC_EnableIRQ(TIM4_IRQn);
        TIM4->CR1 = TIM_CR1_CEN;
    } else {
        TIM4->CR1 = 0;
        NVIC_DisableIRQ(TIM4_IRQn);
        __DSB();
        __ISB();
        covered = 2;
    }
}

static void cover_init(void)
{
    __HAL_RCC_TIM4_CLK_ENABLE();
    TIM4->PSC = HAL_RCC_GetPCLK1Freq() * 2 / 1000000 - 1;   /* microseconds, like TIM5 in the SDK */
    TIM4->ARR = COVER_US - 1;
    TIM4->EGR = TIM_EGR_UG;
    TIM4->SR = 0;
    TIM4->DIER = TIM_DIER_UIE;
    NVIC_SetPriority(TIM4_IRQn, COVER_PRIORITY);
}

/* Only watches, for the warning on the screen: the SDK does the switching off. */
int app_power_held(void)
{
    static bool released;       /* at power-on it is still held */
    static bool held;
    static uint32_t since;
    if (HAL_GPIO_ReadPin(PWR_BTN_PORT, PWR_BTN_PIN) != GPIO_PIN_SET) {
        released = true;
        held = false;
        return -1;
    }
    if (!released) return -1;
    if (!held) since = system_millis();
    held = true;
    return (int)(system_millis() - since);
}

static void run_save(void)
{
    static uint32_t since;
    save_status_t status = saves_run();
    if (status == SAVE_IDLE) {
        since = system_millis();
        if (covered && --covered) return;
        if (longest_pause > 1000) debug_printf("longest pause %lu us", (unsigned long)longest_pause);
        longest_pause = 0;
    } else if (status != SAVE_BUSY) {
        ui_saved(status);
        covered = 0;
        debug_printf("save %d: %lu ms, longest pause %lu us", (int)status, (unsigned long)(system_millis() - since),
                     (unsigned long)longest_pause);
    }
}

int main(void)
{
    system_init();
    display_init();
    leds_init();
    controls_init();
    midi_init();
    cover_init();
    debug_init();   /* answers the SysEx that restarts into update mode, see flash.sh */

    app.tempo.bpm = 110;
    app.clock_out = true;
    fugue_init(&app.f, system_micros() * 2654435761u, send);
    ui_init();
    if (saves_init() && saves_newest() >= 0) saves_load(saves_newest());     /* where you left off, if you saved it */

    uint32_t drawn = 0;
    for (;;) {
        play();
        ui_input();
        run_save();
        if (system_millis() - drawn >= 6) {     /* a full redraw every 30 ms, in 5 parts */
            drawn = system_millis();
            ui_draw();
        }
    }
}
