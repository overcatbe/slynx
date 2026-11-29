#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 overcatbe
"""slynx's logo: the lynx of the icon theme with the word "slynx" (Orbitron Bold), for outside the
desktop (README, the website, slides). A slynx logo as a whole.

    python3 tools/icons/logo.py        writes data/logo/slynx-logo.svg (the lynx over the word)
                                       and data/logo/slynx-logo-wide.svg (the word beside it)

The lynx is read from data/icons/slynx/scalable/apps/slynx.svg (drawn by draw.py), so the logo and
the icon never drift apart. Colours: the user's theme (accent #d4ff02, triadic: its second colour)."""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from ttf import Font, text_path  # noqa: E402

ROOT = os.path.join(HERE, '..', '..')
ICON = os.path.join(ROOT, 'data', 'icons', 'slynx', 'scalable', 'apps', 'slynx.svg')
OUT = os.path.join(ROOT, 'data', 'logo')
FONT = Font(os.path.join(HERE, 'Orbitron-Bold.ttf'))
C1, C2 = '#d4ff02', '#02d4ff'


def lynx_path():
    svg = open(ICON).read()
    m = re.search(r'<path d="([^"]+)"', svg)
    if not m:
        sys.exit('logo.py: no lynx in ' + ICON + ' (run draw.py first)')
    return m.group(1)


def gradient(x1, y1, x2, y2):
    return (f'<linearGradient id="g" gradientUnits="userSpaceOnUse" x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}">'
            f'<stop offset="0" stop-color="{C1}"/><stop offset="1" stop-color="{C2}"/></linearGradient>')


def write(name, w, h, body, grad):
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, name), 'w') as f:
        f.write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w * 8}" height="{h * 8}">\n'
                f'  <!-- slynx logo, drawn by tools/icons/logo.py from the icon theme\'s lynx -->\n'
                f'  <defs>{grad}</defs>\n{body}</svg>\n')


def main():
    d = lynx_path()
    lynx = ('  <path d="%s" fill="none" stroke="url(#g)" stroke-width="1.5" stroke-linejoin="miter" '
            'stroke-linecap="square" stroke-miterlimit="10"%s/>\n')
    # stacked: the lynx (32 × 32) over the word
    cap = 7
    _, tw = text_path(FONT, 'slynx', 0, 0, cap)
    w = max(32.0, tw + 4)
    word, _ = text_path(FONT, 'slynx', (w - tw) / 2, 32 + 4 + cap, cap)
    body = lynx % (d, f' transform="translate({(w - 32) / 2:.2f} 0)"') + f'  <path d="{word}" fill="url(#g)"/>\n'
    write('slynx-logo.svg', round(w, 2), 32 + 4 + cap + 2, body, gradient(0, 0, w, 32 + 4 + cap))
    # wide: the lynx, the word beside it
    cap = 12
    word, tw = text_path(FONT, 'slynx', 32 + 4, 16 + cap / 2, cap)
    w = 32 + 4 + tw + 2
    body = lynx % (d, '') + f'  <path d="{word}" fill="url(#g)"/>\n'
    write('slynx-logo-wide.svg', round(w, 2), 32, body, gradient(0, 0, w, 32))
    print('data/logo: slynx-logo.svg, slynx-logo-wide.svg')


if __name__ == '__main__':
    main()
