# bhrikk

A drone, bass, texture and noise machine for the TrimUI Brick, after the concept of the Forge TME VHIKK X. One of 27
algorithms runs through a filter and a stereo delay with a frequency shifter in its feedback, then an ambient reverb.
Three modulators and a walker move it by themselves.

The sound core is [FIKH-S](https://github.com/swtdr34mz-afk/FIKH-S) by swtdr34mz, moved from the M-VAVE FM-1 to the
Brick. Algorithms 1 to 22 sound exactly as they do there; 23 to 27 are new.

Unofficial: not made or supported by Forge TME, Walrus Audio, M-VAVE or TrimUI.

![The main screen](docs/screen-main.png)

## Install

Download the zip for your firmware from [Releases](https://github.com/pixelscript/bhrikk/releases) and unzip it onto the SD card. The folders inside are already in the right place.

| Firmware | Zip | Then |
| --- | --- | --- |
| Stock, StockMix, CrossMix | `bhrikk-<version>-trimui-stock.zip`, to the card's root | Apps > bhrikk |
| NextUI, MinUI | `bhrikk-<version>-nextui-minui.zip`, to the card's root | Tools > bhrikk |
| KNULLI | `bhrikk-<version>-knulli.zip`, into the share that holds `roms` | update gamelists, then Ports > bhrikk |

The first start asks for two presses (A, MENU). If they do not arrive as on a TrimUI, it asks for every button once.
Your settings (`data`), presets, recordings and `log.txt` are in bhrikk's own folder on the card. To update, unzip over it.

## Play

It starts droning. The four knobs on the screen sit where X, Y, A and B sit under your thumb.

| Button | What it does |
| --- | --- |
| X Y A B | Pick a knob. Twice: back to where it started |
| UP DOWN | Turn it. Hold one or more knob buttons and they turn together |
| LEFT RIGHT | The page. With a knob button held: big steps |
| L1 R1 | BASIS, the pitch, down and up the scale |
| L2 | Strike a note for as long as you hold it |
| START | HOLD: the drone on and off |
| SELECT | Scenes: tap a pad to load it, hold it to store. L1 R1: how long the sound takes to get there, up to 64 s |
| F1 | FREEZE: delay and reverb keep what they have, new notes play over it |
| F2 | KEYS: the D-pad and X Y A B play eight notes of the scale |
| MENU | Presets, scale root, recording, audio buffer, resets, quit |

With **R2** held:

| Button | What it does |
| --- | --- |
| UP DOWN | SCAN |
| LEFT RIGHT | SEED |
| Y A | The algorithm before, the next |
| X | Dice: a new SEED and SCAN |
| START | All the dice: the generator, FORM, TIME and CELL too |
| B | Undo (dice, scenes and presets, 16 deep) |
| L1 R1 | An octave down, up |
| MENU | Record to a WAV file, stop |
| F1 | Presets |
| SELECT, L2 | FREEZE and KEYS, for handhelds without F1 and F2 |

## Presets

MENU > PRESETS, or R2 + F1. A preset is one whole sound: the algorithm, every knob, the reverb, modulators, walker, pitch
and scale root. Save as many as you like, each under its own name.

| Button | What it does |
| --- | --- |
| UP DOWN, L1 R1 | Move through the list, by a page |
| A | Load it. On the first row: name the sound you hear and save it |
| X, twice | Save the sound you hear over it |
| Y | Rename |
| SELECT, twice | Delete |

The list stays open while you try them, and START, L2 and F1 still play. R2 + B brings back the sound from before.
Each preset is a small text file in the `presets` folder, so you can back them up, or copy them to another Brick. The
eight scenes are for switching while you play; load a preset and hold a scene pad to put it there.

## The pages

| Page | X | Y | A | B |
| --- | --- | --- | --- | --- |
| GEN | MORPH, the timbre | WARP, cross-modulation | SPAN, detune and spread | FUSE, chorus or drive |
| PROC | MIX | FEED, feedback | FORM, echo to reverb | TIME |
| FIELD | FIELD, low-pass or high-pass | ATTACK | RELEASE | CELL, the frequency shift |
| MOTION | DRIFT | GLIDE | WIDTH | LEVEL |
| VERB | MIX | X, depends on MODE | DECAY | FILTER |
| VERB 2 | MODE | RATE | DEPTH | STRETCH |
| MOD 1 2 3 | TARGET | SHAPE | RATE, two minutes to 20 Hz | DEPTH |
| WALK | RATE | REACH, how far from BASIS | GATE, TIED or a note each step | SCALE |

WARP, SPAN, FUSE, FEED, FIELD, CELL and DEPTH do nothing at their middle and go two ways from there. The odd brick
out in an arch shows where a modulator has the knob right now.

Every algorithm keeps its own GEN, PROC, FIELD and MOTION knobs. VERB, MOD and WALK are shared. A scene stores all of it.

## The algorithms

1 to 22 are described in [FIKH-S's manual](https://github.com/swtdr34mz-afk/FIKH-S/blob/main/docs/MANUAL.md). bhrikk's own:

| # | Name | What it is |
| --- | --- | --- |
| 23 | KILN NOISE | A noise bed. MORPH its colour from brown to blue, WARP left gusts, right the tuned resonances sing, SCAN embers |
| 24 | STRANGE LOOP | Two Lorenz attractors at audio rate, one per side. MORPH chaos to tight orbits, WARP left locks them together, SCAN which axis you hear |
| 25 | SHIFT REGISTER | Two oscillators and eight bits that bend them in steps. SPAN the clock, WARP how far, SCAN locks the pattern |
| 26 | DUST TRAIN | Trains of tiny sine particles. BASIS their speed, MORPH their vowel, SCAN from a tone to dust |
| 27 | UNDERTOW | The bass: a clean sine sub under two FM pairs. MORPH the growl, SCAN the ratio, WARP right the octave below |

## MIDI

A class-compliant USB MIDI device should be picked up when plugged in, if the firmware's kernel exposes it: notes, pitch
bend, CC 1 for MORPH, program change for the algorithm, and CC 20 to 43 for the knobs with FIKH-S's numbers.

### Bluetooth MIDI

A BLE MIDI keyboard or controller can play bhrikk too (not yet tried on real hardware).

1. Turn Bluetooth on in the handheld's settings, and put the controller in pairing mode.
2. MENU > BLUETOOTH MIDI. Pick it from the list and press A.
3. It is remembered, and connects by itself while bhrikk runs. SELECT twice forgets it.

Notes, pitch bend, program change and control changes work the same as over USB. bhrikk connects to the controller;
it does not show up as a MIDI device to a phone or computer.

## Build

    ./build.sh run      for this computer, in a window (needs SDL2: brew install sdl2)
    ./build.sh brick    for the handheld, with zig (brew install zig, or pip3 install ziglang)
    ./build.sh package  the same, and the three zips in dist/
    ./build.sh test     renders every algorithm, a torture test, and a test that presses the buttons
    ./build.sh shots    every screen as a picture, in build/shots/

On a computer the arrows are the D-pad, I J K L are X Y B A, Q E are L1 R1, Space L2, left Shift R2, Enter START,
Tab SELECT, Esc MENU, F G are F1 F2.

`dsp/` is the sound core, `src/engine.c` the modulators, walker and recorder, `src/app.c` the instrument and its screen,
`src/presets.c` the preset files, `src/main.c` the handheld. SDL2 is looked up at run time, so the firmware's own is used
and nothing is bundled.

## Releases

[release-please](https://github.com/googleapis/release-please) makes them from the commit messages, which follow
[Conventional Commits](https://www.conventionalcommits.org): `feat: ...` for something new, `fix: ...` for a repair,
`docs:`, `ci:`, `chore:` and the like for what needs no release.

Every push to `main` is built and tested, then a pull request with the next version and its changelog is opened or
updated. Merging it makes the tag and the release, with the three zips attached. The version lives in `version.txt`; do
not change it by hand.

## Credits and licence

MPL-2.0, as FIKH-S is (LICENSE). The sound core: swtdr34mz. `dsp/fastmath.h`: Charles Vestal (fm1-base, MPL-2.0).
The pink noise filter in KILN NOISE uses Paul Kellet's published coefficients. SHIFT REGISTER follows Rob Hordijk's rungler idea.
Type: Bricolage Grotesque (SIL OFL 1.1), drawn with stb_truetype (public domain).
