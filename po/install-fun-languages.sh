#!/bin/sh
# meson install with -Dfun_languages=true: each fun language's .mo (built and checked in the build
# folder) into LOCALEDIR/<lang>/LC_MESSAGES/slynx.mo, where gettext finds it (DESTDIR for packages)
localedir=$1
built=$2
shift 2
for lang in "$@"; do
    dir="${DESTDIR}${localedir}/${lang}/LC_MESSAGES"
    mkdir -p "$dir" || exit 1
    install -m 0644 "${built}/${lang}.mo" "${dir}/slynx.mo" || exit 1
done
