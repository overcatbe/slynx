#!/bin/sh
# meson install with -Dfun_languages=true: each fun language's .mo (built and checked in the build
# folder) into LOCALEDIR/<lang>/LC_MESSAGES/slynx.mo, where gettext finds it, and its documentation
# (extras/languages/doc/<lang>/*.md) into DOCDIR/<lang>/ (DESTDIR for packages)
localedir=$1
built=$2
docsrc=$3
docdir=$4
shift 4
for lang in "$@"; do
    dir="${DESTDIR}${localedir}/${lang}/LC_MESSAGES"
    mkdir -p "$dir" || exit 1
    install -m 0644 "${built}/${lang}.mo" "${dir}/slynx.mo" || exit 1
    if [ -d "${docsrc}/${lang}" ]; then
        mkdir -p "${DESTDIR}${docdir}/${lang}" || exit 1
        install -m 0644 "${docsrc}/${lang}"/*.md "${DESTDIR}${docdir}/${lang}/" || exit 1
    fi
done
