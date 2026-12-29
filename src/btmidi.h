/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: a Bluetooth (BLE) MIDI keyboard or controller, through the firmware's own BlueZ. A thread of its own does the
 * talking; libdbus is looked up when it starts, so without Bluetooth everything else works as before. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define BT_MAX 16
#define BT_NAME 40
enum { BT_SEEN, BT_CONNECTING, BT_CONNECTED, BT_AWAY };
typedef struct { char name[BT_NAME], addr[18]; int state; } bt_dev;

void bt_init(const char *data_dir);                 /* reads which device was last used, and goes after it */
void bt_stop(void);                                 /* lets the device go */
void bt_look(int on);                               /* the screen is open: search for devices */
int bt_list(bt_dev *out);                           /* up to BT_MAX; how many there are */
void bt_connect(const char *addr);                  /* and remember it */
void bt_forget(const char *addr);
const char *bt_note(void);                          /* what is wrong or going on, "" if nothing */
int bt_connected(char *name, size_t n);             /* 1 and its name */
int bt_read(int *st, int *d1, int *d2);             /* screen thread: the next message, 0 if none */

/* one BLE MIDI packet into messages (no sysex); run: the running status, kept between packets */
void bt_parse(const uint8_t *p, int n, int *run, void (*out)(void *u, int st, int d1, int d2), void *u);
