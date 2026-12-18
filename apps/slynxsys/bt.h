/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Bluetooth through BlueZ on the system bus (bt.c): slynxsys's Network page, slynxbar's Bluetooth
 * widget, slynx-btsend and slynx-power (off at login) each have it compiled in. */
#ifndef SYS_BT_H
#define SYS_BT_H

#include "slynx.h"

#define BT_MAX 64

typedef struct {
    char path[128];                 /* BlueZ's object: /org/bluez/hci0/dev_AA_BB_… */
    char addr[24], name[128], icon[48];
    int paired, connected, trusted, blocked, battery;    /* battery: -1 not told */
    int rssi;                       /* signal; 0 not seen nearby */
} BtDev;

typedef struct {
    int present;                    /* an adapter is there */
    char path[64];
    int powered, discovering, visible;      /* visible: discoverable (others see it) */
} BtAdapter;

/* the bus, watched in the app's loop; changed() whenever BlueZ says something changed, or
 * bluetoothd came or went (NULL: nothing is watched). agent: we answer BlueZ's pairing questions (bt_on_ask; slynxsys only) */
int bt_init(SxApp *app, void (*changed)(void), int agent);
int bt_read(BtAdapter *a, BtDev *out, int max);    /* paired first, then by name; waits for BlueZ */
/* the same without waiting: got() in the loop once BlueZ answered (no answer: no adapter, none) */
typedef void (*BtGot)(const BtAdapter *a, const BtDev *dev, int n);
void bt_read_async(BtGot got);

/* actions; done(ok, why) when BlueZ answers (why: its error, "" none) */
typedef void (*BtDone)(int ok, const char *why);
void bt_power(int on, BtDone done);
void bt_scan(int on, BtDone done);
void bt_connect(const char *path, BtDone done);
void bt_disconnect(const char *path, BtDone done);
void bt_pair(const char *path, BtDone done);
void bt_forget(const char *path, BtDone done);
void bt_trust(const char *path, int on, BtDone done);
void bt_block(const char *path, int on, BtDone done);  /* stays paired, but may not connect */
/* visible to others and open for pairing, for 3 minutes; off: neither */
void bt_visible(int on, BtDone done);

/* the pairing agent's questions, answered by the page later with bt_answer */
enum { BT_ASK_CONFIRM, BT_ASK_PIN, BT_ASK_PASSKEY, BT_ASK_AUTHORIZE, BT_SHOW_PIN, BT_SHOW_PASSKEY };
typedef void (*BtAsk)(int kind, const char *device, const char *code);
void bt_on_ask(BtAsk ask);
void bt_answer(int yes, const char *text);  /* yes/no, and the PIN or passkey when asked for one */

#endif
