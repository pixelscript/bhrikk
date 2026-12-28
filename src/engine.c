/* SPDX-License-Identifier: MPL-2.0 */
#include "engine.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "memmap.h"

const char *const SHAPE_NAME[NSHAPE] = {"SINE", "TRI", "RISE", "FALL", "DRIFT", "STEP", "ENV", "STRIKE"};
const char *const DEST_NAME[NDEST] = {"NONE", "BASIS", "WARP", "SPAN", "MORPH", "FUSE", "SCAN", "MIX", "FEED", "FORM",
                                      "TIME", "FIELD", "CELL", "WIDTH", "LEVEL", "V MIX", "V X"};
const int8_t DEST_PARAM[NDEST] = {-1, -2, P_WARP, P_SPAN, P_MORPH, P_FUSE, P_SCAN, P_MIX, P_FEED, P_FORM,
                                  P_TIME, P_FIELD, P_CELL, P_WIDTH, P_LEVEL, P_VMIX, P_VX};
const char *const SCALE_NAME[NSCALE] = {"CHROM", "MINOR", "MAJOR", "DORIAN", "PHRYG", "PENTA", "HIRAJ", "WHOLE", "HARM", "FIFTHS", "OCTAVE"};
static const uint16_t SCALE_BITS[NSCALE] = {0xFFF, 0x5AD, 0xAB5, 0x6AD, 0x5AB, 0x4A9, 0x18D, 0x555, 0x9AD, 0x081, 0x001};

/* ------------------------------------------------------------------ knobs --- */
int knob_steps(int k)
{
    if (k == P_VMODE)
        return 5;
    if (k >= K_M1 && k < K_WALK)
        return (k - K_M1) % 4 == M_SHAPE ? NSHAPE : (k - K_M1) % 4 == M_DEST ? NDEST : 0;
    return k == K_WALK + W_SCALE ? NSCALE : 0;
}
int knob_choice(int k, float v)
{
    int n = knob_steps(k), i = (int)(v * (float)n / 128.0f);
    return i < 0 ? 0 : i >= n ? n - 1 : i;
}
float knob_of_choice(int k, int i)
{
    int n = knob_steps(k);
    i = i < 0 ? 0 : i >= n ? n - 1 : i;
    return ((float)i + 0.5f) * 128.0f / (float)n;
}
int knob_bip(int k) { return k < FK_NP ? FK_PARAMS[k].bip : k < K_WALK && (k - K_M1) % 4 == M_DEPTH; }
const char *knob_name(int k)
{
    static const char *const M[4] = {"SHAPE", "RATE", "TARGET", "DEPTH"}, *const W[4] = {"RATE", "REACH", "GATE", "SCALE"};
    return k < FK_NP ? FK_PARAMS[k].name : k < K_WALK ? M[(k - K_M1) % 4] : W[k - K_WALK];
}
static float mod_hz(float v) { return 0.008f * exp2f(v / 127.0f * 11.3f); }                 /* two minutes to 20 Hz */
static float walk_secs(float v) { return v < 1.0f ? 0.0f : 32.0f * exp2f(-(v - 1.0f) / 126.0f * 8.6f); }   /* off, 32 s to 80 ms */
static int walk_reach(float v) { return 1 + (int)(v * 23.99f / 127.0f); }
static float walk_gate(float v) { return v < 4.0f ? 0.0f : 0.04f + 0.94f * v / 127.0f; }

static void secs_text(char *t, float s)
{
    if (s < 1.0f)
        sprintf(t, "%dMS", (int)(s * 1000.0f + 0.5f));
    else
        sprintf(t, s < 10.0f ? "%.1fS" : "%.0fS", (double)s);
}
const char *knob_text(int k, float v, char *t)
{
    if (k == P_VMODE)
        return FK_VMODE_NAME[fk_vmode_of((int)v)];
    if (k < FK_NP)
        return fk_value_text(k, v, t);
    if (k < K_WALK)
        switch ((k - K_M1) % 4) {
        case M_SHAPE: return SHAPE_NAME[knob_choice(k, v)];
        case M_DEST: return DEST_NAME[knob_choice(k, v)];
        case M_RATE:
            if (mod_hz(v) < 1.0f)
                secs_text(t, 1.0f / mod_hz(v));
            else
                sprintf(t, "%.1fHZ", (double)mod_hz(v));
            return t;
        default: sprintf(t, "%+d", (int)lroundf((v - 64.0f) * 100.0f / 63.0f)); return v > 63.5f && v < 64.5f ? "0" : t;
        }
    switch (k - K_WALK) {
    case W_RATE:
        if (walk_secs(v) <= 0.0f)
            return "OFF";
        secs_text(t, walk_secs(v));
        return t;
    case W_REACH: sprintf(t, "%d", walk_reach(v)); return t;
    case W_GATE:
        if (walk_gate(v) <= 0.0f)
            return "TIED";
        sprintf(t, "%d", (int)(walk_gate(v) * 100.0f + 0.5f));
        return t;
    default: return SCALE_NAME[knob_choice(k, v)];
    }
}

/* ----------------------------------------------------------------- scales --- */
static int in_scale(int scale, int root, int note) { return SCALE_BITS[scale] >> (((note - root) % 12 + 12) % 12) & 1; }
int scale_step(int scale, int root, int note, int dir)
{
    int i, n = note;
    for (i = 0; i < 12; i++) {
        n += dir;
        if (in_scale(scale, root, n))
            break;
    }
    return n < 12 || n > 108 ? note : n;
}
int scale_degree(int scale, int root, int base, int deg)
{
    int n = base, i;
    while (!in_scale(scale, root, n))
        n--;
    for (i = 0; i < (deg < 0 ? -deg : deg); i++) {
        int m = scale_step(scale, root, n, deg < 0 ? -1 : 1);
        if (m == n)
            break;
        n = m;
    }
    return n;
}

/* --------------------------------------------------- the command queue --- */
enum { C_ALGO, C_BASIS, C_STRIKE, C_ROOT, C_HOLD, C_FREEZE, C_ON, C_OFF, C_BEND, C_LEAN, C_PANIC };
typedef struct { int op, a; float f; } cmd;
#define NQ 256u
static cmd q[NQ];
static uint32_t q_w, q_r;                           /* one writer (the screen thread), one reader (audio) */
static void post(int op, int a, float f)
{
    uint32_t w = q_w;
    if (w - __atomic_load_n(&q_r, __ATOMIC_ACQUIRE) >= NQ)
        return;
    q[w % NQ] = (cmd){op, a, f};
    __atomic_store_n(&q_w, w + 1u, __ATOMIC_RELEASE);
}
/* the knobs go over as a whole, through a pair of buffers and a sequence number */
static float kb[NK];
static uint32_t kb_seq;
void eng_knobs(const float k[NK])
{
    int i;
    __atomic_add_fetch(&kb_seq, 1u, __ATOMIC_ACQ_REL);          /* odd: being written */
    for (i = 0; i < NK; i++)
        __atomic_store_n((uint32_t *)(void *)&kb[i], ((union { float f; uint32_t u; }){k[i]}).u, __ATOMIC_RELAXED);
    __atomic_add_fetch(&kb_seq, 1u, __ATOMIC_ACQ_REL);
}
void eng_algo(int a) { post(C_ALGO, a, 0.0f); }
void eng_basis(int note, int strike) { post(strike ? C_STRIKE : C_BASIS, note, 0.0f); }
void eng_root(int root) { post(C_ROOT, root, 0.0f); }
void eng_hold(int on) { post(C_HOLD, on, 0.0f); }
void eng_freeze(int on) { post(C_FREEZE, on, 0.0f); }
void eng_note(int note, int vel, int on) { post(on ? C_ON : C_OFF, note, (float)vel); }
void eng_bend(float s) { post(C_BEND, 0, s); }
void eng_lean(int p, float a) { post(C_LEAN, p, a); }
void eng_panic(void) { post(C_PANIC, 0, 0.0f); }

/* ----------------------------------------------------------- the audio side --- */
static struct {
    float rate, k[NK], lean[FK_NP], bend;
    uint32_t seq, rnd;
    int basis, root;
    struct { float ph, a, b, out, trig; } m[3];
    int wdeg, wnote;                                /* the walker: its step from BASIS, the note it holds (-1 none) */
    float wt, woff;
} A;
float scope_l[SCOPE_N], scope_r[SCOPE_N];
volatile uint32_t scope_w;
static float cpu_s;

static float rnd01(void)
{
    A.rnd ^= A.rnd << 13;
    A.rnd ^= A.rnd >> 17;
    A.rnd ^= A.rnd << 5;
    return (float)(A.rnd >> 8) / 16777216.0f;
}
static void struck(void)
{
    int i;
    for (i = 0; i < 3; i++)
        A.m[i].trig = 1.0f;
}

void eng_init(float rate)
{
    memset(&A, 0, sizeof A);
    A.rate = rate;
    A.rnd = 0x1234567u;
    A.basis = 36;
    A.wnote = -1;
    fk_init(mem_map());
}

static void run_cmds(void)
{
    uint32_t r = q_r, w = __atomic_load_n(&q_w, __ATOMIC_ACQUIRE);
    for (; r != w; r++) {
        cmd c = q[r % NQ];
        switch (c.op) {
        case C_ALGO: fk_algo(c.a); break;
        case C_BASIS:
        case C_STRIKE:
            A.basis = c.a;
            A.wdeg = 0;
            if (A.wnote >= 0) {                     /* the walker lets go, or its note would come back */
                fk_note_off(A.wnote);
                A.wnote = -1;
            }
            fk_basis(c.a);
            if (c.op == C_STRIKE) {
                fk_note_on(c.a, 110);
                fk_note_off(c.a);
                struck();
            }
            break;
        case C_ROOT: A.root = c.a; break;
        case C_HOLD:
            if (c.a && fk_note() < 0) {
                fk_basis(A.basis);
                struck();
            }
            fk_hold(c.a);
            break;
        case C_FREEZE: fk_freeze(c.a); break;
        case C_ON: fk_note_on(c.a, (int)c.f); struck(); break;
        case C_OFF: fk_note_off(c.a); break;
        case C_BEND: A.bend = c.f; break;
        case C_LEAN: A.lean[c.a] = c.f; break;
        default: fk_panic(); A.wnote = -1; break;
        }
    }
    __atomic_store_n(&q_r, r, __ATOMIC_RELEASE);
}

static void take_knobs(void)
{
    uint32_t s = __atomic_load_n(&kb_seq, __ATOMIC_ACQUIRE);
    float t[NK];
    int i;
    if (s == A.seq || (s & 1u))
        return;
    for (i = 0; i < NK; i++)
        t[i] = ((union { uint32_t u; float f; }){__atomic_load_n((uint32_t *)(void *)&kb[i], __ATOMIC_RELAXED)}).f;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&kb_seq, __ATOMIC_RELAXED) != s)        /* it moved on while we read: next block */
        return;
    A.seq = s;
    memcpy(A.k, t, sizeof t);
    fk_params(A.k);
}

static void modulators(int n)
{
    float add[FK_NP], semis = 0.0f;
    int i, p;
    memcpy(add, A.lean, sizeof add);
    for (i = 0; i < 3; i++) {
        const float *k = A.k + K_M1 + 4 * i;
        int sh = knob_choice(K_M1 + M_SHAPE, k[M_SHAPE]), dst = DEST_PARAM[knob_choice(K_M1 + M_DEST, k[M_DEST])];
        float hz = mod_hz(k[M_RATE]), dep = (k[M_DEPTH] - 64.0f) / 63.0f, ph, v;
        if (dep > -0.01f && dep < 0.01f)
            dep = 0.0f;
        A.m[i].ph += hz * (float)n / A.rate;
        if (A.m[i].ph >= 1.0f) {
            A.m[i].ph -= floorf(A.m[i].ph);
            A.m[i].a = A.m[i].b;
            A.m[i].b = rnd01() * 2.0f - 1.0f;
        }
        ph = A.m[i].ph;
        A.m[i].trig *= expf(-(float)n / A.rate * hz * 4.0f);
        switch (sh) {
        case 0: v = sinf(ph * 6.2831853f); break;
        case 1: v = ph < 0.25f ? 4.0f * ph : ph < 0.75f ? 2.0f - 4.0f * ph : 4.0f * ph - 4.0f; break;
        case 2: v = 2.0f * ph - 1.0f; break;
        case 3: v = 1.0f - 2.0f * ph; break;
        case 4: v = A.m[i].a + (A.m[i].b - A.m[i].a) * (0.5f - 0.5f * cosf(ph * 3.1415927f)); break;
        case 5: v = A.m[i].a; break;
        case 6: v = fk_env(); break;
        default: v = A.m[i].trig; break;
        }
        A.m[i].out += (v - A.m[i].out) * (1.0f - expf(-(float)n / (0.004f * A.rate)));     /* the jumps, rounded */
        if (dst == -2)
            semis += A.m[i].out * dep * dep * (dep < 0.0f ? -12.0f : 12.0f);     /* fine around the centre */
        else if (dst >= 0)
            add[dst] += A.m[i].out * dep * (FK_PARAMS[dst].bip || sh >= 6 ? 1.0f : 0.5f);
    }
    for (p = 0; p < FK_NP; p++)
        fk_mod(p, add[p]);
    fk_bend(A.bend + semis);
}

static void walker(int n)
{
    float T = walk_secs(A.k[K_WALK + W_RATE]), g = walk_gate(A.k[K_WALK + W_GATE]), dt = (float)n / A.rate;
    int half = walk_reach(A.k[K_WALK + W_REACH]), sc = knob_choice(K_WALK + W_SCALE, A.k[K_WALK + W_SCALE]), note, d;
    if (A.wnote >= 0 && (A.woff -= dt) <= 0.0f) {
        fk_note_off(A.wnote);
        A.wnote = -1;
    }
    if (T <= 0.0f) {
        if (A.wdeg || A.wnote >= 0) {               /* switched off: home again */
            if (A.wnote >= 0)
                fk_note_off(A.wnote);
            A.wnote = -1;
            A.wdeg = 0;
            fk_basis(A.basis);
        }
        A.wt = 0.0f;
        return;
    }
    A.wt += dt;
    if (A.wt < T)
        return;
    A.wt = A.wt > 2.0f * T ? 0.0f : A.wt - T;
    /* mostly small steps, sometimes home, never past the reach */
    if (rnd01() < 0.16f) {
        A.wdeg = 0;
    } else {
        d = 1 + (int)(rnd01() * rnd01() * (float)(half + 1));
        A.wdeg += rnd01() < 0.5f + 0.35f * (float)A.wdeg / (float)half ? -d : d;
        A.wdeg = A.wdeg > half ? half : A.wdeg < -half / 2 ? -half / 2 : A.wdeg;
    }
    note = scale_degree(sc, A.root, A.basis, A.wdeg);
    if (g <= 0.0f) {
        fk_basis(note);
        return;
    }
    if (A.wnote >= 0)
        fk_note_off(A.wnote);
    fk_note_on(note, 70 + (int)(rnd01() * 57.0f));
    struck();
    A.wnote = note;
    A.woff = T * g;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec;
}
static void rec_push(const float *lr, int n);

void eng_render(float *lr, int frames)
{
    double t0 = now();
    int done = 0, i;
#if defined(__aarch64__)
    {   /* flush denormals: this thread only */
        uint64_t f;
        __asm__ volatile("mrs %0, fpcr" : "=r"(f));
        f |= 1u << 24;
        __asm__ volatile("msr fpcr, %0" : : "r"(f));
    }
#endif
    run_cmds();
    take_knobs();
    while (done < frames) {
        float l[128], r[128];
        int n = frames - done < 128 ? frames - done : 128;
        uint32_t w = scope_w;
        modulators(n);
        walker(n);
        fk_render(l, r, n);
        for (i = 0; i < n; i++) {
            lr[2 * (done + i)] = scope_l[(w + (uint32_t)i) % SCOPE_N] = l[i];
            lr[2 * (done + i) + 1] = scope_r[(w + (uint32_t)i) % SCOPE_N] = r[i];
        }
        scope_w = w + (uint32_t)n;
        done += n;
    }
    rec_push(lr, frames);
    {
        float c = (float)((now() - t0) * (double)A.rate / (double)frames);
        cpu_s += (c - cpu_s) * (c > cpu_s ? 0.2f : 0.02f);
    }
}
float eng_cpu(void) { return cpu_s; }
float eng_live(int k)
{
    float v = fk_live(k);
    return FK_PARAMS[k].bip ? 64.0f + 63.0f * v : 127.0f * v;
}
float eng_mod_value(int m) { return A.m[m].out; }
int eng_note_now(void) { return fk_note(); }

/* --------------------------------------------------------------- recorder --- */
#define REC_N (1u << 18)                            /* samples: three seconds, for a slow card */
static int16_t rbuf[REC_N];
static uint32_t rb_w, rb_r, r_frames;
static int r_on, r_stop, r_drop;
static FILE *r_f;
static pthread_t r_th;

static void rec_push(const float *lr, int n)
{
    uint32_t w = rb_w, i, m = (uint32_t)n * 2u;
    if (!__atomic_load_n(&r_on, __ATOMIC_ACQUIRE))
        return;
    if (w + m - __atomic_load_n(&rb_r, __ATOMIC_ACQUIRE) > REC_N) {
        r_drop++;
        return;
    }
    for (i = 0; i < m; i++)
        rbuf[(w + i) % REC_N] = (int16_t)(lr[i] * 32000.0f);
    __atomic_store_n(&rb_w, w + m, __ATOMIC_RELEASE);
}
static void wav_head(FILE *f, uint32_t frames)
{
    uint32_t sr = (uint32_t)A.rate, b = frames * 4u, h[11] = {0x46464952u, 36u + b, 0x45564157u, 0x20746D66u, 16u, 0x00020001u, sr, sr * 4u, 0x00100004u, 0x61746164u, b};
    fseek(f, 0, SEEK_SET);
    fwrite(h, 4, 11, f);
}
static void *rec_run(void *u)
{
    uint32_t since = 0;
    (void)u;
    for (;;) {
        int stop = __atomic_load_n(&r_stop, __ATOMIC_ACQUIRE);
        uint32_t w = __atomic_load_n(&rb_w, __ATOMIC_ACQUIRE), r = rb_r, m = w - r;
        if (m >= 16384u || (stop && m)) {
            uint32_t a = r % REC_N, one = m < REC_N - a ? m : REC_N - a;
            if (fwrite(rbuf + a, 2, one, r_f) != one)
                r_drop++;
            __atomic_store_n(&rb_r, r + one, __ATOMIC_RELEASE);
            r_frames += one / 2u;
            since += one;
            if (since > 441000u) {                  /* every five seconds the header, so a flat battery loses little */
                since = 0;
                wav_head(r_f, r_frames);
                fseek(r_f, 0, SEEK_END);
                fflush(r_f);
            }
        } else if (stop) {
            break;
        } else {
            usleep(20000);
        }
    }
    wav_head(r_f, r_frames);
    fclose(r_f);
    return NULL;
}
int rec_start(const char *path)
{
    if (r_on)
        return 0;
    r_f = fopen(path, "wb");
    if (!r_f)
        return -1;
    rb_r = rb_w;
    r_frames = 0;
    r_drop = 0;
    wav_head(r_f, 0);
    r_stop = 0;
    if (pthread_create(&r_th, NULL, rec_run, NULL)) {
        fclose(r_f);
        return -1;
    }
    __atomic_store_n(&r_on, 1, __ATOMIC_RELEASE);
    return 0;
}
void rec_stop(void)
{
    if (!r_on)
        return;
    __atomic_store_n(&r_on, 0, __ATOMIC_RELEASE);
    usleep(30000);                                  /* a block that is still being pushed */
    __atomic_store_n(&r_stop, 1, __ATOMIC_RELEASE);
    pthread_join(r_th, NULL);
}
int rec_on(void) { return r_on; }
float rec_seconds(void) { return (float)r_frames / A.rate; }
int rec_dropped(void) { return r_drop; }
