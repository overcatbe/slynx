/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxsys --askpass PROMPT: ssh's password question in a window of slynx's (askpass.c) */
#ifndef SYS_ASKPASS_H
#define SYS_ASKPASS_H

int askpass_main(int argc, char **argv);    /* main() with --askpass: the answer on stdout, 1 cancelled */

#endif
