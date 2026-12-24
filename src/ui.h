#ifndef UI_H
#define UI_H

#include "fugue.h"
#include "tempo.h"

typedef enum { PORTS_BOTH, PORTS_USB, PORTS_TRS, PORTS_COUNT } ports_t;

typedef struct {
    fugue_t f;
    tempo_t tempo;
    bool clock_out;
    uint8_t ports;
} app_t;

/* made by version.cmake */
extern const char *const version_name, *const version_build;

/* main.c */
extern app_t app;
void app_play(void);        /* from the top, also while playing */
void app_stop(void);
void app_silence(void);     /* end every note, e.g. before changing the outputs */
void app_cover(bool on);    /* while on, an interrupt plays: the caller may block, but not touch `app` or send MIDI */

#define POWER_OFF_MS 400    /* the SDK switches off once the power button is held this long */
int app_power_held(void);   /* for how many ms so far, -1 when it isn't */

void ui_init(void);         /* shows the version for a moment */
void ui_saved(int status);  /* how a save ended, save_status_t */
void ui_input(void);        /* buttons, pads and encoders */
void ui_draw(void);         /* pads, button LEDs and screen */

#endif
