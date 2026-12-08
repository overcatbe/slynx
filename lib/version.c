/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Which slynx this is: the version, where the build comes from (git), when and on what it was built.
 * meson writes it in (sx_build.h at configure, sx_version_git.h at every build); slynxsys shows it
 * (Documentation → About slynx, the sidebar's foot), and --version prints it. The host is the
 * distro and the processor, never the machine's name. */
#include "slynx.h"
#include "sx_build.h"
#include "sx_version_git.h"
#include <stdio.h>
#include <string.h>

const SxVersion *sx_version(void)
{
    static SxVersion v;
    if (!v.version) {
        const char *g = SX_VERSION_GIT;
        v.version = SX_VERSION_NUM;
        v.build = g[0] == 'v' ? g + 1 : g;     /* the tag's v away: "0.1.7-12-g82b773f" */
        v.built = SX_BUILT;
        v.built_on = SX_BUILT_ON;
    }
    return &v;
}

/* the four lines, for a bug report (and --version): in English, whatever slynx speaks, so whoever
 * reads the report can */
void sx_version_text(char *out, size_t n)
{
    const SxVersion *v = sx_version();
    snprintf(out, n, "slynx %s\nBuild: %s\nBuilt: %s\nBuilt on: %s\n", v->version, v->build, v->built, v->built_on);
}
