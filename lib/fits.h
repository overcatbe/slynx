/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* snprintf that says whether it all fit (1), or was cut (0): a path, a name, an address that was cut
 * points at the wrong thing, so it's not used then. dst an array; sx_fitsn for a pointer and its
 * size. Text that's only shown may be cut: "%.*s" says so. On its own (slynx.h includes it), for
 * code built without libslynx too. */
#ifndef SLYNX_FITS_H
#define SLYNX_FITS_H

#include <stdio.h>

#define sx_fits(dst, ...) (snprintf((dst), sizeof (dst), __VA_ARGS__) < (int) sizeof (dst))
#define sx_fitsn(dst, n, ...) (snprintf((dst), (n), __VA_ARGS__) < (int) (n))

#endif
