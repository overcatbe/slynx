/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#ifndef SYS_OVPNDLG_H
#define SYS_OVPNDLG_H
#include "net.h"

/* an OpenVPN connection of slynx-net, all its settings in one window; already open: brought to the front */
void ovpn_dialog_open(const NetConn *c);

#endif
