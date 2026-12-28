/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: the instrument as the player sees it: its state, its buttons, its screen. No SDL in here (main.c has that), so
 * the tests can press the buttons and look at the picture. */
#pragma once
#include "engine.h"

#ifndef VERSION                                     /* build.sh passes the one in version.txt */
#define VERSION "dev"
#endif
enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X, B_Y, B_L1, B_R1, B_L2, B_R2, B_SELECT, B_START, B_MENU, B_F1, B_F2, NBTN };
extern const char *const BTN_NAME[NBTN];

void app_init(const char *data_dir, const char *rec_dir, const char *preset_dir);   /* loads the state, sets the engine up */
void app_button(int b, int down, float t);                  /* t: seconds */
void app_tick(float t);
void app_midi(int status, int d1, int d2);
void app_stick(int axis, float v);                          /* 0..3: left x, left y, right x, right y */
void app_draw(float t);
void app_say(const char *s);
void app_save(int now);                                     /* now: at once; otherwise when it has been quiet for a while */
int app_presets_row(void);                                  /* tests: where the preset list stands, 0 is SAVE */
int app_quit(void);
int app_buffer(void);                                       /* the audio buffer the player asked for, in frames */
int app_wants_learn(void);                                  /* once, after RELEARN BUTTONS */
void app_learn_draw(int check, int b, float left);          /* the button learning screen: which one to press */
