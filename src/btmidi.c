/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: BLE MIDI as a BlueZ client. One thread: it keeps a list of the devices that offer the MIDI service, connects the
 * one that is wanted, pairs if the device asks for it, and listens to its one characteristic. */
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "btmidi.h"

#define SERVICE "03b80e5a-ede8-4b33-a751-6ce34ec4c700"
#define CHARAC "7772e5db-3868-4112-a1a9-f2669d106bf3"
#define AGENT "/bhrikk/agent"

/* ---------------------------------------------------------------- packets --- */
void bt_parse(const uint8_t *p, int n, int *run, void (*out)(void *, int, int, int), void *u)
{
    int i = 1, need, have = 0, d[2] = {0, 0}, sysex = 0;
    if (n < 2 || !(p[0] & 0x80))
        return;
    while (i < n) {
        if (p[i] & 0x80) {                          /* a timestamp; a status byte may follow it */
            i++;
            if (i >= n)
                break;
            if (p[i] & 0x80) {
                int s = p[i++];
                if (s >= 0xF8)
                    continue;                       /* clock and friends: may come inside a message */
                have = 0;
                sysex = s == 0xF0;
                *run = s < 0xF0 ? s : 0;
            }
            continue;
        }
        if (sysex || !*run) {
            i++;
            continue;
        }
        d[have++] = p[i++];
        need = (*run & 0xE0) == 0xC0 ? 1 : 2;
        if (have == need) {
            out(u, *run, d[0], need == 2 ? d[1] : 0);
            have = 0;
        }
    }
}

/* ----------------------------------------------- what the two threads share --- */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    bt_dev list[BT_MAX];
    int n, look;
    char want[18], name[BT_NAME];                   /* the remembered device */
    char note[64];
    int redo;                                       /* the choice changed */
    char drop[18];                                  /* to be forgotten by BlueZ too */
} sh;
static uint32_t ring[256];
static unsigned rhead, rtail;
static pthread_t th;
static int running;
static volatile int quitting;
static char file[560];

static void post(int st, int d1, int d2)
{
    unsigned h = __atomic_load_n(&rhead, __ATOMIC_RELAXED);
    if (h - __atomic_load_n(&rtail, __ATOMIC_ACQUIRE) >= 256)
        return;
    ring[h & 255] = (uint32_t)st | (uint32_t)d1 << 8 | (uint32_t)d2 << 16;
    __atomic_store_n(&rhead, h + 1, __ATOMIC_RELEASE);
}
int bt_read(int *st, int *d1, int *d2)
{
    unsigned t = __atomic_load_n(&rtail, __ATOMIC_RELAXED);
    uint32_t v;
    if (t == __atomic_load_n(&rhead, __ATOMIC_ACQUIRE))
        return 0;
    v = ring[t & 255];
    __atomic_store_n(&rtail, t + 1, __ATOMIC_RELEASE);
    *st = (int)(v & 255);
    *d1 = (int)(v >> 8 & 127);
    *d2 = (int)(v >> 16 & 127);
    return 1;
}
static void note(const char *s)
{
    pthread_mutex_lock(&mu);
    snprintf(sh.note, sizeof sh.note, "%s", s);
    pthread_mutex_unlock(&mu);
}
static void remember(void)                          /* call with mu held */
{
    FILE *f;
    if (!file[0])
        return;
    if (!sh.want[0]) {
        remove(file);
        return;
    }
    f = fopen(file, "w");
    if (f) {
        fprintf(f, "%s %s\n", sh.want, sh.name);
        fclose(f);
    }
}

/* ----------------------------------------------------------------- libdbus --- */
typedef struct DBusConnection DBusConnection;
typedef struct DBusMessage DBusMessage;
typedef struct { const char *name, *message; unsigned bits; void *pad; } DBusError;
typedef struct { void *room[16]; } DBusIter;        /* more than DBusMessageIter needs */
typedef uint32_t dbool;
#define DBUS_CALLS(X) \
    X(dbool, threads_init_default, (void)) X(void, error_init, (DBusError *)) X(void, error_free, (DBusError *)) \
    X(DBusConnection *, bus_get_private, (int, DBusError *)) X(DBusConnection *, connection_open_private, (const char *, DBusError *)) \
    X(dbool, bus_register, (DBusConnection *, DBusError *)) X(void, bus_add_match, (DBusConnection *, const char *, DBusError *)) \
    X(void, connection_set_exit_on_disconnect, (DBusConnection *, dbool)) X(void, connection_close, (DBusConnection *)) \
    X(void, connection_unref, (DBusConnection *)) X(dbool, connection_read_write, (DBusConnection *, int)) \
    X(DBusMessage *, connection_pop_message, (DBusConnection *)) X(dbool, connection_send, (DBusConnection *, DBusMessage *, uint32_t *)) \
    X(void, connection_flush, (DBusConnection *)) X(uint32_t, message_get_reply_serial, (DBusMessage *)) \
    X(DBusMessage *, connection_send_with_reply_and_block, (DBusConnection *, DBusMessage *, int, DBusError *)) \
    X(DBusMessage *, message_new_method_call, (const char *, const char *, const char *, const char *)) \
    X(DBusMessage *, message_new_method_return, (DBusMessage *)) X(void, message_unref, (DBusMessage *)) \
    X(int, message_get_type, (DBusMessage *)) X(const char *, message_get_error_name, (DBusMessage *)) \
    X(const char *, message_get_path, (DBusMessage *)) X(const char *, message_get_interface, (DBusMessage *)) \
    X(const char *, message_get_member, (DBusMessage *)) \
    X(dbool, message_iter_init, (DBusMessage *, DBusIter *)) X(void, message_iter_init_append, (DBusMessage *, DBusIter *)) \
    X(int, message_iter_get_arg_type, (DBusIter *)) X(void, message_iter_get_basic, (DBusIter *, void *)) \
    X(void, message_iter_recurse, (DBusIter *, DBusIter *)) X(dbool, message_iter_next, (DBusIter *)) \
    X(void, message_iter_get_fixed_array, (DBusIter *, void *, int *)) X(dbool, message_iter_append_basic, (DBusIter *, int, const void *)) \
    X(dbool, message_iter_open_container, (DBusIter *, int, const char *, DBusIter *)) X(dbool, message_iter_close_container, (DBusIter *, DBusIter *))
#define X(r, n, a) static r (*d_##n) a;
DBUS_CALLS(X)
#undef X
static int dbus_load(void)
{
    static void *h;
    if (h)
        return 0;
    h = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    if (!h)
        return -1;
#define X(r, n, a) if (!(*(void **)&d_##n = dlsym(h, "dbus_" #n))) { dlclose(h); h = NULL; return -1; }
    DBUS_CALLS(X)
#undef X
    d_threads_init_default();
    return 0;
}

static DBusConnection *c;

/* a call with no arguments, or with one of the two shapes BlueZ needs here */
static DBusMessage *msg(const char *path, const char *iface, const char *member)
{
    return d_message_new_method_call("org.bluez", path, iface, member);
}
static DBusMessage *block(DBusMessage *m, int ms, char *err, size_t n)     /* sends and frees m; NULL on error */
{
    DBusError e;
    DBusMessage *r;
    d_error_init(&e);
    r = d_connection_send_with_reply_and_block(c, m, ms, &e);
    d_message_unref(m);
    if (err)
        snprintf(err, n, "%s", r ? "" : e.name ? e.name : "?");
    d_error_free(&e);
    return r;
}
static void call(DBusMessage *m, int ms)
{
    DBusMessage *r = block(m, ms, NULL, 0);
    if (r)
        d_message_unref(r);
}
static void set_bool(const char *path, const char *iface, const char *prop, int value)
{
    DBusMessage *m = msg(path, "org.freedesktop.DBus.Properties", "Set");
    DBusIter a, v;
    dbool b = (dbool)value;
    d_message_iter_init_append(m, &a);
    d_message_iter_append_basic(&a, 's', &iface);
    d_message_iter_append_basic(&a, 's', &prop);
    d_message_iter_open_container(&a, 'v', "b", &v);
    d_message_iter_append_basic(&v, 'b', &b);
    d_message_iter_close_container(&a, &v);
    call(m, 3000);
}
static void options(DBusMessage *m, int filter)     /* a{sv}: empty, or the discovery filter */
{
    DBusIter a, d, e, v, s;
    d_message_iter_init_append(m, &a);
    d_message_iter_open_container(&a, 'a', "{sv}", &d);
    if (filter) {
        const char *k = "Transport", *val = "le";
        d_message_iter_open_container(&d, 'e', NULL, &e);
        d_message_iter_append_basic(&e, 's', &k);
        d_message_iter_open_container(&e, 'v', "s", &v);
        d_message_iter_append_basic(&v, 's', &val);
        d_message_iter_close_container(&e, &v);
        d_message_iter_close_container(&d, &e);
        k = "UUIDs";
        val = SERVICE;
        d_message_iter_open_container(&d, 'e', NULL, &e);
        d_message_iter_append_basic(&e, 's', &k);
        d_message_iter_open_container(&e, 'v', "as", &v);
        d_message_iter_open_container(&v, 'a', "s", &s);
        d_message_iter_append_basic(&s, 's', &val);
        d_message_iter_close_container(&v, &s);
        d_message_iter_close_container(&e, &v);
        d_message_iter_close_container(&d, &e);
    }
    d_message_iter_close_container(&a, &d);
}

/* ------------------------------------------------- what BlueZ says is there --- */
typedef struct { char path[128], addr[18], name[BT_NAME]; int midi, connected, paired, resolved; } found;
static struct {
    char adapter[64];
    int powered, discovering;
    found dev[32];
    int n;
    char chr[8][192];                               /* MIDI characteristics */
    int nchr;
} bz;

static void read_props(DBusIter *dict, const char *path, const char *iface, found *f)
{
    DBusIter e, v, s;
    for (; d_message_iter_get_arg_type(dict) == 'e'; d_message_iter_next(dict)) {
        const char *key = "", *str = "";
        dbool b = 0;
        int t;
        d_message_iter_recurse(dict, &e);
        d_message_iter_get_basic(&e, &key);
        d_message_iter_next(&e);
        d_message_iter_recurse(&e, &v);
        t = d_message_iter_get_arg_type(&v);
        if (t == 's')
            d_message_iter_get_basic(&v, &str);
        else if (t == 'b')
            d_message_iter_get_basic(&v, &b);
        if (!strcmp(iface, "org.bluez.Adapter1")) {
            if (!strcmp(key, "Powered"))
                bz.powered = (int)b;
            else if (!strcmp(key, "Discovering"))
                bz.discovering = (int)b;
        } else if (!strcmp(iface, "org.bluez.GattCharacteristic1")) {
            if (!strcmp(key, "UUID") && !strcasecmp(str, CHARAC) && bz.nchr < 8)
                snprintf(bz.chr[bz.nchr++], sizeof bz.chr[0], "%s", path);
        } else if (f) {
            if (!strcmp(key, "Address"))
                snprintf(f->addr, sizeof f->addr, "%s", str);
            else if (!strcmp(key, "Alias"))
                snprintf(f->name, sizeof f->name, "%s", str);
            else if (!strcmp(key, "Connected"))
                f->connected = (int)b;
            else if (!strcmp(key, "Paired"))
                f->paired = (int)b;
            else if (!strcmp(key, "ServicesResolved"))
                f->resolved = (int)b;
            else if (!strcmp(key, "UUIDs") && t == 'a') {
                d_message_iter_recurse(&v, &s);
                for (; d_message_iter_get_arg_type(&s) == 's'; d_message_iter_next(&s)) {
                    d_message_iter_get_basic(&s, &str);
                    if (!strcasecmp(str, SERVICE))
                        f->midi = 1;
                }
            }
        }
    }
}
static int look_around(void)                        /* GetManagedObjects into bz; 0 if BlueZ is not there */
{
    DBusMessage *r = block(msg("/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects"), 3000, NULL, 0);
    DBusIter top, objs, obj, ifs, one, dict;
    memset(&bz, 0, sizeof bz);
    if (!r)
        return 0;
    if (d_message_iter_init(r, &top) && d_message_iter_get_arg_type(&top) == 'a') {
        d_message_iter_recurse(&top, &objs);
        for (; d_message_iter_get_arg_type(&objs) == 'e'; d_message_iter_next(&objs)) {
            const char *path = "", *iface = "";
            found f;
            int is_dev = 0;
            memset(&f, 0, sizeof f);
            d_message_iter_recurse(&objs, &obj);
            d_message_iter_get_basic(&obj, &path);
            d_message_iter_next(&obj);
            d_message_iter_recurse(&obj, &ifs);
            for (; d_message_iter_get_arg_type(&ifs) == 'e'; d_message_iter_next(&ifs)) {
                d_message_iter_recurse(&ifs, &one);
                d_message_iter_get_basic(&one, &iface);
                d_message_iter_next(&one);
                d_message_iter_recurse(&one, &dict);
                if (!strcmp(iface, "org.bluez.Adapter1") && !bz.adapter[0]) {
                    snprintf(bz.adapter, sizeof bz.adapter, "%s", path);
                    read_props(&dict, path, iface, NULL);
                } else if (!strcmp(iface, "org.bluez.Device1")) {
                    is_dev = 1;
                    read_props(&dict, path, iface, &f);
                } else if (!strcmp(iface, "org.bluez.GattCharacteristic1")) {
                    read_props(&dict, path, iface, NULL);
                }
            }
            if (is_dev && bz.n < 32) {
                snprintf(f.path, sizeof f.path, "%s", path);    /* never built from the address: it can change */
                bz.dev[bz.n++] = f;
            }
        }
    }
    d_message_unref(r);
    return 1;
}

/* --------------------------------------------------------- the one we want --- */
static struct {
    char path[128], chr[192];                       /* what we hold; chr set: notes are being listened to */
    uint32_t busy, answered;                        /* a slow call on its way, and the serial of its reply */
    int failed;
    double deadline;
    int pairing, paired_tried, run;
    double since, retry;
    uint32_t held[16][4];                           /* notes down, to lift them if the link goes */
} ln;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static void heard(void *u, int st, int d1, int d2)
{
    int ch = st & 15, k = st & 0xF0;
    (void)u;
    if (k == 0x90 && d2)
        ln.held[ch][d1 >> 5] |= 1u << (d1 & 31);
    else if (k == 0x90 || k == 0x80)
        ln.held[ch][d1 >> 5] &= ~(1u << (d1 & 31));
    post(st, d1, d2);
}
static void lift(void)
{
    int ch, n;
    for (ch = 0; ch < 16; ch++)
        for (n = 0; n < 128; n++)
            if (ln.held[ch][n >> 5] & 1u << (n & 31))
                post(0x80 | ch, n, 0);
    memset(ln.held, 0, sizeof ln.held);
}
static void release(void)                           /* lets go of whatever is held */
{
    lift();
    if (ln.path[0]) {
        if (ln.chr[0])
            call(msg(ln.chr, "org.bluez.GattCharacteristic1", "StopNotify"), 2000);
        call(msg(ln.path, "org.bluez.Device1", "Disconnect"), 3000);
    }
    memset(&ln, 0, sizeof ln);
    note("");
}
static void start(const char *path, const char *member)
{
    DBusMessage *m = msg(path, "org.bluez.Device1", member);
    ln.answered = 0;
    ln.failed = 0;
    if (!d_connection_send(c, m, &ln.busy))
        ln.busy = 0;
    ln.deadline = now() + 30;
    d_message_unref(m);
}
static void follow(const found *f)                  /* one step towards listening to f */
{
    int i;
    size_t l;
    if (ln.busy) {
        if (ln.answered != ln.busy && now() < ln.deadline)
            return;
        if ((ln.answered != ln.busy || ln.failed) && !ln.pairing && !(f && f->connected)) {
            note("COULD NOT CONNECT: IS IT ON AND IN PAIRING MODE?");
            ln.retry = now() + 6;
        } else {
            ln.retry = now() + 1;                   /* time for what it changed to show */
        }
        ln.busy = 0;
        ln.pairing = 0;
    }
    if (!f)
        return;
    if (ln.chr[0]) {
        if (!f->connected) {                        /* gone */
            lift();
            ln.chr[0] = 0;
            ln.paired_tried = 0;
            ln.retry = now() + 2;
            note("CONNECTION LOST");
        }
        return;
    }
    if (ln.busy || now() < ln.retry)
        return;
    snprintf(ln.path, sizeof ln.path, "%s", f->path);
    if (!f->connected) {
        ln.since = 0;
        ln.paired_tried = 0;
        note("CONNECTING");
        start(f->path, "Connect");
        return;
    }
    if (!f->paired && !ln.paired_tried) {           /* many insist; the ones that do not say no and work anyway */
        ln.paired_tried = ln.pairing = 1;
        start(f->path, "Pair");
        return;
    }
    if (!ln.since)
        ln.since = now();
    l = strlen(f->path);
    for (i = 0; i < bz.nchr; i++)
        if (f->resolved && !strncmp(bz.chr[i], f->path, l) && bz.chr[i][l] == '/') {
            char err[96];
            DBusMessage *r, *m = msg(bz.chr[i], "org.bluez.GattCharacteristic1", "ReadValue");
            options(m, 0);                          /* the standard asks the host to read it once */
            call(m, 3000);
            r = block(msg(bz.chr[i], "org.bluez.GattCharacteristic1", "StartNotify"), 5000, err, sizeof err);
            if (!r) {
                fprintf(stderr, "bluetooth: notify: %s\n", err);
                note("IT WILL NOT SEND NOTES: FORGET IT AND PAIR AGAIN");
                ln.retry = now() + 6;
                return;
            }
            d_message_unref(r);
            set_bool(f->path, "org.bluez.Device1", "Trusted", 1);
            snprintf(ln.chr, sizeof ln.chr, "%s", bz.chr[i]);
            ln.run = 0;
            note("");
            pthread_mutex_lock(&mu);
            if (strcmp(sh.want, f->addr) && !sh.redo) {     /* pairing turned a passing address into its own */
                snprintf(sh.want, sizeof sh.want, "%s", f->addr);
                remember();
            }
            pthread_mutex_unlock(&mu);
            return;
        }
    if (now() - ln.since > 12)
        note("CONNECTED, BUT NO MIDI FROM IT");
}

/* ---------------------------------------------------------------- incoming --- */
static void incoming(DBusMessage *m)
{
    const char *path = d_message_get_path(m), *iface = d_message_get_interface(m), *member = d_message_get_member(m);
    int type = d_message_get_type(m);
    DBusIter a, dict, e, v, arr;
    if ((type == 2 || type == 3) && ln.busy && d_message_get_reply_serial(m) == ln.busy) {
        ln.answered = ln.busy;
        ln.failed = type == 3;
        if (ln.failed)
            fprintf(stderr, "bluetooth: %s\n", d_message_get_error_name(m));
        return;
    }
    if (!path || !member)
        return;
    if (type == 1) {                                /* a call to us: the pairing agent. No screen, no keys: just works */
        DBusMessage *r = d_message_new_method_return(m);
        if (r) {
            d_connection_send(c, r, NULL);
            d_message_unref(r);
        }
        return;
    }
    if (type != 4 || !iface || strcmp(member, "PropertiesChanged") || !ln.chr[0] || strcmp(path, ln.chr))
        return;
    if (!d_message_iter_init(m, &a) || !d_message_iter_next(&a) || d_message_iter_get_arg_type(&a) != 'a')
        return;
    d_message_iter_recurse(&a, &dict);
    for (; d_message_iter_get_arg_type(&dict) == 'e'; d_message_iter_next(&dict)) {
        const char *key = "";
        const uint8_t *bytes = NULL;
        int n = 0;
        d_message_iter_recurse(&dict, &e);
        d_message_iter_get_basic(&e, &key);
        d_message_iter_next(&e);
        d_message_iter_recurse(&e, &v);
        if (strcmp(key, "Value") || d_message_iter_get_arg_type(&v) != 'a')
            continue;
        d_message_iter_recurse(&v, &arr);
        if (d_message_iter_get_arg_type(&arr) != 'y')
            continue;
        d_message_iter_get_fixed_array(&arr, &bytes, &n);
        bt_parse(bytes, n, &ln.run, heard, NULL);
    }
}

/* -------------------------------------------------------------- the thread --- */
static int bus_open(void)
{
    DBusError e;
    const char *addr = getenv("BHRIKK_BT_BUS");     /* tests: a bus of their own with a pretend BlueZ on it */
    d_error_init(&e);
    c = addr ? d_connection_open_private(addr, &e) : d_bus_get_private(1 /* system */, &e);
    if (c && addr && !d_bus_register(c, &e)) {
        d_connection_close(c);
        d_connection_unref(c);
        c = NULL;
    }
    d_error_free(&e);
    if (!c)
        return -1;
    d_connection_set_exit_on_disconnect(c, 0);
    d_bus_add_match(c, "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'", NULL);
    return 0;
}
static void agent(void)
{
    DBusMessage *m = msg("/org/bluez", "org.bluez.AgentManager1", "RegisterAgent");
    const char *p = AGENT, *cap = "NoInputNoOutput";
    DBusIter a;
    d_message_iter_init_append(m, &a);
    d_message_iter_append_basic(&a, 'o', &p);
    d_message_iter_append_basic(&a, 's', &cap);
    call(m, 3000);
}
static void publish(const char *want, const char *name)
{
    bt_dev l[BT_MAX];
    int n = 0, i, mine = 0;
    memset(l, 0, sizeof l);
    for (i = 0; i < bz.n && n < BT_MAX; i++) {
        const found *f = &bz.dev[i];
        int is = want[0] && !strcmp(f->addr, want);
        if (!f->midi && !is)
            continue;
        snprintf(l[n].name, BT_NAME, "%s", f->name[0] ? f->name : f->addr);
        snprintf(l[n].addr, sizeof l[n].addr, "%s", f->addr);
        l[n].state = !is ? BT_SEEN : ln.chr[0] ? BT_CONNECTED : BT_CONNECTING;
        mine |= is;
        n++;
    }
    if (want[0] && !mine && n < BT_MAX) {           /* remembered, not in the air */
        snprintf(l[n].name, BT_NAME, "%s", name);
        snprintf(l[n].addr, sizeof l[n].addr, "%s", want);
        l[n++].state = BT_AWAY;
    }
    pthread_mutex_lock(&mu);
    memcpy(sh.list, l, sizeof l);
    sh.n = n;
    pthread_mutex_unlock(&mu);
}
static void *bt_thread(void *u)
{
    double next = 0;
    int registered = 0, scanning = 0;
    (void)u;
    while (!quitting) {
        char want[18], name[BT_NAME], drop[18];
        int look, redo, i, at = -1;
        DBusMessage *m;
        pthread_mutex_lock(&mu);
        snprintf(want, sizeof want, "%s", sh.want);
        snprintf(name, sizeof name, "%s", sh.name);
        snprintf(drop, sizeof drop, "%s", sh.drop);
        look = sh.look;
        redo = sh.redo;
        sh.redo = 0;
        sh.drop[0] = 0;
        pthread_mutex_unlock(&mu);
        if (!c && ((!want[0] && !look) || bus_open())) {    /* nobody asked for Bluetooth: leave it alone */
            if (look)
                note("THERE IS NO BLUETOOTH SERVICE HERE");
            usleep(100000);
            continue;
        }
        if (redo) {
            release();
            next = 0;
        }
        d_connection_read_write(c, 20);
        while ((m = d_connection_pop_message(c))) {
            incoming(m);
            d_message_unref(m);
        }
        if (now() < next && !redo && !drop[0])
            continue;
        next = now() + (ln.chr[0] && !look ? 2.0 : 0.5);
        if (!look_around() || !bz.adapter[0]) {
            registered = scanning = 0;
            lift();
            memset(&ln, 0, sizeof ln);
            publish(want, name);
            note("BLUETOOTH IS OFF: TURN IT ON IN THE HANDHELD'S SETTINGS");
            next = now() + 2;
            continue;
        }
        if (!bz.powered) {
            set_bool(bz.adapter, "org.bluez.Adapter1", "Powered", 1);
            note("TURNING BLUETOOTH ON");
            next = now() + 1;
            continue;
        }
        if (!registered) {
            agent();
            registered = 1;
            note("");
        }
        if (drop[0])
            for (i = 0; i < bz.n; i++)
                if (!strcmp(bz.dev[i].addr, drop)) {
                    const char *p = bz.dev[i].path;
                    DBusIter a;
                    DBusMessage *rm = msg(bz.adapter, "org.bluez.Adapter1", "RemoveDevice");
                    d_message_iter_init_append(rm, &a);
                    d_message_iter_append_basic(&a, 'o', &p);
                    call(rm, 5000);
                    next = 0;
                }
        for (i = 0; i < bz.n; i++)
            if (want[0] && !strcmp(bz.dev[i].addr, want))
                at = i;
        for (i = 0; i < bz.n && at < 0 && want[0] && ln.path[0]; i++)
            if (!strcmp(bz.dev[i].path, ln.path))   /* same device, new address */
                at = i;
        /* search while the screen is open, and when the remembered one has to be found again */
        i = look || (want[0] && at < 0);
        if (i && !scanning) {
            DBusMessage *fm = msg(bz.adapter, "org.bluez.Adapter1", "SetDiscoveryFilter");
            options(fm, 1);
            call(fm, 3000);
            call(msg(bz.adapter, "org.bluez.Adapter1", "StartDiscovery"), 5000);
            scanning = 1;
        } else if (!i && scanning) {
            call(msg(bz.adapter, "org.bluez.Adapter1", "StopDiscovery"), 5000);
            scanning = 0;
        }
        if (want[0])
            follow(at >= 0 ? &bz.dev[at] : NULL);
        publish(at >= 0 ? bz.dev[at].addr : want, name);
    }
    if (c) {
        if (scanning)
            call(msg(bz.adapter, "org.bluez.Adapter1", "StopDiscovery"), 2000);
        release();
        d_connection_close(c);
        d_connection_unref(c);
        c = NULL;
    }
    return NULL;
}

/* --------------------------------------------------------- the screen thread --- */
void bt_init(const char *data_dir)
{
    FILE *f;
    char line[96];
    if (running || dbus_load())
        return;
    pthread_mutex_lock(&mu);
    memset(&sh, 0, sizeof sh);
    snprintf(file, sizeof file, "%s/bluetooth.txt", data_dir);
    f = fopen(file, "r");
    if (f) {
        if (fgets(line, sizeof line, f) && strlen(line) > 18) {
            line[strcspn(line, "\r\n")] = 0;
            snprintf(sh.want, sizeof sh.want, "%.17s", line);
            snprintf(sh.name, sizeof sh.name, "%.39s", line + 18);
        }
        fclose(f);
    }
    pthread_mutex_unlock(&mu);
    quitting = 0;
    running = !pthread_create(&th, NULL, bt_thread, NULL);
}
void bt_stop(void)
{
    if (!running)
        return;
    quitting = 1;
    pthread_join(th, NULL);
    running = 0;
}
void bt_look(int on)
{
    pthread_mutex_lock(&mu);
    sh.look = on;
    pthread_mutex_unlock(&mu);
}
int bt_list(bt_dev *out)
{
    int n;
    pthread_mutex_lock(&mu);
    n = sh.n;
    memcpy(out, sh.list, sizeof sh.list);
    pthread_mutex_unlock(&mu);
    return n;
}
void bt_connect(const char *addr)
{
    int i;
    pthread_mutex_lock(&mu);
    for (i = 0; i < sh.n; i++)
        if (!strcmp(sh.list[i].addr, addr)) {
            snprintf(sh.want, sizeof sh.want, "%s", addr);
            snprintf(sh.name, sizeof sh.name, "%s", sh.list[i].name);
            sh.redo = 1;
            remember();
            break;
        }
    pthread_mutex_unlock(&mu);
}
void bt_forget(const char *addr)
{
    pthread_mutex_lock(&mu);
    snprintf(sh.drop, sizeof sh.drop, "%s", addr);
    if (!strcmp(sh.want, addr)) {
        sh.want[0] = sh.name[0] = 0;
        sh.redo = 1;
        remember();
    }
    pthread_mutex_unlock(&mu);
}
const char *bt_note(void)
{
    static char s[64];
    if (!running)
        return "THERE IS NO BLUETOOTH HERE";
    pthread_mutex_lock(&mu);
    memcpy(s, sh.note, sizeof s);
    pthread_mutex_unlock(&mu);
    return s;
}
int bt_connected(char *name, size_t n)
{
    int i, got = 0;
    pthread_mutex_lock(&mu);
    for (i = 0; i < sh.n; i++)
        if (sh.list[i].state == BT_CONNECTED) {
            snprintf(name, n, "%s", sh.list[i].name);
            got = 1;
        }
    pthread_mutex_unlock(&mu);
    return got;
}
