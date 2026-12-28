/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: a small software canvas, 1024 x 768, antialiased. Drawn on the CPU so it looks the same on every firmware (and in a
 * test without a screen); SDL only puts the finished picture up. */
#pragma once
#include <stdint.h>
#define GW 1024
#define GH 768
typedef uint32_t col;                               /* 0xFFRRGGBB */
extern uint32_t *gfx;                               /* GW x GH */

enum { F_HUGE, F_TITLE, F_VALUE, F_LABEL, F_BODY, F_SMALL, NFONT };
void gfx_init(void);
col mixc(col a, col b, float t);
void clear(col c);
void rect(float x, float y, float w, float h, col c, float a);          /* antialiased edges */
void rrect(float x, float y, float w, float h, float r, col c, float a);
void disc(float x, float y, float r, col c, float a);
void ring(float x, float y, float r, float w, col c, float a);
void line(float x0, float y0, float x1, float y1, float w, col c, float a);
void tri(float x, float y, float s, int dir, col c, float a);           /* 0 left, 1 right, 2 up, 3 down */
float text_w(int f, const char *s);
void text(int f, float x, float base, const char *s, col c, float a);
void ctext(int f, float cx, float base, const char *s, col c, float a);
void rtext(int f, float rx, float base, const char *s, col c, float a);
/* the knob: an arch of ARCH_N bricks over 270 degrees */
#define ARCH_N 21
#define ARCH_R 86
void arch(int cx, int cy, const col c[ARCH_N]);
int gfx_save(const char *path);                     /* a BMP */
