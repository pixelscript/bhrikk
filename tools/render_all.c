/* SPDX-License-Identifier: MPL-2.0
 * bhrikk: the sound core alone. Renders algorithms to WAV and measures them; also a torture test with random knobs.
 *   render_all out_dir seconds [first last [note]]      render_all --fuzz rounds */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../src/memmap.h"

static void w32(FILE *f, unsigned v) { fwrite(&v, 4, 1, f); }
static void w16(FILE *f, unsigned short v) { fwrite(&v, 2, 1, f); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }

static int fuzz(int rounds)
{
    int a, k, i, b, bad = 0;
    srand(7);
    for (a = 0; a < FK_NALGO; a++)
        for (k = 0; k < rounds; k++) {
            float p[FK_NP], l[128], r[128], pk = 0, jump = 0, last = 0;
            for (i = 0; i < FK_NP; i++)
                p[i] = (float)(rand() % 3 ? rand() % 128 : (rand() & 1) * 127);
            fk_init(mem_map());
            fk_algo(a);
            fk_params(p);
            fk_hold(1);
            fk_note_on(12 + rand() % 96, 100);
            for (b = 0; b < 1000; b++) {
                if (b % 100 == 50) {
                    p[rand() % FK_NP] = (float)(rand() % 128);
                    fk_params(p);
                    fk_mod(rand() % FK_NPA, (float)(rand() % 200 - 100) / 100.0f);
                }
                fk_render(l, r, 128);
                for (i = 0; i < 128; i++) {
                    if (!isfinite(l[i]) || !isfinite(r[i])) { printf("NaN algo %d round %d block %d\n", a + 1, k, b); bad++; b = 99999; break; }
                    if (fabsf(l[i]) > pk) pk = fabsf(l[i]);
                    if (fabsf(l[i] - last) > jump) jump = fabsf(l[i] - last);
                    last = l[i];
                }
            }
            for (i = 0; i < FK_NPA; i++)
                fk_mod(i, 0.0f);
            if (pk > 1.0001f) { printf("over algo %d: %f\n", a + 1, pk); bad++; }
        }
    printf("fuzz: %d rounds each, %d bad\n", rounds, bad);
    return bad != 0;
}

int main(int argc, char **argv)
{
    float secs = argc > 2 ? (float)atof(argv[2]) : 12.0f;
    int a, lo = argc > 4 ? atoi(argv[3]) - 1 : 0, hi = argc > 4 ? atoi(argv[4]) : FK_NALGO;
    if (argc > 2 && !strcmp(argv[1], "--fuzz"))
        return fuzz(atoi(argv[2]));
    for (a = lo; a < hi; a++) {
        char path[256];
        FILE *f;
        int frames = (int)(secs * 44100.0f), done = 0, i;
        double sum = 0, side = 0, mid = 0, pk = 0, dc = 0, t = 0;
        float p[FK_NP], worst = 0;
        snprintf(path, sizeof path, "%s/%02d.wav", argc > 1 ? argv[1] : ".", a + 1);
        f = fopen(path, "wb");
        if (!f)
            return 1;
        fwrite("RIFF", 1, 4, f); w32(f, 36u + (unsigned)frames * 4u); fwrite("WAVEfmt ", 1, 8, f); w32(f, 16); w16(f, 1); w16(f, 2);
        w32(f, 44100); w32(f, 44100 * 4); w16(f, 4); w16(f, 16); fwrite("data", 1, 4, f); w32(f, (unsigned)frames * 4u);
        fk_init(mem_map());
        for (i = 0; i < FK_NP; i++)
            p[i] = i < FK_NPA ? FK_ALGOS[a].init[i] : FK_VERB_INIT[i - FK_NPA];
        fk_algo(a);
        fk_params(p);
        fk_hold(1);
        fk_note_on(argc > 5 ? atoi(argv[5]) : a == 16 || a == 26 ? 31 : 43, 100);
        while (done < frames) {
            float l[128], r[128];
            int n = frames - done < 128 ? frames - done : 128;
            double ts = (double)done / 44100.0, t0, dt;
            p[P_MORPH] = (float)(int)(FK_ALGOS[a].init[P_MORPH] + 30.0 * sin(ts * 0.35));
            p[P_SCAN] = (float)(int)(FK_ALGOS[a].init[P_SCAN] + 20.0 * sin(ts * 0.21 + 1.0));
            if (ts > secs * 0.5) { p[P_WARP] = 100; p[P_FEED] = 104; p[P_CELL] = 76; }
            fk_params(p);
            t0 = now();
            fk_render(l, r, n);
            dt = now() - t0;
            t += dt;
            if (done > 44100 && dt > worst)
                worst = (float)dt;
            for (i = 0; i < n; i++) {
                sum += (double)l[i] * l[i] + (double)r[i] * r[i];
                mid += 0.25 * (l[i] + r[i]) * (l[i] + r[i]);
                side += 0.25 * (l[i] - r[i]) * (l[i] - r[i]);
                dc += l[i];
                if (fabs(l[i]) > pk) pk = fabs(l[i]);
                w16(f, (unsigned short)(short)(l[i] * 32000.0f));
                w16(f, (unsigned short)(short)(r[i] * 32000.0f));
            }
            done += n;
        }
        fclose(f);
        printf("%2d %-16s rms %6.1f dB  peak %4.2f  side/mid %4.2f  dc %+.4f  cpu %5.2f %%\n", a + 1, FK_ALGOS[a].name,
               10.0 * log10(sum / (2.0 * frames) + 1e-12), pk, sqrt(side / (mid + 1e-12)), dc / frames, 100.0 * t / secs);
    }
    return 0;
}
