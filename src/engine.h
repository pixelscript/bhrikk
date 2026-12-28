/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: everything between the screen and the sound core. The screen thread posts commands; the audio thread plays them,
 * runs the three modulators and the walker, and hands back the scope, the meters and the recording. */
#pragma once
#include <stdint.h>
#include "../dsp/fikh_core.h"

/* every knob: the sound core's own (P_*), then the modulators and the walker. All 0..127 */
enum {
    K_M1 = FK_NP,                                   /* SHAPE RATE TARGET DEPTH, three times */
    K_WALK = K_M1 + 12,                             /* RATE REACH GATE SCALE */
    NK = K_WALK + 4
};
enum { M_SHAPE, M_RATE, M_DEST, M_DEPTH };
enum { W_RATE, W_REACH, W_GATE, W_SCALE };
#define NSHAPE 8
#define NDEST 17
#define NSCALE 11
extern const char *const SHAPE_NAME[NSHAPE], *const DEST_NAME[NDEST], *const SCALE_NAME[NSCALE];
extern const int8_t DEST_PARAM[NDEST];              /* the core's parameter, -1 none, -2 BASIS */

int knob_steps(int k);                              /* how many choices a switch-like knob has, 0 for a continuous one */
int knob_choice(int k, float v);
float knob_of_choice(int k, int i);
int knob_bip(int k);
const char *knob_name(int k);
const char *knob_text(int k, float v, char *t);     /* t: at least 32 bytes */

int scale_step(int scale, int root, int note, int dir);   /* the next note of the scale up or down */
int scale_degree(int scale, int root, int base, int deg); /* deg steps above the scale note nearest to base */

/* the screen thread */
void eng_init(float rate);
void eng_knobs(const float k[NK]);                  /* all knobs (cheap: call it whenever one moved) */
void eng_algo(int a);
void eng_basis(int note, int strike);               /* move the drone's pitch; strike: as a new note */
void eng_root(int root);
void eng_hold(int on);
void eng_freeze(int on);
void eng_note(int note, int vel, int on);
void eng_bend(float semis);
void eng_lean(int p, float amount);                 /* an analogue stick leaning on a parameter, -1..1 */
void eng_panic(void);
void eng_render(float *lr, int frames);             /* audio thread, interleaved stereo */

/* for the screen */
#define SCOPE_N 8192u
extern float scope_l[SCOPE_N], scope_r[SCOPE_N];
extern volatile uint32_t scope_w;
float eng_cpu(void);                                /* 0..1 of the time there is */
float eng_live(int k);                              /* where a core knob really is, 0..127 */
float eng_mod_value(int m);                         /* a modulator, -1..1 */
int eng_note_now(void);

/* the recorder: 16 bit stereo WAV, written by its own thread */
int rec_start(const char *path);
void rec_stop(void);
int rec_on(void);
float rec_seconds(void);
int rec_dropped(void);
