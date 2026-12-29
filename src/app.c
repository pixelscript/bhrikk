/* SPDX-License-Identifier: MPL-2.0 */
#include "app.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "gfx.h"
#include "btmidi.h"
#include "presets.h"

const char *const BTN_NAME[NBTN] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y", "L1", "R1", "L2", "R2", "SELECT", "START", "MENU", "F1", "F2"};

/* ------------------------------------------------------------- the state --- */
#define NSHARED (NK - FK_NPA)
#define NSC 8
typedef struct { char name[24]; int algo, basis; float k[NK]; } scene;

static struct {
    int algo, basis, root, buf, stime;
    int hold, freeze;
    float ak[FK_NALGO][FK_NPA], sk[NSHARED];        /* each algorithm keeps its own knobs; reverb, modulators, walker are shared */
    scene sc[NSC];
} S;

enum { O_NONE, O_SCENES, O_MENU, O_HELP, O_PRESETS, O_NAME, O_BT };
static struct {
    char dir[512], rec[512];
    int page, sel, over, menu, sure;                /* over: O_* */
    int keys;
    uint32_t down;                                  /* the buttons held */
    float since[NBTN], rep[NBTN];                   /* pressed at (-1: dealt with), next repeat */
    int turned, last_face;
    float tap_t, t, last_t, stuck;
    int note_of[NBTN];                              /* what a held button plays */
    int slot, stored;                               /* the last scene */
    struct { int on; float t0, len; scene to; float from[NK]; } mo;     /* a scene on its way */
    sound undo[16];
    int nundo;
    int pre, pre_top;                               /* the preset list: 0 is "save", then the presets; the first row shown */
    char name[PRE_NAME + 1];                        /* the name being typed */
    int cur, renames;                               /* where in it; which preset gets it (-1: a new one) */
    int bt, bt_on;                                  /* the Bluetooth list: the row, and whether one was connected */
    float say_t;
    char say[64];
    int dirty, quit, learn;
    float dirty_t;
    uint32_t rnd;
} U;

#define NPAGE 10
static const struct { const char *name; int k[4]; } PAGE[NPAGE] = {      /* X (top), Y (left), A (right), B (bottom) */
    {"GEN", {P_MORPH, P_WARP, P_SPAN, P_FUSE}},
    {"PROC", {P_MIX, P_FEED, P_FORM, P_TIME}},
    {"FIELD", {P_FIELD, P_ATK, P_REL, P_CELL}},
    {"MOTION", {P_DRIFT, P_GLIDE, P_WIDTH, P_LEVEL}},
    {"VERB", {P_VMIX, P_VX, P_VDECAY, P_VFILT}},
    {"VERB 2", {P_VMODE, P_VRATE, P_VDEPTH, P_VSTRETCH}},
    {"MOD 1", {K_M1 + M_DEST, K_M1 + M_SHAPE, K_M1 + M_RATE, K_M1 + M_DEPTH}},
    {"MOD 2", {K_M1 + 4 + M_DEST, K_M1 + 4 + M_SHAPE, K_M1 + 4 + M_RATE, K_M1 + 4 + M_DEPTH}},
    {"MOD 3", {K_M1 + 8 + M_DEST, K_M1 + 8 + M_SHAPE, K_M1 + 8 + M_RATE, K_M1 + 8 + M_DEPTH}},
    {"WALK", {K_WALK + W_RATE, K_WALK + W_REACH, K_WALK + W_GATE, K_WALK + W_SCALE}},
};
static const int FACE[4] = {B_X, B_Y, B_A, B_B};
static const int PAD8[8] = {B_LEFT, B_DOWN, B_UP, B_RIGHT, B_Y, B_B, B_X, B_A};     /* left to right */
static const char *const NOTE[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const float STIME[8] = {0, 1, 2, 4, 8, 16, 32, 64};
static const int BUFS[4] = {256, 512, 1024, 2048};

static float *kp(int k) { return k < FK_NPA ? &S.ak[S.algo][k] : &S.sk[k - FK_NPA]; }
static float cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static int in(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t rnd(void)
{
    U.rnd ^= U.rnd << 13;
    U.rnd ^= U.rnd >> 17;
    U.rnd ^= U.rnd << 5;
    return U.rnd;
}
static void touch(void)
{
    U.dirty = 1;
    U.dirty_t = U.t;
}
static void all_knobs(float *k)
{
    memcpy(k, S.ak[S.algo], sizeof S.ak[0]);
    memcpy(k + FK_NPA, S.sk, sizeof S.sk);
}
static void push(void)
{
    float k[NK];
    all_knobs(k);
    eng_knobs(k);
    touch();
}
void app_say(const char *s)
{
    snprintf(U.say, sizeof U.say, "%s", s);
    U.say_t = U.t;
}
static int scale_now(void) { return knob_choice(K_WALK + W_SCALE, *kp(K_WALK + W_SCALE)); }

static float init_of(int algo, int k)
{
    int i = k - K_M1, m = i / 4;
    if (k < FK_NPA)
        return FK_ALGOS[algo].init[k];
    if (k < FK_NP)
        return FK_VERB_INIT[k - FK_NPA];
    if (k < K_WALK) {
        static const float R[3] = {42, 58, 20};
        switch (i % 4) {
        case M_SHAPE: return knob_of_choice(k, m == 0 ? 0 : m == 1 ? 4 : 5);
        case M_RATE: return R[m];
        case M_DEST: return knob_of_choice(k, 0);
        default: return 64;
        }
    }
    return k == K_WALK + W_REACH ? 36 : k == K_WALK + W_SCALE ? knob_of_choice(k, 1) : 0;
}

/* the scenes it comes with: an algorithm as it is, and what differs. CH: a choice of a switch-like knob */
#define CH(k, i) {k, -1 - (i)}
#define END {-1, 0}
#define MD(m, shape, dest, rate, depth) CH(K_M1 + 4 * (m) + M_SHAPE, shape), CH(K_M1 + 4 * (m) + M_DEST, dest), {K_M1 + 4 * (m) + M_RATE, rate}, {K_M1 + 4 * (m) + M_DEPTH, depth}
#define WK(rate, reach, gate, scale) {K_WALK, rate}, {K_WALK + W_REACH, reach}, {K_WALK + W_GATE, gate}, CH(K_WALK + W_SCALE, scale)
static const struct { const char *name; int algo, basis; struct { int k, v; } d[24]; } FACTORY[NSC] = {
    {"BANKED FIRE", 23, 36, {{P_WARP, 34}, {P_SCAN, 46}, {P_VMIX, 58}, {P_VDECAY, 100}, MD(0, 4, 4, 22, 84), END}},
    {"LOW TIDE", 27, 36, {{P_SCAN, 40}, {P_VMIX, 40}, WK(74, 34, 84, 5), MD(0, 7, 4, 78, 98), END}},
    {"LONG NAVE", 11, 38, {{P_VMIX, 70}, {P_VDECAY, 112}, {P_DRIFT, 70}, MD(0, 0, 4, 14, 96), MD(1, 4, 11, 24, 80), END}},
    {"NIGHT DIAL", 14, 45, {{P_WARP, 92}, {P_VMIX, 46}, MD(0, 4, 4, 34, 116), END}},
    {"GLASS CHOIR", 5, 48, {{P_VMIX, 76}, {P_VDECAY, 104}, {P_VX, 70}, CH(P_VMODE, 3), {P_GLIDE, 70}, WK(26, 40, 0, 1), MD(0, 0, 4, 18, 100), END}},
    {"ORBIT", 24, 33, {{P_VMIX, 50}, {P_FORM, 88}, MD(0, 4, 4, 26, 92), MD(1, 4, 2, 18, 88), END}},
    {"MACHINE ROOM", 25, 31, {{P_SCAN, 104}, {P_MIX, 58}, {P_VMIX, 34}, CH(P_VMODE, 1), {P_VX, 60}, MD(0, 5, 3, 46, 88), MD(1, 4, 4, 30, 90), END}},
    {"SIX BELLS", 16, 45, {{P_MORPH, 88}, {P_SPAN, 104}, {P_SCAN, 12}, {P_VMIX, 66}, {P_VDECAY, 100}, WK(46, 52, 40, 6), MD(0, 4, 4, 20, 82), END}},
};
static void factory_scene(int i)
{
    int k, j;
    scene *s = &S.sc[i];
    snprintf(s->name, sizeof s->name, "%s", FACTORY[i].name);
    s->algo = FACTORY[i].algo - 1;
    s->basis = FACTORY[i].basis;
    for (k = 0; k < NK; k++)
        s->k[k] = init_of(s->algo, k);
    for (j = 0; FACTORY[i].d[j].k >= 0; j++) {
        k = FACTORY[i].d[j].k;
        s->k[k] = FACTORY[i].d[j].v < 0 ? knob_of_choice(k, -1 - FACTORY[i].d[j].v) : (float)FACTORY[i].d[j].v;
    }
}
static void defaults(void)
{
    int a, k;
    S.algo = 2;
    S.basis = 36;
    S.root = 0;
    S.buf = 1;
    S.stime = 3;
    for (a = 0; a < FK_NALGO; a++)
        for (k = 0; k < FK_NPA; k++)
            S.ak[a][k] = init_of(a, k);
    for (k = FK_NPA; k < NK; k++)
        S.sk[k - FK_NPA] = init_of(0, k);
    for (a = 0; a < NSC; a++)
        factory_scene(a);
}

/* ------------------------------------------------------------------ files --- */
static void put_floats(FILE *f, const float *v, int n)
{
    while (n--)
        fprintf(f, " %.2f", (double)*v++);
    fputc('\n', f);
}
static void get_floats(char *s, float *v, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        char *e;
        float x = strtof(s, &e);
        if (e == s || !(x >= 0.0f && x <= 128.0f))
            return;
        v[i] = x;
        s = e;
    }
}
static void save(void)
{
    char p[600], t[600];
    FILE *f;
    int i;
    snprintf(p, sizeof p, "%s/state.txt", U.dir);
    snprintf(t, sizeof t, "%s/state.new", U.dir);
    U.dirty = 0;
    f = fopen(t, "w");
    if (!f)
        return;
    fprintf(f, "bhrikk 1\nnow %d %d %d %d %d %d\n", S.algo, S.basis, S.root, S.hold, S.buf, S.stime);
    fprintf(f, "shared");
    put_floats(f, S.sk, NSHARED);
    for (i = 0; i < FK_NALGO; i++) {
        fprintf(f, "algo %d", i);
        put_floats(f, S.ak[i], FK_NPA);
    }
    for (i = 0; i < NSC; i++) {
        fprintf(f, "scene %d %d %d %s\nknobs %d", i, S.sc[i].algo, S.sc[i].basis, S.sc[i].name, i);
        put_floats(f, S.sc[i].k, NK);
    }
    i = fflush(f) | ferror(f);
    fsync(fileno(f));
    if (!fclose(f) && !i)                           /* a full card keeps the old file */
        rename(t, p);
}
static int load(void)
{
    char p[600], ln[2048];
    FILE *f;
    int i, n;
    snprintf(p, sizeof p, "%s/state.txt", U.dir);
    f = fopen(p, "r");
    if (!f)
        return 0;
    while (fgets(ln, sizeof ln, f)) {
        if (sscanf(ln, "now %d %d %d %d %d %d", &S.algo, &S.basis, &S.root, &S.hold, &S.buf, &S.stime) == 6)
            continue;
        if (!strncmp(ln, "shared ", 7))
            get_floats(ln + 7, S.sk, NSHARED);
        else if (sscanf(ln, "algo %d%n", &i, &n) == 1 && i >= 0 && i < FK_NALGO)
            get_floats(ln + n, S.ak[i], FK_NPA);
        else if (sscanf(ln, "knobs %d%n", &i, &n) == 1 && i >= 0 && i < NSC)
            get_floats(ln + n, S.sc[i].k, NK);
        else if (!strncmp(ln, "scene ", 6)) {
            int a, b;
            char nm[24] = "";
            if (sscanf(ln, "scene %d %d %d %23[^\n]", &i, &a, &b, nm) >= 3 && i >= 0 && i < NSC) {
                S.sc[i].algo = in(a, 0, FK_NALGO - 1);
                S.sc[i].basis = in(b, 12, 96);
                snprintf(S.sc[i].name, sizeof S.sc[i].name, "%s", nm);
            }
        }
    }
    fclose(f);
    S.algo = in(S.algo, 0, FK_NALGO - 1);
    S.basis = in(S.basis, 12, 96);
    S.root = in(S.root, 0, 11);
    S.buf = in(S.buf, 0, 3);
    S.stime = in(S.stime, 0, 7);
    S.hold = !!S.hold;
    return 1;
}
void app_save(int now)
{
    if (now || (U.dirty && U.t - U.dirty_t > 4.0f))
        save();
}

void app_init(const char *data_dir, const char *rec_dir, const char *preset_dir)
{
    int i;
    memset(&U, 0, sizeof U);
    memset(&S, 0, sizeof S);
    snprintf(U.dir, sizeof U.dir, "%s", data_dir);
    snprintf(U.rec, sizeof U.rec, "%s", rec_dir);
    pre_init(preset_dir);
    U.rnd = (uint32_t)time(NULL) | 1u;
    U.slot = -1;
    U.say_t = -10;
    for (i = 0; i < NBTN; i++) {
        U.note_of[i] = -1;
        U.since[i] = -1;
    }
    defaults();
    if (!load()) {                                  /* the very first time: straight into a drone */
        scene *s = &S.sc[2];
        S.algo = s->algo;
        S.basis = s->basis;
        memcpy(S.ak[S.algo], s->k, sizeof S.ak[0]);
        memcpy(S.sk, s->k + FK_NPA, sizeof S.sk);
        S.hold = 1;
        U.slot = 2;
    }
    eng_algo(S.algo);
    push();
    U.dirty = 0;
    eng_root(S.root);
    eng_basis(S.basis, 0);
    eng_hold(S.hold);
}
int app_presets_row(void) { return U.pre; }
int app_quit(void) { return U.quit; }
int app_buffer(void) { return BUFS[S.buf]; }
int app_wants_learn(void)
{
    int l = U.learn;
    U.learn = 0;
    return l;
}

/* ---------------------------------------------------------------- actions --- */
static void algo_set(int a)
{
    S.algo = (a + FK_NALGO) % FK_NALGO;
    U.mo.on = 0;
    eng_algo(S.algo);
    push();
}
static void sound_now(sound *s)
{
    s->algo = S.algo;
    s->basis = S.basis;
    s->root = S.root;
    all_knobs(s->k);
}
static void remember(void)
{
    if (U.nundo == 16) {
        memmove(U.undo, U.undo + 1, sizeof U.undo[0] * 15);
        U.nundo--;
    }
    sound_now(&U.undo[U.nundo++]);
}
static void set_all(int algo, const float *k)
{
    if (algo != S.algo) {
        S.algo = algo;
        eng_algo(algo);
    }
    memcpy(S.ak[algo], k, sizeof S.ak[0]);
    memcpy(S.sk, k + FK_NPA, sizeof S.sk);
    push();
}
static void basis_set(int n)
{
    n = in(n, 12, 96);
    if (n == S.basis)
        return;
    S.basis = n;
    eng_basis(n, S.hold);
    touch();
}
static void sound_set(const sound *s)
{
    U.mo.on = 0;
    if (S.root != s->root) {
        S.root = s->root;
        eng_root(S.root);
    }
    set_all(s->algo, s->k);
    basis_set(s->basis);
}
static void undo(void)
{
    if (!U.nundo) {
        app_say("NOTHING TO UNDO");
        return;
    }
    sound_set(&U.undo[--U.nundo]);
    app_say("UNDONE");
}
static float dice(int lo, int hi) { return (float)(lo + (int)(rnd() % (uint32_t)(hi - lo + 1))); }
static void dice_throw(int deep)
{
    remember();
    U.mo.on = 0;
    *kp(P_SEED) = dice(0, 127);
    *kp(P_SCAN) = dice(0, 127);
    if (deep) {
        *kp(P_WARP) = (dice(0, 127) + dice(0, 127)) * 0.5f;      /* the extremes less often */
        *kp(P_SPAN) = dice(6, 122);
        *kp(P_MORPH) = dice(0, 127);
        *kp(P_FUSE) = (dice(0, 127) + dice(0, 127)) * 0.5f;
        *kp(P_FORM) = dice(20, 127);
        *kp(P_TIME) = dice(20, 127);
        *kp(P_CELL) = rnd() % 3 ? 64.0f : dice(44, 84);
    }
    push();
    app_say(deep ? "ALL THE DICE" : "DICE");
}
static int cannot_glide(int k) { return knob_steps(k) || k == P_SEED || k == K_WALK + W_RATE || k == K_WALK + W_GATE; }
static void scene_load(int i)
{
    float T = STIME[S.stime];
    const scene *s = &S.sc[i];
    remember();
    U.slot = i;
    U.mo.on = 0;
    if (T <= 0.0f) {
        set_all(s->algo, s->k);
    } else {
        int k;
        U.mo.to = *s;
        if (s->algo != S.algo) {                    /* another algorithm: its own knobs at once, the shared ones travel */
            S.algo = s->algo;
            memcpy(S.ak[S.algo], s->k, sizeof S.ak[0]);
            eng_algo(S.algo);
        }
        for (k = 0; k < NK; k++)
            if (cannot_glide(k))
                *kp(k) = s->k[k];
        all_knobs(U.mo.from);
        U.mo.on = 1;
        U.mo.t0 = U.t;
        U.mo.len = T;
        push();
    }
    basis_set(s->basis);
    app_say(s->name);
}
static void scene_store(int i)
{
    char m[40];
    S.sc[i].algo = S.algo;
    S.sc[i].basis = S.basis;
    all_knobs(S.sc[i].k);
    snprintf(S.sc[i].name, sizeof S.sc[i].name, "%s", FK_ALGOS[S.algo].name);
    U.slot = i;
    snprintf(m, sizeof m, "STORED IN %d", i + 1);
    app_say(m);
    touch();
}
static void record(void)
{
    if (rec_on()) {
        rec_stop();
        app_say(rec_dropped() ? "SAVED, WITH GAPS (SLOW CARD)" : "RECORDING SAVED");
    } else {
        char p[640];
        time_t now = time(NULL);
        struct tm *tm = localtime(&now);
        size_t n = (size_t)snprintf(p, sizeof p, "%s/bhrikk-", U.rec);
        strftime(p + n, sizeof p - n, "%Y%m%d-%H%M%S.wav", tm);
        app_say(rec_start(p) ? "CANNOT WRITE TO THE CARD" : "RECORDING");
    }
}
static void turn(int k, float d)                    /* a knob by d; switches by whole choices */
{
    float *v = kp(k), o = *v;
    U.mo.on = 0;                                    /* a hand on a knob takes over from a travelling scene */
    if (knob_steps(k)) {
        *v = knob_of_choice(k, knob_choice(k, o) + (d > 0 ? 1 : -1));
    } else {
        *v = cl(o + d, 0, 127);
        if (knob_bip(k) && o != 64.0f && (o < 64.0f) != (*v < 64.0f)) {     /* it rests in the middle */
            *v = 64.0f;
            U.stuck = U.t + 0.22f;
        }
    }
    push();
}
static void seed_step(int d)
{
    *kp(P_SEED) = (float)(((int)*kp(P_SEED) + 128 + d) % 128);
    push();
}

/* ---------------------------------------------------------------- buttons --- */
static int held(int b) { return (int)(U.down >> b & 1u); }
static int find(const int *l, int n, int b)
{
    int i;
    for (i = 0; i < n; i++)
        if (l[i] == b)
            return i;
    return -1;
}
static int key_note(int pad) { return in(scale_degree(scale_now(), S.root, S.basis, pad), 12, 108); }
static void let_go(void)                            /* before the buttons mean something else */
{
    int i;
    for (i = 0; i < NBTN; i++) {
        U.since[i] = -1;
        if (U.note_of[i] >= 0) {
            eng_note(U.note_of[i], 0, 0);
            U.note_of[i] = -1;
        }
    }
}

/* ---------------------------------------------------------------- presets --- */
#define ROWS 9
static void presets_at(int row)                     /* the list, read afresh, with that row in view */
{
    pre_scan();
    U.pre = in(row, 0, pre_count());
    U.pre_top = in(U.pre_top, U.pre - ROWS + 1, U.pre);
    U.pre_top = in(U.pre_top, 0, pre_count() + 1 > ROWS ? pre_count() + 1 - ROWS : 0);
    U.sure = 0;
}
static void presets_open(void)
{
    let_go();
    U.over = O_PRESETS;
    presets_at(U.pre);
}
static void preset_load(int i)
{
    sound s;
    int k, a = pre_algo(i);
    if (a >= 0) {
        s = (sound){.algo = a, .basis = S.basis, .root = S.root};
        for (k = 0; k < NK; k++)
            s.k[k] = init_of(a, k);
    }
    if (a < 0 || pre_load(i, &s)) {
        app_say("CANNOT READ THIS ONE");
        return;
    }
    remember();
    sound_set(&s);
    U.slot = -1;
    app_say("LOADED");
}
static void name_ask(int renames)                   /* renames: the preset, or -1 for a new one */
{
    int i;
    const char *c;
    U.renames = renames;
    memset(U.name, 0, sizeof U.name);
    if (renames >= 0) {
        for (i = 0, c = pre_name(renames); *c && i < PRE_NAME; c++) {
            char u = *c >= 'a' && *c <= 'z' ? (char)(*c - 32) : *c;
            U.name[i++] = (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == '-' ? u : ' ';
        }
    } else {                                        /* the algorithm and the first number that is free */
        for (i = 1; i < 1000; i++) {
            snprintf(U.name, sizeof U.name, "%.15s %u", FK_ALGOS[S.algo].name, (unsigned)i % 1000u);
            if (pre_find(U.name) < 0)
                break;
        }
    }
    U.cur = in((int)strlen(U.name), 0, PRE_NAME - 1);
    U.over = O_NAME;
}
static void name_done(void)
{
    sound s;
    char nm[PRE_NAME + 1];
    int o, a = 0, b;
    while (U.name[a] == ' ')
        a++;
    snprintf(nm, sizeof nm, "%s", U.name + a);
    for (b = (int)strlen(nm); b > 0 && nm[b - 1] == ' '; b--)
        nm[b - 1] = 0;
    o = pre_find(nm);
    if (!nm[0]) {
        app_say("IT NEEDS A NAME");
        return;
    }
    if (o >= 0 && o != U.renames) {
        app_say("THAT NAME IS TAKEN");
        return;
    }
    sound_now(&s);
    if (U.renames >= 0 ? pre_rename(U.renames, nm) : pre_save(nm, &s)) {
        app_say("CANNOT WRITE TO THE CARD");
        return;
    }
    app_say(U.renames >= 0 ? "RENAMED" : "SAVED");
    U.over = O_PRESETS;
    pre_scan();
    presets_at(pre_find(nm) + 1);
}
static const char LETTERS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
#define NLET ((int)sizeof LETTERS - 1)
static char letter(char c, int d)                   /* the letter d further on */
{
    const char *p = c ? strchr(LETTERS, c) : LETTERS;
    return LETTERS[((p ? (int)(p - LETTERS) : 0) + d + NLET) % NLET];
}
static void name_button(int b)
{
    int l = (int)strlen(U.name);
    switch (b) {
    case B_UP:
    case B_DOWN: U.name[U.cur] = letter(U.name[U.cur], b == B_UP ? -1 : 1); break;
    case B_LEFT: U.cur = in(U.cur - 1, 0, PRE_NAME - 1); break;
    case B_RIGHT:
        if (U.cur < PRE_NAME - 1) {
            if (U.cur == l)
                U.name[U.cur] = ' ';
            U.cur++;
        }
        break;
    case B_Y:                                       /* takes the letter before the cursor away, or the last one itself */
        if (U.cur == l || U.cur + 1 < l || !l)
            U.cur = in(U.cur - 1, 0, PRE_NAME - 1);
        if (l)
            memmove(U.name + U.cur, U.name + U.cur + 1, (size_t)(PRE_NAME - U.cur));
        break;
    case B_X:
        memset(U.name, 0, sizeof U.name);
        U.cur = 0;
        break;
    case B_A:
    case B_START: name_done(); break;
    case B_B:
    case B_MENU: U.over = O_PRESETS; break;
    }
}
static int presets_button(int b)                    /* 1: it was meant for the instrument behind the list */
{
    int i = U.pre - 1, sure = U.sure;
    U.sure = 0;
    switch (b) {
    case B_UP: presets_at(U.pre ? U.pre - 1 : pre_count()); break;
    case B_DOWN: presets_at(U.pre < pre_count() ? U.pre + 1 : 0); break;
    case B_L1:
    case B_LEFT: presets_at(U.pre - ROWS + 1); break;
    case B_R1:
    case B_RIGHT: presets_at(U.pre + ROWS - 1); break;
    case B_A:
        if (i < 0)
            name_ask(-1);
        else
            preset_load(i);
        break;
    case B_X:
        if (i >= 0 && sure != B_X) {
            U.sure = B_X;
        } else if (i >= 0) {
            sound s;
            sound_now(&s);
            app_say(pre_save(pre_name(i), &s) ? "CANNOT WRITE TO THE CARD" : "SAVED OVER IT");
            presets_at(U.pre);
        }
        break;
    case B_Y:
        if (i >= 0)
            name_ask(i);
        break;
    case B_SELECT:
        if (i >= 0 && sure != B_SELECT) {
            U.sure = B_SELECT;
        } else if (i >= 0) {
            app_say(pre_delete(i) ? "CANNOT DELETE IT" : "DELETED");
            presets_at(U.pre);
        }
        break;
    case B_B:
    case B_MENU:
        let_go();
        U.over = O_NONE;
        break;
    case B_START:
    case B_L2:
    case B_F1: return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- Bluetooth --- */
static void bt_open(void)
{
    let_go();
    U.over = O_BT;
    U.bt = 0;
    U.sure = 0;
    bt_look(1);
}
static void bt_button(int b)
{
    bt_dev l[BT_MAX];
    int n = bt_list(l), sure = U.sure;
    U.sure = 0;
    U.bt = in(U.bt, 0, n ? n - 1 : 0);
    switch (b) {
    case B_UP:
    case B_DOWN:
        if (n)
            U.bt = (U.bt + (b == B_UP ? n - 1 : 1)) % n;
        break;
    case B_A:
        if (n && l[U.bt].state == BT_SEEN)
            bt_connect(l[U.bt].addr);
        break;
    case B_SELECT:
        if (n && !sure) {
            U.sure = 1;
        } else if (n) {
            bt_forget(l[U.bt].addr);
            app_say("FORGOTTEN");
        }
        break;
    case B_B:
    case B_MENU:
        bt_look(0);
        U.over = O_MENU;
        break;
    }
}

enum { MI_PRESETS, MI_ROOT, MI_REC, MI_HELP, MI_BUF, MI_BT, MI_RALGO, MI_RALL, MI_LEARN, MI_QUIT, NMENU };
static void menu_do(int i, int d)                   /* d: -1, 1 for left, right; 0 for A */
{
    int k;
    if (i == MI_ROOT) {
        S.root = (S.root + (d ? d : 1) + 12) % 12;
        eng_root(S.root);
        touch();
    } else if (i == MI_BUF) {
        S.buf = d ? in(S.buf + d, 0, 3) : (S.buf + 1) % 4;
        touch();
    } else if (d) {
        return;
    } else if (i == MI_PRESETS) {
        presets_open();
    } else if (i == MI_BT) {
        bt_open();
    } else if (i == MI_REC) {
        record();
        U.over = O_NONE;
    } else if (i == MI_HELP) {
        U.over = O_HELP;
    } else if (i == MI_RALGO) {
        remember();
        U.mo.on = 0;
        for (k = 0; k < FK_NPA; k++)
            S.ak[S.algo][k] = init_of(S.algo, k);
        push();
        app_say("AS IT CAME");
        U.over = O_NONE;
    } else if (i == MI_RALL) {
        if (!U.sure) {
            U.sure = 1;
            return;
        }
        U.sure = 0;
        U.mo.on = 0;
        U.nundo = 0;
        U.slot = -1;
        defaults();
        eng_algo(S.algo);
        push();
        eng_root(S.root);
        eng_basis(S.basis, 0);
        app_say("EVERYTHING RESET");
        U.over = O_NONE;
    } else if (i == MI_LEARN) {
        U.learn = 1;
        U.over = O_NONE;
    } else {
        U.quit = 1;
    }
}
static void menu_button(int b)
{
    if (U.over == O_HELP) {
        U.over = O_MENU;
    } else if (b == B_UP || b == B_DOWN) {
        U.menu = (U.menu + (b == B_UP ? NMENU - 1 : 1)) % NMENU;
        U.sure = 0;
    } else if (b == B_LEFT || b == B_RIGHT) {
        menu_do(U.menu, b == B_LEFT ? -1 : 1);
    } else if (b == B_A) {
        menu_do(U.menu, 0);
    } else if (b == B_MENU || b == B_B) {
        U.over = O_NONE;
        U.sure = 0;
    }
}
static void freeze(void)
{
    S.freeze = !S.freeze;
    eng_freeze(S.freeze);
    app_say(S.freeze ? "FROZEN: PLAY OVER IT" : "THAWED");
}
static void keys(void)
{
    let_go();
    U.keys = !U.keys;
    U.over = O_NONE;
}

void app_button(int b, int down, float t)
{
    int f = find(FACE, 4, b), p = find(PAD8, 8, b), i, any = 0;
    U.t = t;
    if (!down) {
        U.down &= ~(1u << b);
        if (U.note_of[b] >= 0) {
            eng_note(U.note_of[b], 0, 0);
            U.note_of[b] = -1;
        }
        if (U.over == O_SCENES && p >= 0 && U.since[b] >= 0)
            scene_load(p);
        U.since[b] = -1;
        return;
    }
    U.down |= 1u << b;
    U.since[b] = t;
    U.rep[b] = t + 0.35f;
    if (U.over == O_MENU || U.over == O_HELP) {
        menu_button(b);
        U.since[b] = -1;
        return;
    }
    if (U.over == O_BT) {
        bt_button(b);
        U.since[b] = -1;
        return;
    }
    if (U.over == O_NAME) {
        name_button(b);
        return;
    }
    if (U.over == O_PRESETS) {
        if (!presets_button(b))
            return;
    } else if (held(B_R2) && b != B_R2) {           /* the second layer */
        switch (b) {
        case B_UP: turn(P_SCAN, 1); break;
        case B_DOWN: turn(P_SCAN, -1); break;
        case B_LEFT: seed_step(-1); break;
        case B_RIGHT: seed_step(1); break;
        case B_X: dice_throw(0); break;
        case B_Y: algo_set(S.algo - 1); break;
        case B_A: algo_set(S.algo + 1); break;
        case B_B: undo(); break;
        case B_L1: basis_set(S.basis - 12); break;
        case B_R1: basis_set(S.basis + 12); break;
        case B_START: dice_throw(1); break;
        case B_MENU: record(); break;
        case B_SELECT: freeze(); break;
        case B_F1: presets_open(); return;
        case B_L2: case B_F2: keys(); break;
        }
        if (U.over)
            U.since[b] = -1;
        return;
    }
    switch (b) {
    case B_START:
        S.hold = !S.hold;
        eng_hold(S.hold);
        app_say(S.hold ? "HOLD" : "RELEASED");
        touch();
        return;
    case B_F1: freeze(); return;
    case B_F2: keys(); return;
    case B_SELECT:
        let_go();
        U.over = U.over == O_SCENES ? O_NONE : O_SCENES;
        return;
    case B_MENU:
        let_go();
        U.over = O_MENU;
        U.sure = 0;
        return;
    case B_L2:
        U.note_of[b] = S.basis;
        eng_note(S.basis, 112, 1);
        return;
    case B_L1:
    case B_R1:
        if (U.over == O_SCENES) {
            S.stime = in(S.stime + (b == B_L1 ? -1 : 1), 0, 7);
            touch();
        } else {
            basis_set(U.keys ? S.basis + (b == B_L1 ? -12 : 12) : scale_step(scale_now(), S.root, S.basis, b == B_L1 ? -1 : 1));
        }
        return;
    }
    if (p < 0 || U.over == O_SCENES)                /* a scene loads when let go, stores when held (app_tick) */
        return;
    if (U.keys) {
        U.note_of[b] = key_note(p);
        eng_note(U.note_of[b], 108, 1);
        return;
    }
    if (f >= 0) {
        int k = PAGE[U.page].k[f];
        if (U.last_face == b && t - U.tap_t < 0.33f && !U.turned) {        /* twice: back to how it came */
            U.mo.on = 0;
            *kp(k) = init_of(S.algo, k);
            push();
            U.last_face = -1;
        } else {
            U.last_face = b;
        }
        U.tap_t = t;
        U.turned = 0;
        U.sel = f;
        return;
    }
    for (i = 0; i < 4; i++)
        any |= held(FACE[i]);
    if (!any && (b == B_LEFT || b == B_RIGHT)) {
        U.page = (U.page + (b == B_LEFT ? NPAGE - 1 : 1)) % NPAGE;
        return;
    }
    for (i = 0; i < 4; i++)
        if (any ? held(FACE[i]) : i == U.sel)
            turn(PAGE[U.page].k[i], b == B_UP ? 1.0f : b == B_DOWN ? -1.0f : b == B_RIGHT ? 10.0f : -10.0f);
    U.turned = 1;
}

void app_tick(float t)
{
    float dt = cl(t - U.last_t, 0, 0.1f);
    int i, j, d, any = 0, shift = held(B_R2);
    U.t = t;
    U.last_t = t;
    {
        char name[BT_NAME], said[64];
        int on = bt_connected(name, sizeof name);
        if (on != U.bt_on) {
            snprintf(said, sizeof said, "%.30s %s", on ? name : "BLUETOOTH MIDI", on ? "CONNECTED" : "GONE");
            app_say(said);
            U.bt_on = on;
        }
    }
    if (U.mo.on) {                                  /* a scene on its way */
        float u = cl((t - U.mo.t0) / U.mo.len, 0, 1), s = u * u * (3 - 2 * u);
        for (i = 0; i < NK; i++)
            if (!cannot_glide(i))
                *kp(i) = U.mo.from[i] + (U.mo.to.k[i] - U.mo.from[i]) * s;
        if (u >= 1.0f)
            U.mo.on = 0;
        push();
    }
    if (U.over == O_SCENES) {
        for (i = 0; i < 8; i++)
            if (held(PAD8[i]) && U.since[PAD8[i]] >= 0 && t - U.since[PAD8[i]] > 0.7f) {
                scene_store(i);
                U.since[PAD8[i]] = -1;
            }
        return;
    }
    if (U.over == O_PRESETS || U.over == O_NAME) {  /* a direction held runs on */
        for (i = B_UP; i <= B_RIGHT; i++)
            if (held(i) && U.since[i] >= 0 && t > U.rep[i]) {
                U.rep[i] = t + (U.over == O_NAME ? 0.09f : 0.12f);
                if (U.over == O_NAME)
                    name_button(i);
                else
                    presets_button(i);
            }
        return;
    }
    if (U.over)
        return;
    for (i = B_L1; i <= B_R1; i++)
        if (held(i) && U.since[i] >= 0 && t > U.rep[i]) {
            U.rep[i] = t + 0.16f;
            if (!shift && !U.keys)
                basis_set(scale_step(scale_now(), S.root, S.basis, i == B_L1 ? -1 : 1));
        }
    if (U.keys && !shift)
        return;
    for (i = 0; i < 4; i++)
        any |= held(FACE[i]) && U.since[FACE[i]] >= 0;
    d = held(B_UP) - held(B_DOWN);
    if (d && U.since[d > 0 ? B_UP : B_DOWN] >= 0 && t >= U.stuck) {     /* held: it runs, faster and faster */
        int b = d > 0 ? B_UP : B_DOWN;
        float h = t - U.since[b] - 0.24f, sp = 16.0f + 80.0f * cl(h / 1.3f, 0, 1);
        for (i = 0; h > 0 && i < (shift ? 1 : 4); i++) {
            int k = shift ? P_SCAN : PAGE[U.page].k[i];
            if (!shift && (any ? !held(FACE[i]) : i != U.sel))
                continue;
            if (!knob_steps(k))
                turn(k, (float)d * sp * dt);
            else if (t > U.rep[b])
                turn(k, (float)d);
        }
        if (t > U.rep[b])
            U.rep[b] = t + 0.16f;
    }
    for (i = B_LEFT; i <= B_RIGHT; i++)
        if (held(i) && U.since[i] >= 0 && t > U.rep[i]) {
            U.rep[i] = t + 0.18f;
            if (shift)
                seed_step(i == B_LEFT ? -1 : 1);
            else if (any)
                for (j = 0; j < 4; j++)
                    if (held(FACE[j]))
                        turn(PAGE[U.page].k[j], i == B_LEFT ? -10.0f : 10.0f);
        }
}

void app_stick(int a, float v)                      /* the Brick has none; handhelds that do lean on the sound with them */
{
    static const int P[4] = {P_WARP, P_MORPH, P_FIELD, P_CELL};
    eng_lean(P[a], (a & 1 ? -v : v) * (a == 3 ? 0.4f : 0.8f));
}
void app_midi(int st, int d1, int d2)
{
    static const uint8_t CC[24] = {P_WARP, P_SPAN, P_MORPH, P_FUSE, P_VMIX, P_VDECAY, P_VX, P_VFILT, P_FIELD, P_CELL, P_ATK, P_REL,
                                   P_GLIDE, P_DRIFT, P_WIDTH, P_LEVEL, P_MIX, P_FEED, P_FORM, P_TIME, P_VMODE, P_VDEPTH, P_VRATE, P_VSTRETCH};
    switch (st & 0xF0) {
    case 0x90: eng_note(d1, d2, d2 > 0); break;
    case 0x80: eng_note(d1, 0, 0); break;
    case 0xB0:
        if (d1 == 1)
            *kp(P_MORPH) = (float)d2;
        else if (d1 >= 20 && d1 < 44)               /* the same numbers as FIKH-S on the FM-1 */
            *kp(CC[d1 - 20]) = (float)d2;
        else
            break;
        U.mo.on = 0;
        push();
        break;
    case 0xC0:
        if (d1 < FK_NALGO)
            algo_set(d1);
        break;
    case 0xE0: eng_bend((float)((d2 << 7 | d1) - 8192) / 4096.0f); break;
    }
}

/* ----------------------------------------------------------------- screen --- */
static const struct { col bg, ac; } GLAZE[FK_NALGO] = {      /* each algorithm is a brick with its own glaze */
    {0xFF1F3A6E, 0xFFFFB454}, {0xFF5C1F24, 0xFF8FD0C0}, {0xFF1F4A3C, 0xFFF2A07B}, {0xFF6A4A12, 0xFF9CC7F0}, {0xFF4A2A5E, 0xFFE6D36A},
    {0xFF14505A, 0xFFFF9D8A}, {0xFF7A3420, 0xFF9FE0D0}, {0xFF35404E, 0xFFF0C060}, {0xFF4B5220, 0xFFD9B0F0},
    {0xFF25253C, 0xFFF07F5A}, {0xFF0F4450, 0xFFF5C86E}, {0xFF6E2D12, 0xFF8CC4EE}, {0xFF572443, 0xFFB5DD8A}, {0xFF57502F, 0xFFFF8F70},
    {0xFF2B4A62, 0xFFEFD27A}, {0xFF4C4640, 0xFF8FD6C8}, {0xFF481A2E, 0xFFF2B25C}, {0xFF2A2F7C, 0xFFFFB08A},
    {0xFF2F4D26, 0xFFF0A8C0}, {0xFF74421C, 0xFFA5CFF5}, {0xFF2A3B3F, 0xFFFF9A62}, {0xFF5A4566, 0xFFD8DC84}, {0xFF84330F, 0xFFFFE08A},
    {0xFF0E3A34, 0xFFEE9FD0}, {0xFF33333A, 0xFF7FE0A0}, {0xFF6B5140, 0xFF9FD8EF}, {0xFF10284A, 0xFFF08A6A},
};
#define BONE 0xFFF4EAD8u
#define BLACK 0xFF000000u
static col bg, ac;                                  /* gliding from one glaze to the next */

#define SX 36
#define SY 140
#define SW 432
#define SH 306
static uint8_t glow[SH][SW];
static void glow_add(int x, int y, int v)
{
    int o = glow[y][x] + v;
    glow[y][x] = (uint8_t)(o > 255 ? 255 : o);
}
static void scope_draw(void)
{
    static uint32_t rd, lut_for;
    static float gain = 2.0f, dim = 1.0f;
    static col lut[256];
    uint32_t w = scope_w, n = w - rd, q, i, path = 0;
    int x, y, note = eng_note_now();
    float pk = 0.0f, hz = 440.0f * exp2f(((float)(note >= 0 ? note : S.basis) - 69.0f) / 12.0f), px = 0, py = 0;
    for (y = 0; y < SH; y++)
        for (x = 0; x < SW; x++)
            glow[y][x] = (uint8_t)(glow[y][x] * 214 >> 8);
    if (n > 2400u)
        n = 2400u;
    q = (uint32_t)cl(44100.0f / hz * 0.25f, 4.0f, 400.0f);   /* a quarter turn: a tone becomes a ring, noise a cloud */
    for (i = 0; i < n; i++) {
        uint32_t a = w - n + i;
        float l = scope_l[a % SCOPE_N], r = scope_r[(a - q) % SCOPE_N], X, Y, dx, dy;
        int s, m, v;
        pk = fmaxf(pk, fmaxf(fabsf(l), fabsf(r)));
        X = SW * 0.5f + l * gain * SW * 0.46f;
        Y = SH * 0.5f - r * gain * SH * 0.46f;
        if (!i) {
            px = X;
            py = Y;
        }
        dx = X - px;
        dy = Y - py;
        m = (int)cl(ceilf(fmaxf(fabsf(dx), fabsf(dy))), 1, 160);
        v = (int)cl(210.0f / sqrtf((float)m) * dim, 5, 120);     /* a fast beam is a faint one */
        path += (uint32_t)m;
        for (s = 0; s < m; s++) {
            int gx = (int)(px + dx * (float)s / (float)m), gy = (int)(py + dy * (float)s / (float)m);
            if (gx > 0 && gx < SW - 1 && gy > 0 && gy < SH - 1) {
                glow_add(gx, gy, v);
                glow_add(gx + 1, gy, v / 2);
                glow_add(gx, gy + 1, v / 2);
            }
        }
        px = X;
        py = Y;
    }
    rd = w;
    dim += (cl(9000.0f / (float)(path + 1u), 0.12f, 1.0f) - dim) * 0.2f;     /* noise draws miles: turn the beam down */
    if (pk > 0.004f)
        gain += (cl(0.88f / pk, 1.0f, 9.0f) - gain) * (pk * gain > 0.95f ? 0.3f : 0.02f);
    if (lut_for != (bg ^ (ac << 1))) {
        lut_for = bg ^ (ac << 1);
        for (i = 0; i < 256; i++)
            lut[i] = i < 150 ? mixc(mixc(bg, BLACK, 0.5f), ac, (float)i / 150.0f) : mixc(ac, 0xFFFFFFFF, (float)(i - 150) / 140.0f);
    }
    for (y = 0; y < SH; y++)
        for (x = 0; x < SW; x++)
            gfx[(SY + y) * GW + SX + x] = lut[glow[y][x]];
}

static void knob_draw(int i, int cx, int cy)
{
    int k = PAGE[U.page].k[i], sel = U.sel == i, n = knob_steps(k), ch = knob_choice(k, *kp(k)), j;
    float v = *kp(k), mid = ARCH_N * 0.5f;
    col c[ARCH_N], off = mixc(bg, BONE, 0.16f), on = sel ? ac : BONE;
    char tmp[40];
    const char *s = knob_text(k, v, tmp);
    for (j = 0; j < ARCH_N; j++) {
        float a;
        if (n) {                                    /* a switch: its choices share the arch */
            a = j * n / ARCH_N == ch;
        } else if (knob_bip(k)) {                   /* from the keystone out to either side */
            float p = (v - 64.0f) / 63.0f * mid + mid;
            a = cl(fmaxf(p, mid) - (float)j, 0, 1) - cl(fminf(p, mid) - (float)j, 0, 1);
            if (j == ARCH_N / 2)
                a = 1.0f;
        } else {
            a = cl(v / 127.0f * ARCH_N - (float)j, 0, 1);
        }
        c[j] = mixc(off, on, a);
    }
    if (k < FK_NP && !n && fabsf(eng_live(k) - v) > 2.2f)            /* where the modulators have it */
        c[in((int)(eng_live(k) / 127.01f * ARCH_N), 0, ARCH_N - 1)] = sel ? 0xFFFFFFFF : ac;
    arch(cx, cy, c);
    ctext(text_w(F_VALUE, s) > 112 ? F_LABEL : F_VALUE, (float)cx, (float)cy + 14, s, BONE, 1);
    ctext(F_LABEL, (float)cx, (float)cy + 82, knob_name(k), sel ? ac : BONE, sel ? 1.0f : 0.86f);
    ctext(F_SMALL, (float)cx, (float)cy - 30, BTN_NAME[FACE[i]], BONE, 0.6f);
}

static void pad(float cx, float cy, const char *a, const char *b, int on)
{
    col f = on ? ac : mixc(bg, BONE, 0.15f), t = on ? mixc(bg, BLACK, 0.6f) : BONE;
    int fa = text_w(F_VALUE, a) > 136 ? F_LABEL : F_VALUE;
    rrect(cx - 77, cy - 46, 154, 92, 6, f, 1);
    if (b && *b) {
        char s[32];
        size_t n;
        snprintf(s, sizeof s, "%s", b);
        for (n = strlen(s); n > 1 && text_w(F_SMALL, s) > 146; n--)
            s[n - 1] = 0;
        ctext(fa, cx, cy + 2, a, t, 1);
        ctext(F_SMALL, cx, cy + 32, s, t, 0.85f);
    } else {
        ctext(fa, cx, cy + 14, a, t, 1);
    }
}
static void pads8(const char *const a[8], const char *const b[8], uint32_t on)     /* in PAD8's order */
{
    static const int X[8] = {118, 252, 252, 386, 610, 744, 744, 878}, Y[8] = {330, 432, 228, 330, 330, 432, 228, 330};
    int i;
    for (i = 0; i < 8; i++)
        pad((float)X[i], (float)Y[i], a[i], b ? b[i] : NULL, (int)(on >> i & 1u));
}
static uint32_t pads_held(void)
{
    uint32_t m = 0;
    int i;
    for (i = 0; i < 8; i++)
        m |= (uint32_t)held(PAD8[i]) << i;
    return m;
}
static float chip(float rx, const char *s, int hot)  /* a word at the top right; returns where the next one ends */
{
    float w = text_w(F_LABEL, s) + 24;
    rrect(rx - w, 34, w, 42, 5, hot ? ac : mixc(bg, BONE, 0.14f), 1);
    ctext(F_LABEL, rx - w * 0.5f, 65, s, hot ? mixc(bg, BLACK, 0.6f) : BONE, 1);
    return rx - w - 10;
}
static int battery(float t)
{
    static float next = -1;
    static int v = -1;
    static const char *const P[] = {"/sys/class/power_supply/axp2202-battery/capacity", "/sys/class/power_supply/battery/capacity", "/sys/class/power_supply/BAT0/capacity"};
    unsigned i;
    if (t < next)
        return v;
    next = t + 20;
    for (i = 0; i < sizeof P / sizeof *P; i++) {
        FILE *f = fopen(P[i], "r");
        if (f) {
            if (fscanf(f, "%d", &v) != 1)
                v = -1;
            fclose(f);
            break;
        }
    }
    return v;
}
static void wall(void)                              /* the 27 algorithms, three courses in running bond */
{
    int i;
    col mortar = mixc(bg, BLACK, 0.55f);
    rect(0, 658, GW, GH - 658, mortar, 1);
    for (i = 0; i < 3; i++)                         /* the half bricks that close a course */
        rect(i == 1 ? 0 : 972, 662.0f + 35.0f * (float)i, i == 1 ? 50 : 52, 31, mixc(mortar, BONE, 0.07f), 1);
    for (i = 0; i < FK_NALGO; i++) {
        float x = (float)(i % 9) * 108.0f + (i / 9 == 1 ? 54.0f : 0.0f), y = 662.0f + 35.0f * (float)(i / 9);
        char n[16];
        rect(x, y, 104, 31, i == S.algo ? BONE : mixc(GLAZE[i].bg, GLAZE[i].ac, 0.22f), 1);
        if (i == S.algo) {
            snprintf(n, sizeof n, "%d", i + 1);
            ctext(F_LABEL, x + 52, y + 26, n, mixc(bg, BLACK, 0.4f), 1);
        }
    }
}
static void menu_draw(void)
{
    static const char *const M[NMENU] = {"PRESETS", "SCALE ROOT", "RECORD", "THE BUTTONS", "AUDIO BUFFER", "BLUETOOTH MIDI", "RESET THIS ALGORITHM", "RESET EVERYTHING", "RELEARN BUTTONS", "QUIT"};
    int i;
    char v[48];
    text(F_TITLE, 60, 90, "BHRIKK", BONE, 1);
    rtext(F_SMALL, 964, 86, VERSION, BONE, 0.7f);
    for (i = 0; i < NMENU; i++) {
        float y = 112.0f + 59.0f * (float)i;
        col c = i == U.menu ? mixc(bg, BLACK, 0.6f) : BONE;
        if (i == U.menu)
            rrect(40, y, 944, 54, 6, ac, 1);
        text(F_VALUE, 64, y + 42, M[i], c, 1);
        v[0] = 0;
        if (i == MI_ROOT)
            snprintf(v, sizeof v, "%s", NOTE[S.root]);
        else if (i == MI_REC)
            snprintf(v, sizeof v, rec_on() ? "STOP" : "START");
        else if (i == MI_BUF)
            snprintf(v, sizeof v, "%d  (%d MS)", BUFS[S.buf], (int)((float)BUFS[S.buf] / 44.1f + 0.5f));
        else if (i == MI_RALL && U.sure)
            snprintf(v, sizeof v, "SCENES TOO? A AGAIN");
        else if (i == MI_BT)
            bt_connected(v, 17);
        rtext(F_VALUE, 960, y + 42, v, c, 1);
    }
    text(F_SMALL, 64, 736, "B  BACK", BONE, 0.75f);
    snprintf(v, sizeof v, "SOUND LOAD %d%%", (int)(eng_cpu() * 100.0f + 0.5f));
    rtext(F_SMALL, 960, 736, v, BONE, 0.75f);
}
static void said(float t)                           /* a message, where the full-page screens have room for it */
{
    if (t - U.say_t < 1.8f)
        rtext(F_LABEL, 964, 86, U.say, ac, 1);
}
static void presets_draw(float t)
{
    int r;
    char v[48];
    col dark = mixc(bg, BLACK, 0.6f);
    text(F_TITLE, 60, 90, "PRESETS", BONE, 1);
    said(t);
    for (r = U.pre_top; r <= pre_count() && r < U.pre_top + ROWS; r++) {
        float y = 116.0f + 62.0f * (float)(r - U.pre_top);
        int on = r == U.pre, a = r ? pre_algo(r - 1) : S.algo;
        col c = on ? dark : BONE;
        if (on)
            rrect(40, y, 944, 56, 6, ac, 1);
        if (a >= 0) {                               /* the brick of its algorithm */
            rect(62, y + 12, 58, 32, on ? dark : BONE, 1);
            rect(64, y + 14, 54, 28, mixc(GLAZE[a].bg, GLAZE[a].ac, 0.22f), 1);
        }
        if (!r) {
            text(F_VALUE, 142, y + 43, "SAVE THIS SOUND", c, 1);
            rtext(F_BODY, 960, y + 39, FK_ALGOS[a].name, c, 0.85f);
            continue;
        }
        snprintf(v, sizeof v, "%.30s", pre_name(r - 1));
        while (v[1] && text_w(F_VALUE, v) > 500)
            v[strlen(v) - 1] = 0;
        text(F_VALUE, 142, y + 43, v, c, 1);
        rtext(F_BODY, 960, y + 39, on && U.sure ? (U.sure == B_X ? "X AGAIN: SAVE OVER IT" : "SELECT AGAIN: DELETE IT") : a < 0 ? "CANNOT READ" : FK_ALGOS[a].name, c, on && U.sure ? 1.0f : 0.85f);
    }
    if (U.pre_top > 0)
        tri(1004, 130, 12, 2, BONE, 0.8f);
    if (U.pre_top + ROWS <= pre_count())
        tri(1004, 654, 12, 3, BONE, 0.8f);
    text(F_SMALL, 64, 716, U.pre ? "A  LOAD      X  SAVE OVER      Y  RENAME      SELECT  DELETE      B  BACK" : "A  NAME IT AND SAVE      B  BACK", BONE, 0.85f);
    snprintf(v, sizeof v, "%d", pre_count());
    rtext(F_SMALL, 960, 716, v, BONE, 0.7f);
}
static void name_draw(float t)
{
    int i, l = (int)strlen(U.name);
    text(F_TITLE, 60, 90, U.renames >= 0 ? "RENAME" : "SAVE AS", BONE, 1);
    said(t);
    for (i = 0; i < PRE_NAME; i++) {
        float x = 62.0f + 45.0f * (float)i + 22.0f;
        char c[2] = {i < l ? U.name[i] : 0, 0}, p[2] = {0, 0};
        int on = i == U.cur;
        if (on)
            rrect(x - 22, 306, 43, 84, 5, ac, 1);
        else
            rect(x - 19, 386, 37, 4, BONE, i < l ? 0.5f : 0.2f);
        ctext(F_VALUE, x, 363, c, on ? mixc(bg, BLACK, 0.6f) : BONE, 1);
        if (!on)
            continue;
        p[0] = letter(c[0], -1);
        ctext(F_VALUE, x, 284, p[0] == ' ' ? "_" : p, BONE, 0.55f);
        p[0] = letter(c[0], 1);
        ctext(F_VALUE, x, 442, p[0] == ' ' ? "_" : p, BONE, 0.55f);
    }
    ctext(F_BODY, 512, 560, "UP DOWN  LETTER      LEFT RIGHT  MOVE", BONE, 0.85f);
    ctext(F_BODY, 512, 604, "Y  TAKE ONE AWAY      X  CLEAR", BONE, 0.85f);
    ctext(F_BODY, 512, 648, U.renames >= 0 ? "A  RENAME      B  BACK" : "A  SAVE      B  BACK", BONE, 1);
}
static void bt_draw(float t)
{
    static const char *const ST[4] = {"A  CONNECT", "CONNECTING", "CONNECTED", "NOT FOUND YET"};
    bt_dev l[BT_MAX];
    int n = bt_list(l), i, top;
    col dark = mixc(bg, BLACK, 0.6f);
    char v[BT_NAME];
    text(F_TITLE, 60, 90, "BLUETOOTH MIDI", BONE, 1);
    said(t);
    U.bt = in(U.bt, 0, n ? n - 1 : 0);
    top = U.bt > 7 ? U.bt - 7 : 0;
    for (i = top; i < n && i < top + 8; i++) {
        float y = 130.0f + 62.0f * (float)(i - top);
        col c = i == U.bt ? dark : BONE;
        if (i == U.bt)
            rrect(40, y, 944, 56, 6, ac, 1);
        snprintf(v, sizeof v, "%s", l[i].name);
        while (v[0] && text_w(F_VALUE, v) > 600)
            v[strlen(v) - 1] = 0;
        text(F_VALUE, 64, y + 43, v, c, 1);
        rtext(F_BODY, 960, y + 39, i == U.bt && U.sure ? "SELECT AGAIN: FORGET IT" : ST[l[i].state], c, 1);
    }
    if (!n)
        ctext(F_BODY, 512, 340, "SEARCHING. PUT YOUR KEYBOARD IN PAIRING MODE.", BONE, 0.85f);
    ctext(F_BODY, 512, 660, bt_note(), ac, 1);
    text(F_SMALL, 64, 736, "A  CONNECT      SELECT  FORGET      B  BACK", BONE, 0.85f);
}
static void help_draw(void)
{
    static const char *const H[][2] = {
        {"X  Y  A  B", "pick a knob; twice puts it back to its start"}, {"UP  DOWN", "turn it, or hold knob buttons and turn several"},
        {"LEFT  RIGHT", "change page; with a knob held, big steps"}, {"L1  R1", "BASIS, the pitch, down and up the scale"},
        {"L2", "strike a note while held"}, {"START", "HOLD: the drone on and off"}, {"SELECT", "scenes: tap loads, hold stores"},
        {"F1", "FREEZE (also R2 + SELECT)"}, {"F2", "KEYS: play the scale (also R2 + L2)"}, {"R2 HELD", "SCAN, SEED, algorithm, dice, undo, octave"},
        {"R2 + F1", "presets (also in the menu)"}, {"R2 + START", "every die at once"}, {"R2 + MENU", "record to the card"}};
    unsigned i;
    text(F_TITLE, 60, 90, "THE BUTTONS", BONE, 1);
    for (i = 0; i < sizeof H / sizeof *H; i++) {
        text(F_LABEL, 60, 152.0f + 47.0f * (float)i, H[i][0], ac, 1);
        text(F_BODY, 262, 152.0f + 47.0f * (float)i, H[i][1], BONE, 1);
    }
}
static col toward(col a, col b)
{
    col c = mixc(a, b, 0.22f);
    return c == a ? b : c;
}

void app_draw(float t)
{
    static int started;
    static const char *const N[8] = {"1", "2", "3", "4", "5", "6", "7", "8"};
    static const int KX[4] = {744, 594, 894, 744}, KY[4] = {226, 372, 372, 518};
    int i, n;
    char v[64], w[64], nm[8][16];
    const char *a[8], *b[8];
    float x, hz;
    bg = started ? toward(bg, GLAZE[S.algo].bg) : GLAZE[S.algo].bg;
    ac = started ? toward(ac, GLAZE[S.algo].ac) : GLAZE[S.algo].ac;
    started = 1;
    clear(bg);
    if (U.over == O_MENU || U.over == O_HELP || U.over == O_PRESETS || U.over == O_NAME || U.over == O_BT) {
        if (U.over == O_MENU)
            menu_draw();
        else if (U.over == O_PRESETS)
            presets_draw(t);
        else if (U.over == O_NAME)
            name_draw(t);
        else if (U.over == O_BT)
            bt_draw(t);
        else
            help_draw();
        return;
    }
    /* the head: the algorithm, and what is switched on */
    text(F_TITLE, SX, 82, FK_ALGOS[S.algo].name, BONE, 1);
    if (t - U.say_t < 1.8f)
        text(F_BODY, SX + 2, 122, U.say, ac, 1);
    else
        text(F_BODY, SX + 2, 122, FK_ALGOS[S.algo].sub, BONE, 0.72f);
    x = 988;
    n = battery(t);
    if (n >= 0) {
        snprintf(v, sizeof v, "%d%%", n);
        rtext(F_LABEL, x, 65, v, BONE, n <= 15 ? 1.0f : 0.7f);
        x -= text_w(F_LABEL, v) + 16;
    }
    x = chip(x, "HOLD", S.hold);
    if (S.freeze)
        x = chip(x, "FREEZE", 1);
    if (U.keys)
        x = chip(x, "KEYS", 1);
    if (rec_on()) {
        snprintf(v, sizeof v, "REC %d:%02d", (int)rec_seconds() / 60, (int)rec_seconds() % 60);
        chip(x, v, 1);
    }

    scope_draw();
    if (held(B_R2)) {
        static const char *const A8[8] = {"SEED -", "SCAN -", "SCAN +", "SEED +", "ALGO -", "UNDO", "DICE", "ALGO +"};
        for (i = 0; i < 8; i++)
            b[i] = "";
        b[4] = FK_ALGOS[(S.algo + FK_NALGO - 1) % FK_NALGO].name;
        b[7] = FK_ALGOS[(S.algo + 1) % FK_NALGO].name;
        rect(SX, SY, SW, SH, bg, 1);
        pads8(A8, b, pads_held());
        ctext(F_BODY, 744, 540, "L1 R1  OCTAVE     START  ALL DICE", BONE, 0.85f);
        ctext(F_BODY, 744, 582, "SELECT  FREEZE     L2  KEYS", BONE, 0.85f);
        ctext(F_BODY, 744, 624, "MENU  RECORD     F1  PRESETS", BONE, 0.85f);
    } else if (U.over == O_SCENES) {
        for (i = 0; i < 8; i++)
            b[i] = S.sc[i].name;
        rect(SX, SY, SW, SH, bg, 1);
        pads8(N, b, pads_held() | (U.slot >= 0 ? 1u << U.slot : 0u));
        if (U.mo.on) {                              /* how far the scene has travelled */
            rect(500, 512, 488, 6, BONE, 0.16f);
            rect(500, 512, 488 * cl((t - U.mo.t0) / U.mo.len, 0, 1), 6, ac, 1);
        }
        if (STIME[S.stime] > 0)
            snprintf(v, sizeof v, "L1 R1  GLIDE THERE IN %d S", (int)STIME[S.stime]);
        else
            snprintf(v, sizeof v, "L1 R1  JUMP THERE AT ONCE");
        ctext(F_BODY, 744, 566, v, BONE, 1);
        ctext(F_BODY, 744, 610, "TAP LOADS     HOLD STORES", BONE, 0.72f);
    } else if (U.keys) {
        rect(SX, SY, SW, SH, bg, 1);
        for (i = 0; i < 8; i++) {
            int k = key_note(i);
            snprintf(nm[i], sizeof nm[i], "%s%d", NOTE[k % 12], k / 12 - 1);
            a[i] = nm[i];
        }
        pads8(a, NULL, pads_held());
        ctext(F_BODY, 744, 566, "L1 R1  OCTAVE     F2  BACK", BONE, 0.85f);
        ctext(F_BODY, 744, 610, S.hold ? "HOLD IS ON: THE KEYS MOVE THE DRONE" : "HOLD IS OFF: A NOTE PER KEY", BONE, 0.72f);
    } else {
        for (i = 0; i < 4; i++)
            knob_draw(i, KX[i], KY[i]);
        ctext(F_LABEL, 744, 384, PAGE[U.page].name, BONE, 1);
        tri(716, 344, 11, 0, BONE, 0.7f);
        tri(772, 344, 11, 1, BONE, 0.7f);
        for (i = 0; i < NPAGE; i++)
            rect(694.5f + 10.0f * (float)i, 402, 7, 7, i == U.page ? ac : BONE, i == U.page ? 1.0f : 0.3f);
        if (U.page >= 6 && U.page <= 8) {           /* a modulator moves its own little weight */
            rect(512, 636, 464, 4, BONE, 0.2f);
            rect(738.0f + 226.0f * eng_mod_value(U.page - 6), 628, 12, 20, ac, 1);
        }
    }

    /* BASIS, SEED and SCAN */
    n = eng_note_now();
    i = n >= 0 ? n : S.basis;
    snprintf(v, sizeof v, "%s", NOTE[i % 12]);
    text(F_HUGE, SX - 4, 588, v, n >= 0 ? BONE : mixc(bg, BONE, 0.55f), 1);
    snprintf(w, sizeof w, "%d", i / 12 - 1);
    text(F_TITLE, SX + text_w(F_HUGE, v) + 2, 588, w, n >= 0 ? BONE : mixc(bg, BONE, 0.55f), 1);
    hz = 440.0f * exp2f(((float)i - 69.0f) / 12.0f);
    snprintf(w, sizeof w, "%s %s  %.*f HZ", NOTE[S.root], SCALE_NAME[scale_now()], hz < 100 ? 1 : 0, (double)hz);
    text(F_SMALL, SX, 634, w, BONE, 0.78f);
    text(F_LABEL, 292, 516, "SEED", BONE, 0.78f);
    snprintf(w, sizeof w, "%03d", (int)*kp(P_SEED));
    rtext(F_VALUE, 468, 518, w, BONE, 1);
    text(F_LABEL, 292, 566, "SCAN", BONE, 0.78f);
    snprintf(w, sizeof w, "%d", (int)(*kp(P_SCAN) / 1.27f + 0.5f));
    rtext(F_VALUE, 468, 568, w, BONE, 1);
    rect(292, 582, 176, 8, BONE, 0.18f);
    rect(292, 582, 176 * cl(eng_live(P_SCAN) / 127.0f, 0, 1), 8, ac, 1);
    wall();
}

void app_learn_draw(int check, int b, float left)
{
    char s[64];
    clear(GLAZE[6].bg);
    text(F_TITLE, 60, 110, check ? "HELLO" : "LEARNING THE BUTTONS", BONE, 1);
    text(F_BODY, 62, 160, check ? "Two presses, to see that they arrive as they should." : "Press each one as it is asked for. This happens once.", BONE, 0.85f);
    ctext(F_BODY, 512, 330, "PRESS", BONE, 0.8f);
    ctext(F_HUGE, 512, 480, BTN_NAME[b], GLAZE[6].ac, 1);
    if (left > 0) {
        snprintf(s, sizeof s, "No such button? Skipped in %d", (int)left + 1);
        ctext(F_BODY, 512, 620, s, BONE, 0.8f);
    }
}
