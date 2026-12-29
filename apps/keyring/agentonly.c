/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-keyring when slynx is built with -Dkeyring=disabled (an OpenSSL older than 3.2, Slackware
 * 15.0): no keyring at all, only polkit's agent, so slynxsys, millerSX's Open as root, the disks and
 * the guard still have someone to ask for the administrator's password. However it is started
 * (slynx-session starts it as --polkit-only, or as the keyring with --replace), it is the agent;
 * what only the keyring does (--import, --list, --enable …) says so and ends. */
#include "slynx.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AGENT_NAME "org.slynx.PolkitAgent"
int pk_agent_start(SxApp *app);
void pk_agent_stop(void);

static DBusHandlerResult agent_lost(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) bus; (void) data;
    const char *name;
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameLost") &&
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID) && !strcmp(name, AGENT_NAME)) {
        pk_agent_stop();
        exit(0);
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynx-keyring"))
        return 0;
    if (argc == 2 && strcmp(argv[1], "--polkit-only") && strcmp(argv[1], "--replace")) {
        fprintf(stderr, "slynx-keyring: this slynx was built without the keyring (-Dkeyring=disabled): "
                        "only polkit's agent is here\n");
        return 1;
    }
    SxApp *a = sx_open();
    if (!a)
        return 1;                       /* it asks in windows: not without X */
    a->stay = 1;
    DBusError err;
    dbus_error_init(&err);
    DBusConnection *bus = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (!bus) {
        fprintf(stderr, "slynx-keyring: no session bus: %s\n", err.message);
        return 1;
    }
    if (dbus_bus_request_name(bus, AGENT_NAME, DBUS_NAME_FLAG_DO_NOT_QUEUE | DBUS_NAME_FLAG_ALLOW_REPLACEMENT, &err)
        != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
        return 0;                       /* an agent runs already */
    dbus_connection_add_filter(bus, agent_lost, NULL, NULL);
    if (!pk_agent_start(a))
        return 1;
    sx_dbus_watch(a, bus, NULL);
    sx_main(a);
    return 0;
}
