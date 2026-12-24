# Fugue machine for the OXI ONE MK1

**Alpha: it works, but expect bugs, and controls may still change.**

One pattern, four playheads, each with its own speed, direction, transpose and
MIDI channel. Replaces the official firmware until you install that again.

New here? [Install it](#install), then follow [Your first fugue](#your-first-fugue).

![The screen and pads in different modes](docs/preview.png)

Runs on the MK1 and plays over USB MIDI. **Save before you switch off:** nothing is
saved by itself.

The first time, macOS asks to allow the accessory; until then there is no MIDI port.

## Install

For the OXI ONE **MK1** only, not the MKII. It replaces the official firmware
until you install that again. This is unofficial firmware, without warranty; OXI
Instruments does not support it.

1. Download `oxi-fugue-....syx` from the newest [release](https://github.com/HeroIdema/oxi-fugue/releases).
2. Switch the OXI ONE off, connect it over USB, hold **Mute** and switch it on.
3. In the OXI app, open the firmware update page, choose **Update Firmware from
   File** and pick the `.syx` file.

To go back to the official firmware, do the same with the official update. The
fugue machine only touches the memory with your official projects when you save, and
then only its last 128 KB. **Back up your projects with the OXI app first**: a slot
that holds one of them shows red, and replacing it destroys that project.

## Your first fugue

It takes about five minutes. You need a synth on USB or TRS MIDI, or a computer
with a soft synth.

**1. Hear one playhead.** Set the synth to MIDI channel 1 and press **Play**. The
OXI ONE starts with a random tune in C minor, and a red column walks over the
white notes. That is playhead 1. Press **Random** until you hear a tune you like.

**2. Add a second voice.** Hold **Mute** and press **2**. A green column joins in,
reading the same notes at half the speed and an octave lower. It sends on channel
2. With a single synth, press **2** to select it and turn **encoder 4** down to
channel 1.

**3. Add the other two.** Hold **Mute** and press **3**, then **4**. Playhead 3
(blue) goes backwards, playhead 4 (purple) bounces back and forth in triplets.
They send on channels 3 and 4.

**4. Make them your own.** Press **1**-**4** to select a playhead and turn:

- encoder 1 for its speed. Try 1/4 on playhead 2 for a slow bass.
- encoder 2 for its direction
- encoder 3 to transpose it within the scale. +2 is a third, +4 a fifth.
- **Shift** + encoder 2 for its octave

**5. Change the key.** Press **Back**, then turn encoder 2 for the key and encoder
3 for the scale. All playheads follow and the tune stays. Press a playhead's
number to go back to it.

**6. Edit the tune.** Tap pads to add and remove notes. Press **32** for 32 steps,
then **Random** to fill them. **Undo** brings the last tune back.

**7. Lock a step.** Hold a pad in a column with a note and turn encoder 4 down to
50%. The selected playhead now plays that step half of the time; the others still
always play it. Tap **Shift** while holding to lock CCs instead, such as a filter
on CC 74.

**8. Break away.** Select a playhead, press its number again and turn encoder 2 to
`OWN`. It gets its own copy of the tune, in its own colour. Press **Random** and
only that playhead changes.

**9. Keep it.** Hold **Save** and tap a pad in the top row. It is back when you
switch the OXI ONE on again.

**No sound?** Check that the synth's channel matches `CHAN` on the screen, and
that macOS isn't asking to allow the accessory.

## Controls

| Press | Does |
|---|---|
| Play / Stop | start from the top (also restarts while playing) / stop |
| 1-4 | select a playhead; again for its next menu page (3) |
| Mute + 1-4 | turn a playhead on or off |
| 16 / 32 / 48 / 64 | show that page, extending the pattern if it is shorter |
| Shift + 16 ... 64 | the same for 80 / 96 / 112 / 128 |
| End + 16 ... 64 | set exactly that length, shorter too |
| Pads, short tap | notes on and off, one scale degree per row, lowest at the bottom |
| Hold pads + encoders | parameter locks for those steps, see below |
| Shift + encoder 1 | scroll the pads up and down |
| Shift + encoder 2 | the selected playhead's octave, -3 to +3 |
| Random | a new tune in the current key |
| Shift + Random | small changes to the tune |
| Undo | undo the last random, paste, clear or load; again to redo |
| Hold Save + top row of pads | save to one of 16 slots, see below |
| Hold Load + top row of pads | load a slot, also while playing |
| Copy, Paste | copy and paste the notes on the pads |
| Shift + Paste | clear them, and the selected playhead's locks |
| Shift + LFO | CV and gate outputs (experimental) on or off, also Shift + encoder 3 |
| Mod | the pads follow the selected playhead, or stay on a page |
| Back | song menu (two pages), then back to the playhead |

| Menu | Encoder 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| Playhead | speed | direction | transpose (scale degrees) | MIDI channel |
| Playhead, page 2 | on / off | global / own pattern | gate | velocity |
| Playhead, page 3 | CC A value | CC B value | CC C value | CC D value |
| Playhead, page 3, with Shift | its number | its number | its number | its number |
| Song | tempo (`SYNC`: the incoming one) | key | scale | octave of all playheads |
| Song, page 2 | density of random tunes | clock: internal / MIDI | send clock | port: both / USB / TRS |

## Saving and loading

A slot holds everything: patterns, locks, playheads, tempo, key and the other
settings. Only CV and gate always start off. Hold Save or Load to see the slots:

| Pad | Slot |
|---|---|
| dim white | empty |
| green | saved |
| bright white | the one you saved or loaded last |
| red | something else, probably an official project |

- Saving over the bright one takes one tap; over green or red ones, a second tap.
- Switching on loads the slot you saved most recently.
- Notes, MIDI clock and CV keep running while it saves or loads.
- MIDI clock always goes out first, ahead of notes and CCs that still wait.
- Loading replaces what you had. Undo brings it back.

## Parameter locks

A lock is the selected playhead's own value for one step. Other playheads keep
theirs, also when they read the same pattern. Hold one or more pads in a step's
column, on any row, with or without a note:

| While holding, turn | Encoder 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| Note | velocity | gate | transpose | probability |
| CC | CC A | CC B | CC C | CC D |

- Tap Shift while holding to switch between note and CC. It stays that way for
  the next steps, and opening menu page 3 also switches to CC.
- Push an encoder to remove that lock; Paste removes all of the step's.
- Locked values are inverted on the screen. Steps with locks glow amber.
- CC locks also work on steps without a note. After the locked step the CC goes
  back to its value on menu page 3. While that is `-`, it stays at the last lock.
- A step skipped by its probability also skips its CCs.
- Locks belong to the playhead and step number, not to a pattern: they stay when
  you randomise, paste, or switch between the global and own pattern.

## CV and gate (experimental)

**Not tried with real gear yet: voltages and tuning have not been measured.** Turn
the volume down first, and check that your gear can take -3 to +5 V. If you try
it, please [report](https://github.com/HeroIdema/oxi-fugue/issues) how it went.

Off until you press Shift + LFO; the `cv gate` light shows that it is on.

| Playhead | Pitch | Gate | Velocity |
|---|---|---|---|
| 1 | CV 1 | gate 1 | CV 5 |
| 2 | CV 2 | gate 2 | CV 6 |
| 3 | CV 3 | gate 3 | CV 7 |
| 4 | CV 4 | gate 4 | CV 8 |

- Pitch is 1 V per octave, 0 V at MIDI note 36, from -3 V to +5 V. Notes outside
  that move by octaves.
- Gates are 5 V. Velocity is 0 to 5 V and stays until the next note.
- A step with several notes plays its highest one. MIDI still gets all of them.
- Hold Shift to see `CV`: `UNCAL` means that the OXI ONE's factory calibration
  wasn't found, so tuning is off; `ERROR` that the outputs don't answer.

## Following another device

Set `CLOCK` on the second song page to `MIDI`. The OXI ONE then starts, stops and
keeps time with MIDI clock from USB or TRS, and its own Play does nothing. The
song page shows the incoming tempo under `SYNC`, or `--` when no clock arrives. Use
one clock source: two at once count double.

## Pads

White notes: the global pattern. Coloured notes: the playhead's own (1 red,
2 green, 3 blue, 4 purple). Playheads are columns in their colour. The pads show
the playheads that read the pattern on display; the screen shows all four. The
root of the key glows faintly.

## Build, test, flash

Needs CMake, Ninja, STM32CubeIDE (for its compiler) and the SDK next to this folder:

    git clone --recurse-submodules https://github.com/OXI-Instruments/OXI-ONE-MK1-SDK ../OXI-ONE-MK1-SDK
    python3 -m venv .venv && .venv/bin/pip install -r ../OXI-ONE-MK1-SDK/tools/requirements.txt

Then:

    export ARM_TOOLCHAIN_DIR="$(ls -d /Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/*gnu-tools-for-stm32*/tools | tail -1)"
    cmake -S . -B build -G Ninja && cmake --build build
    test/run.sh
    ./flash.sh

`flash.sh` restarts the OXI ONE in update mode over USB MIDI and uploads the
build. Save first, and press Stop so no note hangs in the synth.
If the OXI ONE doesn't answer, hold Mute while switching it on and run it again:
that always works, whatever firmware is installed.

Any program can send the update mode message, over USB MIDI only:

    F0 00 21 5B 00 01 7D 04 F7

It comes from the SDK's `debug_init()`, which also lets the computer read the
OXI ONE's memory, and restarts in update mode by itself after three crashes in a row.

### Releases

Changes go to `main` without a version. A version is only made now and then, when
there is enough new to be worth installing. While in alpha they are called
`v0.1.0-alpha`, `v0.2.0-alpha` and so on, and are marked as pre-releases.

`./release.sh v0.2.0-alpha notes.md` tests, builds and drafts one on GitHub. Try
that build on an OXI ONE before you publish the draft.

## License

[MIT](LICENSE). The firmware also contains the OXI ONE MK1 SDK, TinyUSB, ST's HAL,
CMSIS and the Arm toolchain's C library, under their own licenses; each release
includes them.
