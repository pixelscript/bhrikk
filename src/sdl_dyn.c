/* SPDX-License-Identifier: MPL-2.0 */
#include "sdl_dyn.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#define X(r, n, a) r (*SDL_##n) a;
SDL_CALLS(X)
#undef X
int sdl_load(void)
{
    static const char *const LIB[] = {"libSDL2-2.0.so.0", "libSDL2.so", "libSDL2-2.0.0.dylib", "/opt/homebrew/lib/libSDL2.dylib", "/usr/local/lib/libSDL2.dylib"};
    const char *own = getenv("BHRIKK_SDL");
    void *h = own ? dlopen(own, RTLD_NOW | RTLD_GLOBAL) : NULL;
    unsigned i;
    for (i = 0; !h && i < sizeof LIB / sizeof *LIB; i++)
        h = dlopen(LIB[i], RTLD_NOW | RTLD_GLOBAL);
    if (!h) {
        fprintf(stderr, "no SDL2 found: %s\n", dlerror());
        return -1;
    }
#define X(r, n, a) if (!(*(void **)&SDL_##n = dlsym(h, "SDL_" #n))) { fprintf(stderr, "SDL_" #n " is missing\n"); return -1; }
    SDL_CALLS(X)
#undef X
    return 0;
}
