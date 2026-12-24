/*
 * MIDI out with a fast lane. Clock, start and stop overtake everything that
 * still waits, so a burst of notes or controllers never makes other gear drift.
 */
#ifndef MIDIOUT_H
#define MIDIOUT_H

#include <stdbool.h>
#include <stdint.h>

/* status 0xF8 and up: one byte, in the fast lane. trs, usb: where it goes. */
void midiout_send(bool trs, bool usb, uint8_t status, uint8_t data1, uint8_t data2);
void midiout_flush(uint32_t now_us);    /* often */

#endif
