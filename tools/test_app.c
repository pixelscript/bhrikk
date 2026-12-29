/* SPDX-License-Identifier: MPL-2.0
 * bhrikk: presses the buttons and listens. test_app scratch_dir */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../src/app.h"
#include "../src/btmidi.h"
#include "../src/gfx.h"
#include "../src/presets.h"
static float T, rms, pk, step;
static int fails, bad;
static void run(float s)
{
    static float b[2 * 735];
    static float last;
    double e = 0;
    int i, k, n = (int)(s * 60 + 0.5f);
    pk = step = 0;
    for (i = 0; i < n; i++) {
        T += 1.0f / 60;
        app_tick(T);
        eng_render(b, 735);
        for (k = 0; k < 1470; k++) {
            if (!isfinite(b[k])) bad++;
            e += b[k] * b[k];
            pk = fmaxf(pk, fabsf(b[k]));
            if (!(k & 1)) { step = fmaxf(step, fabsf(b[k] - last)); last = b[k]; }
        }
    }
    rms = n ? (float)sqrt(e / (1470.0 * n)) : 0;
}
static void dn(int b) { app_button(b, 1, T); run(0.05f); }
static void up(int b) { app_button(b, 0, T); run(0.05f); }
static void tap(int b) { dn(b); up(b); }
#define OK(c, ...) do { int o_ = (c); printf("%s  ", o_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); puts(""); fails += !o_; } while (0)
static const int P[8] = {B_LEFT, B_DOWN, B_UP, B_RIGHT, B_Y, B_B, B_X, B_A};
static long state(const char *d, char *o)
{
    char p[300]; FILE *f; long n;
    snprintf(p, sizeof p, "%s/state.txt", d);
    f = fopen(p, "r"); if (!f) return 0;
    n = (long)fread(o, 1, 60000, f); o[n] = 0; fclose(f); return n;
}
static int got[16][3], ngot;
static void take(void *u, int st, int d1, int d2) { (void)u; if (ngot < 16) { got[ngot][0] = st; got[ngot][1] = d1; got[ngot][2] = d2; ngot++; } }
static void packets(void)
{
    int run_st = 0;
    static const uint8_t one[] = {0x80, 0x81, 0x90, 60, 100}, many[] = {0x80, 0x81, 0x90, 60, 100, 64, 90, 0x82, 67, 80, 0x83, 0x80, 60, 0},
        prog[] = {0x80, 0x81, 0xC0, 5, 0x82, 0xE0, 0, 64}, clock[] = {0x80, 0x81, 0xB0, 1, 0x82, 0xF8, 77},
        sx1[] = {0x80, 0x81, 0xF0, 1, 2, 3}, sx2[] = {0x80, 4, 5, 0x82, 0xF7, 0x83, 0x90, 61, 1}, junk[] = {0x10, 0x90, 60, 100};
    ngot = 0; bt_parse(one, sizeof one, &run_st, take, NULL);
    OK(ngot == 1 && got[0][0] == 0x90 && got[0][1] == 60 && got[0][2] == 100, "BLE packet: one note");
    ngot = 0; bt_parse(many, sizeof many, &run_st, take, NULL);
    OK(ngot == 4 && got[1][1] == 64 && got[2][1] == 67 && got[3][0] == 0x80, "BLE packet: running status and new timestamps (%d)", ngot);
    ngot = 0; bt_parse(prog, sizeof prog, &run_st, take, NULL);
    OK(ngot == 2 && got[0][0] == 0xC0 && got[0][1] == 5 && got[1][0] == 0xE0 && got[1][2] == 64, "BLE packet: program and bend");
    ngot = 0; bt_parse(clock, sizeof clock, &run_st, take, NULL);
    OK(ngot == 1 && got[0][1] == 1 && got[0][2] == 77, "BLE packet: a clock in the middle of a message");
    ngot = 0; run_st = 0; bt_parse(sx1, sizeof sx1, &run_st, take, NULL); bt_parse(sx2, sizeof sx2, &run_st, take, NULL);
    OK(ngot == 1 && got[0][1] == 61, "BLE packet: sysex is skipped, also across packets (%d)", ngot);
    ngot = 0; bt_parse(junk, sizeof junk, &run_st, take, NULL); bt_parse(one, 0, &run_st, take, NULL); bt_parse(one, 3, &run_st, take, NULL);
    OK(ngot == 0, "BLE packet: broken ones give nothing");
}
int main(int c, char **v)
{
    static char a[60001], b[60001], p[600];
    const char *d = c > 1 ? v[1] : "/tmp/bhrikk-test";
    char pd[400];
    int i, n;
    float x, y;
    mkdir(d, 0755);
    packets();
    snprintf(pd, sizeof pd, "%s/presets", d); mkdir(pd, 0755);
    pre_init(pd); while (pre_scan()) if (pre_delete(0)) return 2;
    snprintf(p, sizeof p, "%s/state.txt", d); remove(p);
    gfx_init(); eng_init(44100); app_init(d, d, pd);
    run(5); OK(rms > 0.01f, "the first start drones by itself: rms %.3f", rms);
    tap(B_START); run(40); OK(rms < 0.2f && pk < 1, "released, tail so far peak %.3f", pk);
    for (i = 0; i < 20; i++) tap(B_L1);
    tap(B_START); run(4); OK(rms > 0.01f, "HOLD on again: rms %.3f", rms);
    n = eng_note_now(); tap(B_R1); OK(eng_note_now() > n, "R1 steps BASIS up: %d to %d", n, eng_note_now());
    dn(B_R2); tap(B_R1); up(B_R2); OK(eng_note_now() > n + 11, "R2 + R1 an octave: %d", eng_note_now());
    x = eng_live(P_MORPH); dn(B_DOWN); run(1.0f); up(B_DOWN); run(0.3f); OK(eng_live(P_MORPH) != x, "holding DOWN runs the picked knob");
    dn(B_B); dn(B_Y); x = eng_live(P_FUSE); y = eng_live(P_WARP); dn(B_UP); run(1); up(B_UP); up(B_Y); up(B_B); run(0.3f);
    OK(eng_live(P_FUSE) > x + 5 && eng_live(P_WARP) > y + 5, "two knobs held turn together (%.0f, %.0f)", eng_live(P_FUSE) - x, eng_live(P_WARP) - y);
    tap(B_B); tap(B_B); run(0.5f); OK(fabsf(eng_live(P_FUSE) - 40) < 2, "twice: FUSE back at its start (%.1f)", eng_live(P_FUSE));
    dn(B_R2); tap(B_X); tap(B_START); tap(B_B); tap(B_B); up(B_R2); run(0.5f); OK(fabsf(eng_live(P_FUSE) - 40) < 2, "dice thrown twice and undone twice");
    /* KEYS with HOLD off: silence between, a note while held */
    tap(B_START); tap(B_F2); run(1); dn(B_X); run(1); n = eng_note_now(); up(B_X); OK(n > 0, "KEYS: X sounds note %d", n);
    run(0.1f); OK(eng_note_now() < 0, "and lets go"); tap(B_F2); tap(B_START);
    /* the scenes, at once and gliding, looking for clicks */
    tap(B_SELECT); for (i = 0; i < 8; i++) tap(B_L1);
    for (i = 0; i < 8; i++) { tap(P[i]); run(0.5f); x = step; run(7.5f); OK(rms > 0.01f && pk < 0.99f && !bad, "scene %d: rms %5.1f dB, peak %.2f, note %d (step %.2f while changing, %.2f after)", i + 1, 20 * log10f(rms), pk, eng_note_now(), x, step); }
    tap(P[1]); run(6); tap(P[2]); run(2); OK(eng_note_now() == 38, "after the walking bass LONG NAVE is on its own note (%d)", eng_note_now());
    for (i = 0; i < 2; i++) tap(B_R1);
    dn(P[7]); run(1); up(P[7]); run(0.5f); OK(eng_note_now() == 38, "holding a pad stores and does not load");
    tap(P[0]); run(1); tap(P[7]); run(3); OK(eng_note_now() == 38, "and it comes back (%d)", eng_note_now());
    tap(B_SELECT);
    /* FREEZE: it keeps sounding with the VCA shut */
    tap(B_F1); tap(B_START); run(30); OK(rms > 0.003f, "frozen and released for 30 s: rms %.4f", rms); tap(B_F1); tap(B_START);
    /* saved and loaded: the same */
    app_save(1); state(d, a); app_init(d, d, pd); app_save(1); state(d, b); OK(strlen(a) > 5000 && !strcmp(a, b), "the state survives a restart (%zu bytes)", strlen(a));
    { FILE *f = fopen(p, "w"); fputs("bhrikk 1\nnow 99 -4 77 5 -1 900\nshared nan 1e9\nalgo 3 xx\nscene 44 1 1 a\nscene 2 -9 4000 \n", f); fclose(f); }
    app_init(d, d, pd); run(2); OK(!bad, "a broken state file does no harm");
    /* presets: save, change everything, load, and the sound is the same to the last digit */
    {
        static char x[60001], y2[60001];
        char q[600];
        int k;
        FILE *f;
        app_midi(0xC0, 22, 0); app_midi(0xB0, 20, 11); app_midi(0xB0, 36, 99); for (i = 0; i < 3; i++) tap(B_R1); run(1);
        app_save(1); state(d, x);
        dn(B_R2); tap(B_F1); up(B_R2); tap(B_A); tap(B_A); pre_scan();
        OK(pre_count() == 1 && !strcmp(pre_name(0), "KILN NOISE 1") && pre_algo(0) == 22, "saved under a name of its own: %s", pre_count() ? pre_name(0) : "none");
        app_midi(0xC0, 3, 0); app_midi(0xB0, 24, 1); app_midi(0xB0, 30, 90); tap(B_B); for (i = 0; i < 5; i++) tap(B_L1);
        tap(B_MENU); tap(B_DOWN); tap(B_RIGHT); tap(B_RIGHT); tap(B_UP); tap(B_A); OK(app_presets_row() == 1, "the menu opens the list where it was");
        tap(B_A); run(0.5f); app_save(1); state(d, y2);
        { char *a1 = strstr(x, "algo 22"), *b1 = strstr(y2, "algo 22"), *a2 = strstr(x, "shared"), *b2 = strstr(y2, "shared");
          OK(!strncmp(a1, b1, strcspn(a1, "\n")) && !strncmp(a2, b2, strcspn(a2, "\n")) && !strncmp(strstr(x, "now"), strstr(y2, "now"), 9), "loaded: algorithm, knobs, pitch and root are back"); }
        tap(B_B); dn(B_R2); tap(B_B); up(B_R2); run(0.3f); app_save(1); state(d, y2); OK(!strncmp(strstr(y2, "now"), "now 3 ", 6), "and loading can be undone");
        /* rename: clear, then C, A, B; then the name that is taken */
        dn(B_R2); tap(B_F1); up(B_R2); tap(B_Y); tap(B_X); for (i = 0; i < 3; i++) tap(B_DOWN); tap(B_RIGHT); tap(B_DOWN); tap(B_RIGHT); tap(B_DOWN); tap(B_DOWN); tap(B_RIGHT); tap(B_A);
        pre_scan(); OK(pre_count() == 1 && !strcmp(pre_name(0), "CAB"), "renamed letter by letter: %s", pre_name(0));
        tap(B_UP); tap(B_A); tap(B_X); for (i = 0; i < 3; i++) tap(B_DOWN); tap(B_RIGHT); tap(B_DOWN); tap(B_RIGHT); tap(B_DOWN); tap(B_DOWN); tap(B_A);
        pre_scan(); OK(pre_count() == 1 && pre_algo(0) == 22, "a taken name is refused, the old one is safe"); 
        tap(B_X); tap(B_A); OK(pre_scan() == 1, "an empty name is refused"); tap(B_B);
        tap(B_DOWN); tap(B_X); OK(pre_scan() == 1 && pre_algo(0) == 22, "X once only asks"); tap(B_X); pre_scan(); OK(pre_algo(0) == 3, "X twice saves over it");
        tap(B_SELECT); tap(B_DOWN); tap(B_DOWN); tap(B_SELECT); OK(pre_scan() == 1, "moving away cancels a delete"); tap(B_SELECT); OK(pre_scan() == 0, "SELECT twice deletes");
        /* files from elsewhere */
        snprintf(q, sizeof q, "%s/._x.bhrikk", pd); f = fopen(q, "w"); fclose(f);
        snprintf(q, sizeof q, "%s/a.bhrikk", pd); f = fopen(q, "wb"); for (k = 0; k < 50000; k++) fputc(rand(), f); fclose(f);
        snprintf(q, sizeof q, "%s/b half.bhrikk", pd); f = fopen(q, "w"); fputs("bhrikk preset 1\r\nalgo 27 UNDERTOW\r\nbasis 999\r\ngen 1 nan 3 -5 1e30 7\r\nverb\r\n", f); fclose(f);
        tap(B_B); dn(B_R2); tap(B_F1); up(B_R2); pre_scan(); OK(pre_count() == 2, "hidden files are left out");
        dn(B_DOWN); run(2); up(B_DOWN); for (k = 0; k < 2; k++) { while (app_presets_row() != k + 1) tap(B_DOWN); tap(B_A); app_draw(T); run(1); }
        app_save(1); state(d, y2); OK(!bad && !strncmp(strstr(y2, "now"), "now 26 ", 7), "noise is refused, half a preset loads with defaults");
        tap(B_B); while (pre_scan()) pre_delete(0);
    }
    /* the recorder */
    snprintf(p, sizeof p, "%s/rec.wav", d); rec_start(p); 
    for (i = 0; i < 20; i++) { run(0.25f); { extern int usleep(unsigned); usleep(30000); } }
    rec_stop(); { struct stat s; unsigned h[11]; FILE *f = fopen(p, "rb"); stat(p, &s); n = (int)fread(h, 4, 11, f); fclose(f); OK(n == 11 && h[10] == (unsigned)s.st_size - 44 && h[10] == 5 * 44100 * 4 && !rec_dropped(), "a five second WAV of the right length (%ld bytes)", (long)s.st_size); }
    /* a monkey */
    srand(3); for (i = 0; i < 6000; i++) { int k = rand() % NBTN; if (k == B_MENU || (k == B_A && rand() % 3)) continue; app_button(k, rand() & 1, T); run(0.034f); if (i % 7 == 0) app_draw(T); }
    OK(!bad, "6000 random presses: no NaN (%d presets left behind)", pre_scan());
    printf("%d failed\n", fails); return fails != 0;
}
