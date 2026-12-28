/* SPDX-License-Identifier: MPL-2.0 */
#include "presets.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define EXT ".bhrikk"
#define MOST 1000
static char dir[512];
static struct { char name[PRE_ROOM]; int algo; } L[MOST];        /* algo: -2 not looked at yet */
static int n;

/* the knobs in groups, so that a later version can add to the end of one */
static const struct { const char *name; int from, n; } GROUP[4] = {
    {"gen", 0, FK_NPA}, {"verb", FK_NPA, FK_NPV}, {"mod", K_M1, 12}, {"walk", K_WALK, 4}};

static void path_of(char *p, size_t room, const char *name) { snprintf(p, room, "%s/%s" EXT, dir, name); }
void pre_init(const char *d)
{
    snprintf(dir, sizeof dir, "%s", d);
    n = 0;
}
int pre_count(void) { return n; }
const char *pre_name(int i) { return L[i].name; }

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const char *)a), ((const char *)b));    /* the name comes first in the struct */
}
int pre_scan(void)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    n = 0;
    while (d && n < MOST && (e = readdir(d))) {
        size_t l = strlen(e->d_name), x = strlen(EXT);
        if (e->d_name[0] == '.' || l <= x || l - x >= PRE_ROOM || strcasecmp(e->d_name + l - x, EXT))
            continue;                                /* (macOS leaves ._ files on cards) */
        memcpy(L[n].name, e->d_name, l - x);
        L[n].name[l - x] = 0;
        L[n++].algo = -2;
    }
    if (d)
        closedir(d);
    qsort(L, (size_t)n, sizeof L[0], by_name);
    return n;
}
int pre_find(const char *name)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcasecmp(L[i].name, name))
            return i;
    return -1;
}

static int read_it(int i, sound *s)
{
    char p[700], ln[1024];
    FILE *f;
    int j, k, v, algo = -1, head = 0;
    path_of(p, sizeof p, L[i].name);
    f = fopen(p, "r");
    if (!f)
        return -1;
    while (fgets(ln, sizeof ln, f)) {
        if (!strncmp(ln, "bhrikk preset", 13))
            head = 1;
        else if (sscanf(ln, "algo %d", &v) == 1 && v >= 1 && v <= FK_NALGO)
            algo = v - 1;
        else if (s && sscanf(ln, "basis %d", &v) == 1 && v >= 12 && v <= 96)
            s->basis = v;
        else if (s && sscanf(ln, "root %d", &v) == 1 && v >= 0 && v < 12)
            s->root = v;
        for (j = 0; s && j < 4; j++) {
            size_t l = strlen(GROUP[j].name);
            char *c = ln + l, *e;
            if (strncmp(ln, GROUP[j].name, l) || ln[l] != ' ')
                continue;
            for (k = 0; k < GROUP[j].n; k++, c = e) {
                float x = strtof(c, &e);
                if (e == c)
                    break;
                if (x >= 0.0f && x <= 128.0f)
                    s->k[GROUP[j].from + k] = x;
            }
        }
    }
    fclose(f);
    if (!head)
        algo = -1;
    L[i].algo = algo;
    if (s && algo >= 0)
        s->algo = algo;
    return algo < 0 ? -1 : 0;
}
int pre_algo(int i)
{
    if (L[i].algo == -2 && read_it(i, NULL))
        L[i].algo = -1;
    return L[i].algo;
}
int pre_load(int i, sound *s) { return read_it(i, s); }

int pre_save(const char *name, const sound *s)
{
    char p[700], t[700];
    FILE *f;
    int j, k, bad, old = pre_find(name);
    path_of(p, sizeof p, old >= 0 ? L[old].name : name);
    snprintf(t, sizeof t, "%s/.saving", dir);
    f = fopen(t, "w");
    if (!f)
        return -1;
    fprintf(f, "bhrikk preset 1\nalgo %d %s\nbasis %d\nroot %d\n", s->algo + 1, FK_ALGOS[s->algo].name, s->basis, s->root);
    for (j = 0; j < 4; j++) {
        fprintf(f, "%s", GROUP[j].name);
        for (k = 0; k < GROUP[j].n; k++)
            fprintf(f, " %.2f", (double)s->k[GROUP[j].from + k]);
        fputc('\n', f);
    }
    bad = fflush(f) || ferror(f) || fsync(fileno(f));
    bad |= fclose(f) != 0;
    if (bad || rename(t, p)) {                      /* a full card: whatever was there before stays */
        remove(t);
        return -1;
    }
    return 0;
}
int pre_rename(int i, const char *name)
{
    char a[700], b[700];
    int o = pre_find(name);
    if (o >= 0 && o != i)
        return -1;
    path_of(a, sizeof a, L[i].name);
    path_of(b, sizeof b, name);
    return rename(a, b);
}
int pre_delete(int i)
{
    char p[700];
    path_of(p, sizeof p, L[i].name);
    return remove(p);
}
