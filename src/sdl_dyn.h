/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: the few SDL2 calls it makes, looked up in whatever libSDL2 the firmware has. Every handheld firmware ships its own
 * SDL2, patched for its screen, so nothing is linked and nothing is bundled. SDL2's ABI is frozen: these layouts hold. */
#pragma once
#include <stdint.h>

typedef struct { int freq; uint16_t format; uint8_t channels, silence; uint16_t samples, pad; uint32_t size;
                 void (*callback)(void *, uint8_t *, int); void *userdata; } SdlAudioSpec;
typedef union {
    uint32_t type;
    struct { uint32_t type, ts; int32_t which; uint8_t button, state; } jbutton;
    struct { uint32_t type, ts; int32_t which; uint8_t hat, value; } jhat;
    struct { uint32_t type, ts; int32_t which; uint8_t axis, p1, p2, p3; int16_t value; } jaxis;
    struct { uint32_t type, ts; int32_t which; } jdevice;
    struct { uint32_t type, ts, win; uint8_t state, repeat, p1, p2; int32_t scancode, sym; } key;
    uint8_t room[128];
} SdlEvent;
enum { SDLE_QUIT = 0x100, SDLE_KEYDOWN = 0x300, SDLE_KEYUP, SDLE_JAXIS = 0x600, SDLE_JHAT = 0x602, SDLE_JDOWN, SDLE_JUP, SDLE_JADDED };
#define SDL_AUDIO_F32 0x8120
#define SDL_ARGB8888 0x16362004u

#define SDL_CALLS(X) \
    X(int, Init, (uint32_t)) X(void, Quit, (void)) X(const char *, GetError, (void)) X(int, SetHint, (const char *, const char *)) \
    X(void *, CreateWindow, (const char *, int, int, int, int, uint32_t)) X(int, ShowCursor, (int)) \
    X(void *, CreateRenderer, (void *, int, uint32_t)) X(int, RenderSetLogicalSize, (void *, int, int)) \
    X(void *, CreateTexture, (void *, uint32_t, int, int, int)) X(int, UpdateTexture, (void *, const void *, const void *, int)) \
    X(int, RenderClear, (void *)) X(int, RenderCopy, (void *, void *, const void *, const void *)) X(void, RenderPresent, (void *)) \
    X(int, PollEvent, (SdlEvent *)) X(uint32_t, GetTicks, (void)) X(void, Delay, (uint32_t)) \
    X(int, NumJoysticks, (void)) X(void *, JoystickOpen, (int)) X(const char *, JoystickName, (void *)) \
    X(int, JoystickNumButtons, (void *)) X(int, JoystickNumAxes, (void *)) X(int, JoystickNumHats, (void *)) \
    X(uint32_t, OpenAudioDevice, (const char *, int, const SdlAudioSpec *, SdlAudioSpec *, int)) \
    X(void, PauseAudioDevice, (uint32_t, int)) X(void, CloseAudioDevice, (uint32_t)) \
    X(const char *, GetCurrentVideoDriver, (void)) X(const char *, GetCurrentAudioDriver, (void))
#define X(r, n, a) extern r (*SDL_##n) a;
SDL_CALLS(X)
#undef X
int sdl_load(void);                                 /* 0, or -1 with the reason on stderr */
