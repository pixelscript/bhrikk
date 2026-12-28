/* SPDX-License-Identifier: MPL-2.0 */
#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#pragma GCC diagnostic pop
#include "font_data.h"

uint32_t *gfx;

static inline void put(int x, int y, col c, int a)  /* a 0..256 */
{
    uint32_t *p = gfx + y * GW + x, d = *p, rb, g;
    rb = d & 0xFF00FFu;
    g = d & 0x00FF00u;
    rb += (((c & 0xFF00FFu) - rb) * (uint32_t)a) >> 8;
    g += (((c & 0x00FF00u) - g) * (uint32_t)a) >> 8;
    *p = 0xFF000000u | (rb & 0xFF00FFu) | (g & 0x00FF00u);
}
static inline float cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static void box(float x0, float y0, float x1, float y1, int o[4])
{
    o[0] = (int)cl(floorf(x0), 0, GW);
    o[1] = (int)cl(floorf(y0), 0, GH);
    o[2] = (int)cl(ceilf(x1), 0, GW);
    o[3] = (int)cl(ceilf(y1), 0, GH);
}
col mixc(col a, col b, float t)
{
    int k = (int)(cl(t, 0, 1) * 256.0f), i;
    col o = 0xFF000000u;
    for (i = 0; i < 24; i += 8) {
        int p = (int)(a >> i & 255u), q = (int)(b >> i & 255u);
        o |= (uint32_t)(p + ((q - p) * k >> 8)) << i;
    }
    return o;
}
void clear(col c)
{
    int i;
    for (i = 0; i < GW * GH; i++)
        gfx[i] = c;
}
void rect(float x, float y, float w, float h, col c, float a)
{
    int o[4], i, j;
    box(x, y, x + w, y + h, o);
    for (j = o[1]; j < o[3]; j++) {
        float cy = cl(y + h - (float)j, 0, 1) - cl(y - (float)j, 0, 1);
        for (i = o[0]; i < o[2]; i++) {
            float cx;
            if (cy * a >= 1.0f && (float)i >= x && (float)i + 1.0f <= x + w) {     /* the solid middle: just write it */
                gfx[j * GW + i] = c;
                continue;
            }
            cx = cl(x + w - (float)i, 0, 1) - cl(x - (float)i, 0, 1);
            put(i, j, c, (int)(cx * cy * a * 256.0f));
        }
    }
}
void rrect(float x, float y, float w, float h, float r, col c, float a)
{
    int o[4], i, j;
    float mx = x + w * 0.5f, my = y + h * 0.5f, hx = w * 0.5f - r, hy = h * 0.5f - r;
    box(x - 1, y - 1, x + w + 1, y + h + 1, o);
    for (j = o[1]; j < o[3]; j++)
        for (i = o[0]; i < o[2]; i++) {
            float dx = fabsf((float)i + 0.5f - mx) - hx, dy = fabsf((float)j + 0.5f - my) - hy, d;
            if (dx <= 0 && dy <= r - 1) d = -1;
            else if (dy <= 0 && dx <= r - 1) d = -1;
            else d = sqrtf((dx > 0 ? dx * dx : 0) + (dy > 0 ? dy * dy : 0)) - r;
            if (d < 0.5f)
                put(i, j, c, (int)(cl(0.5f - d, 0, 1) * a * 256.0f));
        }
}
void disc(float x, float y, float r, col c, float a) { rrect(x - r, y - r, 2 * r, 2 * r, r, c, a); }
void ring(float x, float y, float r, float w, col c, float a)
{
    int o[4], i, j;
    box(x - r - w, y - r - w, x + r + w, y + r + w, o);
    for (j = o[1]; j < o[3]; j++)
        for (i = o[0]; i < o[2]; i++) {
            float dx = (float)i + 0.5f - x, dy = (float)j + 0.5f - y, d = fabsf(sqrtf(dx * dx + dy * dy) - r) - w * 0.5f;
            if (d < 0.5f)
                put(i, j, c, (int)(cl(0.5f - d, 0, 1) * a * 256.0f));
        }
}
void line(float x0, float y0, float x1, float y1, float w, col c, float a)
{
    int o[4], i, j;
    float dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy, h = w * 0.5f;
    box(fminf(x0, x1) - h - 1, fminf(y0, y1) - h - 1, fmaxf(x0, x1) + h + 1, fmaxf(y0, y1) + h + 1, o);
    for (j = o[1]; j < o[3]; j++)
        for (i = o[0]; i < o[2]; i++) {
            float px = (float)i + 0.5f - x0, py = (float)j + 0.5f - y0, t = l2 > 0 ? cl((px * dx + py * dy) / l2, 0, 1) : 0, d;
            px -= t * dx;
            py -= t * dy;
            d = sqrtf(px * px + py * py) - h;
            if (d < 0.5f)
                put(i, j, c, (int)(cl(0.5f - d, 0, 1) * a * 256.0f));
        }
}
void tri(float x, float y, float s, int dir, col c, float a)
{
    int o[4], i, j;
    box(x - s, y - s, x + s, y + s, o);
    for (j = o[1]; j < o[3]; j++)
        for (i = o[0]; i < o[2]; i++) {
            float px = (float)i + 0.5f - x, py = (float)j + 0.5f - y, u = dir == 0 ? px : dir == 1 ? -px : dir == 2 ? py : -py, v = fabsf(dir < 2 ? py : px);
            float d = fmaxf(u - s * 0.5f, (v - (u + s * 0.7f) * 0.8f) * 0.78f);
            if (d < 0.5f)
                put(i, j, c, (int)(cl(0.5f - d, 0, 1) * a * 256.0f));
        }
}

/* ------------------------------------------------------------------ text --- */
#define AT_W 1024
#define AT_H 1400
static uint8_t atlas[AT_W * AT_H];
static struct { stbtt_packedchar ch[96]; } fnt[NFONT];
static const struct { const unsigned char *d; float px; } FD[NFONT] = {
    {font_display, 150}, {font_display, 66}, {font_display, 42}, {font_display, 30}, {font_text, 32}, {font_text, 25}};

float text_w(int f, const char *s)
{
    float w = 0;
    for (; *s; s++)
        if ((unsigned char)*s >= 32 && (unsigned char)*s < 127)
            w += fnt[f].ch[*s - 32].xadvance;
    return w;
}
void text(int f, float x, float base, const char *s, col c, float a)
{
    int k = (int)(a * 256.0f);
    base = floorf(base + 0.5f);
    for (; *s; s++) {
        const stbtt_packedchar *g;
        int i, j, x0, y0;
        if ((unsigned char)*s < 32 || (unsigned char)*s >= 127)
            continue;
        g = &fnt[f].ch[*s - 32];
        x0 = (int)floorf(x + g->xoff + 0.5f);
        y0 = (int)floorf(base + g->yoff + 0.5f);
        for (j = 0; j < g->y1 - g->y0; j++) {
            if (y0 + j < 0 || y0 + j >= GH)
                continue;
            for (i = 0; i < g->x1 - g->x0; i++) {
                int v = atlas[(g->y0 + j) * AT_W + g->x0 + i];
                if (v && x0 + i >= 0 && x0 + i < GW)
                    put(x0 + i, y0 + j, c, (v + (v >> 7)) * k >> 8);
            }
        }
        x += g->xadvance;
    }
}
void ctext(int f, float cx, float b, const char *s, col c, float a) { text(f, cx - text_w(f, s) * 0.5f, b, s, c, a); }
void rtext(int f, float rx, float b, const char *s, col c, float a) { text(f, rx - text_w(f, s), b, s, c, a); }

/* ------------------------------------------------------------------ arch --- */
#define AS (2 * ARCH_R + 4)
static uint8_t arch_seg[AS][AS], arch_a[AS][AS];
static void arch_make(void)
{
    const int SS = 4;
    const float r0 = ARCH_R - 25.0f, r1 = ARCH_R, A0 = 2.35619449f, SP = 4.71238898f, gap = 2.6f;   /* from lower left, over the top */
    int x, y, i, j;
    for (y = 0; y < AS; y++)
        for (x = 0; x < AS; x++) {
            int cov = 0, seg = 0;
            for (j = 0; j < SS; j++)
                for (i = 0; i < SS; i++) {
                    float px = (float)x + ((float)i + 0.5f) / (float)SS - AS * 0.5f, py = (float)y + ((float)j + 0.5f) / (float)SS - AS * 0.5f;
                    float r = sqrtf(px * px + py * py), t = atan2f(py, px) - A0, u, f;
                    if (r < r0 || r > r1)
                        continue;
                    if (t < 0)
                        t += 6.28318531f;
                    if (t > SP)
                        continue;
                    u = t / SP * ARCH_N;
                    f = (u - floorf(u)) * SP / ARCH_N * r;                     /* the mortar is as wide inside as outside */
                    if (f < gap * 0.5f || SP / ARCH_N * r - f < gap * 0.5f)
                        continue;
                    seg = (int)u;
                    cov++;
                }
            arch_seg[y][x] = (uint8_t)(seg >= ARCH_N ? ARCH_N - 1 : seg);
            arch_a[y][x] = (uint8_t)(cov * 255 / (SS * SS));
        }
}
void arch(int cx, int cy, const col c[ARCH_N])
{
    int x, y;
    for (y = 0; y < AS; y++)
        for (x = 0; x < AS; x++)
            if (arch_a[y][x])
                put(cx - AS / 2 + x, cy - AS / 2 + y, c[arch_seg[y][x]], arch_a[y][x] + 1);
}

void gfx_init(void)
{
    stbtt_pack_context pc;
    int i;
    gfx = calloc(GW * GH, 4);
    stbtt_PackBegin(&pc, atlas, AT_W, AT_H, 0, 1, NULL);
    for (i = 0; i < NFONT; i++)
        if (!stbtt_PackFontRange(&pc, FD[i].d, 0, FD[i].px, 32, 95, fnt[i].ch))
            fprintf(stderr, "font %d does not fit the atlas\n", i);
    stbtt_PackEnd(&pc);
    arch_make();
}

int gfx_save(const char *path)
{
    FILE *f = fopen(path, "wb");
    uint32_t n = GW * GH * 4u, h[13] = {54u + n, 0, 54, 40, GW, (uint32_t)-GH, 0x00200001u, 0, n, 2835, 2835, 0, 0};
    if (!f)
        return -1;
    fwrite("BM", 1, 2, f);
    fwrite(h, 4, 13, f);
    fwrite(gfx, 4, GW * GH, f);
    return fclose(f);
}
