/* Fugue machine for the OXI ONE MK1: MIDI out, clock and the main loop. See README.md. */
#include "controls.h"
#include "debug.h"
#include "display.h"
#include "leds.h"
#include "midi.h"
#include "system.h"
#include "ui.h"

app_t app;

/* ---- MIDI out ---- */

/*
 * Messages wait here until the port has room, in order. When it fills up, new
 * notes and controllers are left out but note-offs still fit, so no note hangs.
 */
#define QUEUE 512
#define QUEUE_KEEP 160      /* room only note-offs and clock may use */
typedef struct {
    uint8_t data[QUEUE][3];
    uint32_t head, tail;
} queue_t;
static queue_t queues[2];
static const midi_port_t port_of[2] = {MIDI_TRS_OUT, MIDI_USB};

static void send(uint8_t status, uint8_t note, uint8_t velocity)
{
    for (int i = 0; i < 2; i++) {
        if (app.ports == (i ? PORTS_TRS : PORTS_USB)) continue;
        if (i && !midi_usb_connected()) continue;
        queue_t *q = &queues[i];
        uint32_t room = QUEUE - (q->head - q->tail);
        if (room <= ((status & 0xF0) == 0x90 || ((status & 0xF0) == 0xB0 && note < 120) ? QUEUE_KEEP : 0u)) continue;
        uint8_t *m = q->data[q->head++ % QUEUE];
        m[0] = status;
        m[1] = note;
        m[2] = velocity;
    }
}

static void flush(void)
{
    for (int i = 0; i < 2; i++) {
        queue_t *q = &queues[i];
        if (i && !midi_usb_connected()) q->tail = q->head;
        while (q->tail != q->head) {
            const uint8_t *m = q->data[q->tail % QUEUE];
            if (!midi_write(port_of[i], m, m[0] >= 0xF8 ? 1 : 3)) break;
            q->tail++;
        }
    }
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
            if (app.f.running) ticks(tempo_pulse(&app.tempo, system_micros()));
            break;
        default: break;
        }
    }
}

int main(void)
{
    system_init();
    display_init();
    leds_init();
    controls_init();
    midi_init();
    debug_init();   /* answers the SysEx that restarts into update mode, see flash.sh */

    app.tempo.bpm = 110;
    app.clock_out = true;
    fugue_init(&app.f, system_micros() * 2654435761u, send);
    ui_init();

    uint32_t drawn = 0;
    for (;;) {
        midi_in();
        if (app.f.running) ticks(tempo_ticks(&app.tempo, system_micros()));
        flush();
        ui_input();
        if (system_millis() - drawn >= 6) {     /* a full redraw every 30 ms, in 5 parts */
            drawn = system_millis();
            ui_draw();
        }
    }
}
