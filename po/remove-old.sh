#!/bin/sh
# meson install onto a slynx up to 0.6.1: its language files were called de, el, es; now they carry the country
# (de_DE …). Only slynx's own three files go, and their folders when empty. Packages do this by themselves
dir="${DESTDIR}$1"
for lang in de el es; do
    rm -f "${dir}/${lang}/LC_MESSAGES/slynx.mo"
    rmdir "${dir}/${lang}/LC_MESSAGES" "${dir}/${lang}" 2>/dev/null
done
exit 0
