/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: presets, one sound to a file, as many as the card holds. Plain text, so they can be copied, shared and read. */
#pragma once
#include "engine.h"
#define PRE_NAME 20                                 /* the longest name typed on the handheld */
#define PRE_ROOM 64                                 /* and the longest that is listed (a file from a computer) */

typedef struct { int algo, basis, root; float k[NK]; } sound;

void pre_init(const char *dir);
int pre_scan(void);                                 /* reads the folder again; how many there are */
int pre_count(void);
const char *pre_name(int i);
int pre_algo(int i);                                /* its algorithm, -1 if the file makes no sense (read once, then remembered) */
int pre_find(const char *name);                     /* where it is in the list, -1 if nowhere; upper and lower case are the same */
int pre_load(int i, sound *s);                      /* 0; s holds the defaults for its algorithm: a missing value keeps them */
int pre_save(const char *name, const sound *s);     /* 0; an older one of that name stays whole until the new one is written */
int pre_rename(int i, const char *name);            /* 0, or -1 */
int pre_delete(int i);
