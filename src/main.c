/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: the handheld around the instrument: window, sound device, buttons (and learning them), USB and Bluetooth MIDI.
 *   bhrikk                          run
 *   bhrikk --shots dir              draw every screen into dir as BMP, without SDL (tests, docs) */
#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "app.h"
#include "btmidi.h"
#include "gfx.h"
#include "sdl_dyn.h"

#define RATE 44100
static char data_dir[512], rec_dir[512], pre_dir[512];
static volatile sig_atomic_t stop;
static void on_signal(int s) { (void)s; stop = 1; }

/* ---------------------------------------------------------------- buttons --- */
typedef struct { char kind; int i, sign; } bind;    /* 'b' button, 'h' hat (sign: its bit), 'a' axis (sign: its direction), 0 none */
/* what the TrimUI firmwares (stock, NextUI, MinUI, CrossMix) report */
static const bind TRIMUI[NBTN] = {
    [B_UP] = {'h', 0, 1}, [B_DOWN] = {'h', 0, 4}, [B_LEFT] = {'h', 0, 8}, [B_RIGHT] = {'h', 0, 2}, [B_A] = {'b', 1, 0}, [B_B] = {'b', 0, 0},
    [B_X] = {'b', 3, 0}, [B_Y] = {'b', 2, 0}, [B_L1] = {'b', 4, 0}, [B_R1] = {'b', 5, 0}, [B_L2] = {'a', 2, 1}, [B_R2] = {'a', 5, 1},
    [B_SELECT] = {'b', 6, 0}, [B_START] = {'b', 7, 0}, [B_MENU] = {'b', 8, 0}, [B_F1] = {'b', 9, 0}, [B_F2] = {'b', 10, 0}};
static bind map[NBTN];
static int is_down[NBTN], centred[8];

static void map_save(void)
{
    char p[600];
    FILE *f;
    int i;
    snprintf(p, sizeof p, "%s/buttons.txt", data_dir);
    f = fopen(p, "w");
    if (!f)
        return;
    for (i = 0; i < NBTN; i++)
        fprintf(f, "%s %c %d %d\n", BTN_NAME[i], map[i].kind ? map[i].kind : '-', map[i].i, map[i].sign);
    fclose(f);
}
static int map_load(void)
{
    char p[600], n[16], k;
    FILE *f;
    int i, a, s, got = 0;
    memcpy(map, TRIMUI, sizeof map);
    snprintf(p, sizeof p, "%s/buttons.txt", data_dir);
    f = fopen(p, "r");
    if (!f)
        return 0;
    while (fscanf(f, "%15s %c %d %d", n, &k, &a, &s) == 4)
        for (i = 0; i < NBTN; i++)
            if (!strcmp(n, BTN_NAME[i])) {
                map[i] = (bind){k == '-' ? 0 : k, a, s};
                got++;
            }
    fclose(f);
    return got == NBTN;
}
/* one raw thing the pad did: button, hat bit or axis direction, down or up */
static void raw(char kind, int i, int sign, int down, float t)
{
    int b;
    for (b = 0; b < NBTN; b++)
        if (map[b].kind == kind && map[b].i == i && map[b].sign == sign && is_down[b] != down) {
            is_down[b] = down;
            app_button(b, down, t);
        }
}
static const struct { int sc, b; } KEYS[] = {       /* on a computer */
    {82, B_UP}, {81, B_DOWN}, {80, B_LEFT}, {79, B_RIGHT}, {15, B_A}, {14, B_B}, {12, B_X}, {13, B_Y}, {20, B_L1}, {8, B_R1},
    {44, B_L2}, {225, B_R2}, {43, B_SELECT}, {40, B_START}, {41, B_MENU}, {9, B_F1}, {10, B_F2}};

static void event(const SdlEvent *e, float t)
{
    int i;
    switch (e->type) {
    case SDLE_QUIT: stop = 1; break;
    case SDLE_KEYDOWN:
    case SDLE_KEYUP:
        if (e->key.repeat)
            break;
        for (i = 0; i < (int)(sizeof KEYS / sizeof *KEYS); i++)
            if (KEYS[i].sc == e->key.scancode && is_down[KEYS[i].b] != (e->type == SDLE_KEYDOWN)) {
                is_down[KEYS[i].b] = e->type == SDLE_KEYDOWN;
                app_button(KEYS[i].b, is_down[KEYS[i].b], t);
            }
        break;
    case SDLE_JDOWN:
    case SDLE_JUP: raw('b', e->jbutton.button, 0, e->type == SDLE_JDOWN, t); break;
    case SDLE_JHAT:
        for (i = 1; i < 16; i <<= 1)                /* lets go first, so a roll over the D-pad is clean */
            if (!(e->jhat.value & i))
                raw('h', e->jhat.hat, i, 0, t);
        for (i = 1; i < 16; i <<= 1)
            if (e->jhat.value & i)
                raw('h', e->jhat.hat, i, 1, t);
        break;
    case SDLE_JAXIS: {
        int a = e->jaxis.axis, v = e->jaxis.value, s;
        for (i = 0; i < NBTN; i++)
            if (map[i].kind == 'a' && map[i].i == a)
                break;
        if (i < NBTN) {
            raw('a', a, 1, v > 16000, t);
            raw('a', a, -1, v < -16000 && v > -32768, t);
            break;
        }
        s = a == 0 ? 0 : a == 1 ? 1 : a == 3 ? 2 : a == 4 ? 3 : -1;     /* an analogue stick, once it has been seen at rest */
        if (s >= 0) {
            float f = (float)v / 32767.0f, m = fabsf(f);
            if (m < 0.12f)
                centred[s] = 1;
            if (centred[s])
                app_stick(s, m < 0.15f ? 0.0f : (f < 0 ? -1.0f : 1.0f) * (m - 0.15f) / 0.85f);
        }
        break;
    }
    case SDLE_JADDED: SDL_JoystickOpen(e->jdevice.which); break;
    default: break;
    }
}

static void *ren, *tex;
static void show(void)
{
    SDL_UpdateTexture(tex, NULL, gfx, GW * 4);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, NULL, NULL);
    SDL_RenderPresent(ren);
}

/* asks for a button and waits for it. 1 got it, 0 skipped (keyboard, or nothing came) */
static int ask(int check, int b, float patience, bind *out)
{
    static int rest[16], seen[16], busy[16];
    uint32_t t0 = SDL_GetTicks();
    SdlEvent e;
    while (!stop) {
        float left = patience - (float)(SDL_GetTicks() - t0) / 1000.0f;
        if (patience > 0 && left <= 0)
            return 0;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDLE_QUIT)
                stop = 1;
            else if (e.type == SDLE_JADDED)
                SDL_JoystickOpen(e.jdevice.which);
            else if (e.type == SDLE_KEYDOWN)
                return 0;
            else if (e.type == SDLE_JDOWN)
                return *out = (bind){'b', e.jbutton.button, 0}, 1;
            else if (e.type == SDLE_JHAT && (e.jhat.value == 1 || e.jhat.value == 2 || e.jhat.value == 4 || e.jhat.value == 8))
                return *out = (bind){'h', e.jhat.hat, e.jhat.value}, 1;
            else if (e.type == SDLE_JAXIS && e.jaxis.axis < 16) {
                int a = e.jaxis.axis, v = e.jaxis.value;
                if (!seen[a]) {                     /* a trigger may rest at the far end */
                    seen[a] = 1;
                    rest[a] = v < -30000 ? v : 0;
                }
                if (busy[a]) {                      /* just learned: wait until it is let go, that is not a press */
                    if (abs(v) < 8000 || v < -30000) {
                        busy[a] = 0;
                        rest[a] = v < -30000 ? v : 0;
                    }
                } else if (abs(v - rest[a]) > 20000 && abs(v) > 16000) {
                    busy[a] = 1;
                    return *out = (bind){'a', a, v > 0 ? 1 : -1}, 1;
                }
            }
        }
        app_learn_draw(check, b, patience > 0 ? left : 0);
        show();
        SDL_Delay(16);
    }
    return 0;
}
static int same(bind a, bind b) { return a.kind == b.kind && a.i == b.i && a.sign == b.sign; }
static void learn(int force)
{
    static const int ORDER[NBTN] = {B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X, B_Y, B_L1, B_R1, B_L2, B_R2, B_SELECT, B_START, B_MENU, B_F1, B_F2};
    bind g;
    int i, j;
    memset(is_down, 0, sizeof is_down);
    if (!force) {                                   /* does this pad speak as a TrimUI does? then there is nothing to learn */
        if (!ask(1, B_A, 0, &g))
            return;                                 /* a keyboard */
        if (same(g, TRIMUI[B_A]) && ask(1, B_MENU, 12, &g) && same(g, TRIMUI[B_MENU])) {
            memcpy(map, TRIMUI, sizeof map);
            map_save();
            return;
        }
    }
    memset(map, 0, sizeof map);
    for (i = 0; i < NBTN && !stop; i++)
        while (ask(0, ORDER[i], i < 4 ? 0 : 9, &g)) {
            for (j = 0; j < i && !same(map[ORDER[j]], g); j++)
                ;
            if (j < i)
                continue;                           /* that one is taken: ask again */
            map[ORDER[i]] = g;
            break;
        }
    if (!stop)
        map_save();
}

/* ------------------------------------------------------------------- MIDI --- */
static int midi_fd = -1, midi_st, midi_d[2], midi_n;
static void midi_poll(float t)
{
    static float next;
    unsigned char b[256];
    ssize_t n, i;
    if (midi_fd < 0) {
        DIR *d;
        struct dirent *e;
        if (t < next)
            return;
        next = t + 2;
        d = opendir("/dev/snd");
        while (d && midi_fd < 0 && (e = readdir(d)))
            if (!strncmp(e->d_name, "midiC", 5)) {
                char p[300];
                snprintf(p, sizeof p, "/dev/snd/%s", e->d_name);
                midi_fd = open(p, O_RDONLY | O_NONBLOCK);
            }
        if (d)
            closedir(d);
        if (midi_fd >= 0)
            app_say("MIDI CONNECTED");
        return;
    }
    while ((n = read(midi_fd, b, sizeof b)) > 0)
        for (i = 0; i < n; i++) {
            if (b[i] >= 0xF8)
                continue;
            if (b[i] & 0x80) {
                midi_st = b[i];
                midi_n = 0;
                continue;
            }
            midi_d[midi_n++] = b[i];
            if ((midi_st & 0xE0) == 0xC0) {         /* program change, pressure: one byte */
                app_midi(midi_st, midi_d[0], 0);
                midi_n = 0;
            } else if (midi_n == 2) {
                if (midi_st < 0xF0)
                    app_midi(midi_st, midi_d[0], midi_d[1]);
                midi_n = 0;
            }
        }
    if (n == 0 || (n < 0 && access("/dev/snd", F_OK)) || (n < 0 && t > next)) {     /* unplugged? */
        struct stat s;
        next = t + 2;
        if (n == 0 || fstat(midi_fd, &s) || s.st_nlink == 0) {
            close(midi_fd);
            midi_fd = -1;
            eng_panic();
        }
    }
}

/* ------------------------------------------------------------------ sound --- */
static uint32_t dev;
static void pull(void *u, uint8_t *out, int bytes)
{
    (void)u;
    eng_render((float *)(void *)out, bytes / 8);
}
static int sound_open(void)
{
    SdlAudioSpec want = {0}, got;
    want.freq = RATE;
    want.format = SDL_AUDIO_F32;
    want.channels = 2;
    want.samples = (uint16_t)app_buffer();
    want.callback = pull;
    if (dev)
        SDL_CloseAudioDevice(dev);
    dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);     /* SDL converts to what the device likes */
    if (!dev) {
        fprintf(stderr, "sound: %s\n", SDL_GetError());
        return -1;
    }
    fprintf(stderr, "sound: %s, %d frames\n", SDL_GetCurrentAudioDriver(), got.samples);
    SDL_PauseAudioDevice(dev, 0);
    return 0;
}

/* -------------------------------------------------- the screens, for a look --- */
static float shot_t;
static void run(float secs)
{
    static float b[2 * 735];
    int i, n = (int)(secs * 60.0f);
    for (i = 0; i < n; i++) {
        shot_t += 1.0f / 60.0f;
        app_tick(shot_t);
        eng_render(b, 735);
        if (i % 2 == 0)
            app_draw(shot_t);
    }
}
static void tap(int b)
{
    app_button(b, 1, shot_t);
    run(0.05f);
    app_button(b, 0, shot_t);
    run(0.05f);
}
static void shot(const char *dir, const char *name)
{
    char p[600];
    app_draw(shot_t);
    snprintf(p, sizeof p, "%s/%s.bmp", dir, name);
    gfx_save(p);
}
static int shots(const char *dir)
{
    int i;
    char n[32];
    snprintf(data_dir, sizeof data_dir, "%s", dir);
    gfx_init();
    eng_init(RATE);
    app_init(dir, dir, dir);
    run(6);
    shot(dir, "main");
    for (i = 1; i < 10; i++) {
        tap(B_RIGHT);
        run(0.3f);
        snprintf(n, sizeof n, "page%d", i);
        shot(dir, n);
    }
    tap(B_RIGHT);
    app_button(B_R2, 1, shot_t);
    run(0.5f);
    shot(dir, "shift");
    app_button(B_R2, 0, shot_t);
    tap(B_F2);
    app_button(B_X, 1, shot_t);
    run(2);
    shot(dir, "keys");
    app_button(B_X, 0, shot_t);
    tap(B_F2);
    tap(B_SELECT);
    tap(B_Y);
    run(1.5f);
    shot(dir, "scenes");
    tap(B_SELECT);
    run(5);
    shot(dir, "scene5");
    for (i = 0; i < 8; i++) {                       /* every factory scene, playing */
        static const int P[8] = {B_LEFT, B_DOWN, B_UP, B_RIGHT, B_Y, B_B, B_X, B_A};
        tap(B_SELECT);
        tap(P[i]);
        tap(B_SELECT);
        run(8);
        snprintf(n, sizeof n, "factory%d", i + 1);
        shot(dir, n);
    }
    tap(B_MENU);
    shot(dir, "menu");
    tap(B_A);
    for (i = 0; i < 12; i++) {                      /* a few presets, to have something in the list */
        tap(B_A);
        if (i == 3)
            shot(dir, "name");
        tap(B_A);
        while (i < 11 && app_presets_row())
            tap(B_UP);
        app_midi(0xC0, i * 5 % 27, 0);
        run(0.2f);
    }
    run(0.3f);
    shot(dir, "presets");
    tap(B_B);
    tap(B_MENU);
    for (i = 0; i < 5; i++)
        tap(B_DOWN);
    tap(B_A);
    shot(dir, "bluetooth");
    tap(B_B);
    tap(B_UP);
    tap(B_UP);
    tap(B_A);
    shot(dir, "help");
    app_learn_draw(0, B_SELECT, 6.2f);
    snprintf(n, sizeof n, "/learn.bmp");
    {
        char p[600];
        snprintf(p, sizeof p, "%s%s", dir, n);
        gfx_save(p);
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *home = getenv("BHRIKK_HOME");
    void *win;
    SdlEvent e;
    uint32_t t0, frame = 0;
    int buf, k;
    if (argc > 2 && !strcmp(argv[1], "--shots"))
        return shots(argv[2]);
    snprintf(data_dir, sizeof data_dir, "%s/data", home ? home : ".");
    snprintf(rec_dir, sizeof rec_dir, "%s/recordings", home ? home : ".");
    mkdir(data_dir, 0755);
    snprintf(pre_dir, sizeof pre_dir, "%s/presets", home ? home : ".");
    mkdir(rec_dir, 0755);
    mkdir(pre_dir, 0755);
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGHUP, on_signal);
    if (sdl_load())
        return 1;
    SDL_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
    SDL_SetHint("SDL_RENDER_SCALE_QUALITY", "1");
    if (SDL_Init(0x10u | 0x20u | 0x200u)) {         /* audio, video, joystick */
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    /* full screen on the handheld; a window on a computer */
    win = SDL_CreateWindow("bhrikk", 0x2FFF0000, 0x2FFF0000, GW, GH, getenv("BHRIKK_WINDOW") ? 0x4u : 0x4u | 0x1001u);
    ren = win ? SDL_CreateRenderer(win, -1, 0x4u) : NULL;       /* vsync */
    if (!ren && win)
        ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) {
        fprintf(stderr, "screen: %s\n", SDL_GetError());
        return 1;
    }
    SDL_RenderSetLogicalSize(ren, GW, GH);          /* other screens: centred, in proportion */
    tex = SDL_CreateTexture(ren, SDL_ARGB8888, 1, GW, GH);
    if (!tex) {
        fprintf(stderr, "texture: %s\n", SDL_GetError());
        return 1;
    }
    SDL_ShowCursor(0);
    for (k = 0; k < SDL_NumJoysticks(); k++) {
        void *j = SDL_JoystickOpen(k);
        if (j)
            fprintf(stderr, "pad %d: %s, %d buttons, %d axes, %d hats\n", k, SDL_JoystickName(j), SDL_JoystickNumButtons(j), SDL_JoystickNumAxes(j), SDL_JoystickNumHats(j));
    }
    fprintf(stderr, "screen: %s\n", SDL_GetCurrentVideoDriver());
    gfx_init();
    if (!map_load() && SDL_NumJoysticks() > 0)
        learn(0);
    if (stop) {
        SDL_Quit();
        return 0;
    }
    eng_init(RATE);
    app_init(data_dir, rec_dir, pre_dir);
    bt_init(data_dir);
    buf = app_buffer();
    if (sound_open())
        app_say("NO SOUND DEVICE");
    t0 = SDL_GetTicks();
    while (!stop && !app_quit()) {
        uint32_t f0 = SDL_GetTicks(), d;
        float t = (float)(f0 - t0) / 1000.0f;
        while (SDL_PollEvent(&e))
            event(&e, t);
        midi_poll(t);
        {
            int st, d1, d2;
            while (bt_read(&st, &d1, &d2))
                app_midi(st, d1, d2);
        }
        app_tick(t);
        app_save(0);
        if (app_wants_learn())
            learn(1);
        if (buf != app_buffer()) {
            buf = app_buffer();
            sound_open();
        }
        if (frame++ % 2 == 0) {                     /* buttons at 60 Hz, the picture at 30: the sound comes first */
            app_draw(t);
            show();
        }
        d = SDL_GetTicks() - f0;
        if (d < 16)
            SDL_Delay(16 - d);
    }
    app_save(1);
    bt_stop();
    rec_stop();
    eng_hold(0);                                    /* out, softly */
    eng_panic();
    SDL_Delay(120);
    if (dev)
        SDL_CloseAudioDevice(dev);
    SDL_Quit();
    return 0;
}
