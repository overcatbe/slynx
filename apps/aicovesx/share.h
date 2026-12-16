/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#ifndef AICOVESX_SHARE_H
#define AICOVESX_SHARE_H

#include "persona.h"

/* a persona as one zip (share.c): Export… for this one, Import… a zip (imported(): its id, to show it) */
void share_on_tell(void (*tell)(const char *text));   /* where it says what happened */
void share_export_open(const Persona *p);
void share_import_open(SxApp *app, void (*imported)(const char *id, void *data), void *data);

#endif
