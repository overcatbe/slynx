#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 overcatbe
"""slynx's icon theme, drawn by this script (handbook/icons.txt, CONTRIBUTING.md).

    python3 tools/icons/draw.py            writes data/icons/slynx/scalable*/

Geometric: a 32 x 32 grid, straight lines, 45-degree cuts, sharp (miter) corners, square line
ends, wide shapes; round only where the thing is round (note heads, the sun, a disc). Letters are
Orbitron Bold's own outlines (SIL Open Font License, OFL-Orbitron.txt), read by ttf.py.
Two weights: scalable/ (stroke 1.5, used up to 48 px) and scalable-light/ (stroke 1.0, from 49 px),
so big icons keep a thin line. The gradient runs from harmony colour 1 into 2 (slynx-1, slynx-2).
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from ttf import Font, text_path  # noqa: E402

ROOT = os.path.join(HERE, '..', '..', 'data', 'icons', 'slynx')
F = Font(os.path.join(HERE, 'Orbitron-Bold.ttf'))


def T(text, cx, base, cap):
    """Orbitron text, centred on cx, baseline at base, capitals cap high: filled path data"""
    _, w = text_path(F, text, 0, 0, cap)
    d, _ = text_path(F, text, cx - w / 2, base, cap)
    return d


def fit(text, width, cap):
    """the cap height that keeps text within width"""
    _, w = text_path(F, text, 0, 0, cap)
    return cap if w <= width else cap * width / w


def circle(cx, cy, r):
    return f'M{cx + r} {cy} A{r} {r} 0 1 1 {cx - r} {cy} A{r} {r} 0 1 1 {cx + r} {cy} Z'


# ---- shapes ---------------------------------------------------------------------------------
FOLDER = 'M3 26 V7 H12 L14.5 9.5 H29 V26 Z M3 13 H29'
FOLDER_OPEN = 'M3 26 V7 H12 L14.5 9.5 H26 V13 M3 26 L7 14 H30 L26 26 Z'
PAGE = 'M7 3 H19 L25 9 V29 H7 Z M19 3 V9 H25'
BOX = 'M16 3 L28 9 V23 L16 29 L4 23 V9 Z M4 9 L16 15 L28 9 M16 15 V29 M10 6 L22 12 V16'
SCREEN = 'M3 6 H29 V26 H3 Z'
TORGUARD = 'M16 3 L28 7 V16 L24 24 L16 29 L8 24 L4 16 V7 Z M11 15 H21 V22 H11 Z M13 15 V12 L14.5 10.5 H17.5 L19 12 V15'
TRASH = 'M5 9 H27 M13 9 V5 H19 V9 M8 9 L9.5 29 H22.5 L24 9'


def label(text, base=25, cap=5.5, width=15):
    """a word on the lower part of a page"""
    return T(text, 16, base, fit(text, width, cap))


def page(text=None, extra=''):
    return (PAGE + extra, label(text)) if text else PAGE + extra


def boxed(letter):
    return (BOX, T(letter, 10, 24.5, 5.5))


LINES = ' M11 14 H21 M11 18 H21 M11 22 H21 M11 26 H17'
CODE = ' M12 15 L9.5 18.5 L12 22 M20 15 L22.5 18.5 L20 22 M17.5 14 L14.5 23'

# ---- places ---------------------------------------------------------------------------------
PLACES = {
    'folder': FOLDER,
    'folder-open': FOLDER_OPEN,
    'folder-documents': FOLDER + ' M12 16 H20 M12 19 H20 M12 22 H17',
    'folder-pictures': FOLDER + ' M10 23 L14 18 L17 21 L19 19 L22 23 Z ' + circle(20.25, 16.5, 1.25),
    'folder-music': FOLDER + ' M14 22.5 V16 L21 15 V21.5 ' + circle(12.5, 22.5, 1.5) + ' ' + circle(19.5, 21.5, 1.5),
    'folder-videos': FOLDER + ' M14 16 L20 19.5 L14 23 Z',
    'folder-download': FOLDER + ' M16 15 V22 M13 19 L16 22 L19 19 M12 24 H20',
    'folder-templates': FOLDER + ' M12 15 H20 V24 H12 Z M12 18 H20 M15 18 V24',
    'folder-publicshare': FOLDER + ' ' + circle(12, 19.5, 1.5) + ' ' + circle(20, 16, 1.5) + ' ' + circle(20, 23, 1.5) + ' M13.4 18.9 L18.6 16.6 M13.4 20.1 L18.6 22.4',
    'folder-remote': FOLDER + ' M10 19 H22 M16 15 V24 M12.5 15.5 L16 15 L19.5 15.5 M12.5 23.5 L16 24 L19.5 23.5',
    'user-home': FOLDER + ' M11 24 V19 L16 15 L21 19 V24 Z M15 24 V21 H17 V24',
    'user-desktop': FOLDER + ' M10 16 H22 V22 H10 Z M14 24 H18',
    'user-trash': TRASH + ' M13 13 V25 M16 13 V25 M19 13 V25',
    'user-trash-full': TRASH + ' M13 13 V25 M16 13 V25 M19 13 V25 M9 9 L11 4 L15 6 M18 6 L22 3 L24 7',
    'user-bookmarks': 'M8 3 H24 V29 L16 22 L8 29 Z',
    'bookmark-new': 'M8 3 H24 V29 L16 22 L8 29 Z M16 8 V16 M12 12 H20',
    'starred': 'M16 3 L19.5 12 H29 L21.5 18 L24.5 28 L16 22 L7.5 28 L10.5 18 L3 12 H12.5 Z',
    'computer': 'M3 6 H29 V22 H3 Z M12 22 L11 27 H21 L20 22 M8 27 H24',
    'drive-harddisk': 'M3 10 L6 7 H26 L29 10 V25 H3 Z M3 19 H29 M22 22 H24 M26 22 H27',
    'drive-removable-media': 'M10 12 H22 V29 H10 Z M12 12 V5 H20 V12 M14 8 H15 M17 8 H18',
    'media-flash': 'M8 3 H20 L24 7 V29 H8 Z M12 3 V8 M15 3 V8 M18 3 V8',
    'drive-optical': circle(16, 16, 13) + ' ' + circle(16, 16, 3) + ' M16 7 A9 9 0 0 1 25 16',
    'network-workgroup': 'M11 4 H21 V11 H11 Z M3 21 H13 V28 H3 Z M19 21 H29 V28 H19 Z M16 11 V16 M8 21 V16 H24 V21',
    'network-server': 'M5 4 H27 V12 H5 Z M5 12 V20 H27 V12 M5 20 V28 H27 V20 M9 8 H11 M9 16 H11 M9 24 H11',
    'document-new': PAGE + ' M16 14 V24 M11 19 H21',
}
EMBLEMS = {
    'emblem-symbolic-link': 'M4 4 H28 V28 H4 Z M11 21 L21 11 M14 11 H21 V18',
}
APPS = {
    # one per slynx program (the .desktop files and the tray ask for these names)
    'slynxterm': SCREEN + ' M3 10 H29 M8 15 L12 18 L8 21 M14 22 H20',
    'slynx-wm': 'M3 5 H29 V27 H3 Z M3 10 H29 M19 7.5 H20 M22.5 7.5 H23.5 M26 7.5 H27',
    'slynxsys': 'M4 9 H28 M4 16 H28 M4 23 H28 M8 7 H12 V11 H8 Z M18 14 H22 V18 H18 Z M12 21 H16 V25 H12 Z',
    # the slynx logo: a lynx head, ear tufts, the cheek ruff, slanted eyes, a nose
    'slynx': 'M5 14 L8 6 L13 11 H19 L24 6 L27 14 L29 21 L23 23 L16 29 L9 23 L3 21 Z M8 6 L7 3 M24 6 L25 3 M9.5 16 L13 17.5 M22.5 16 L19 17.5 M14.5 21 H17.5 L16 22.5 Z',
    # the lynx with a wizard hat (the four squares were Windows' logo)
    'slynxcontrol': 'M5 18 L7 12 L11 15 H21 L25 12 L27 18 L29 23 L23 24 L16 29 L9 24 L3 23 Z M9.5 19.5 L12.5 20.5 M22.5 19.5 L19.5 20.5 M15 23 H17 L16 24 Z M10 12 H22 M11 12 L16 3 L22 6 L19 7 L21 12',
    'slynxnav': 'M5 4 H27 V28 H5 Z M9 10 H19 M9 16 H19 M9 22 H19 M22 14 L24 16 L22 18',
    'slynxview': 'M3 6 H29 V26 H3 Z M3 21 L11 13 L18 20 L22 16 L29 23 ' + circle(22, 11.5, 2.5),   # a picture
    'slynxclip': 'M7 6 H25 V29 H7 Z M12 3 H20 V9 H12 Z M11 15 H21 M11 19 H21 M11 23 H17',          # a clipboard
    'slynxnote': 'M16 3 V6 M9 22 V13 L12 8 H20 L23 13 V22 M5 22 H27 M13 26 H19',
    'slynx-keyring': 'M3 10 H13 V20 H3 Z M6.5 13.5 H9.5 V16.5 H6.5 Z M13 15 H29 M24 15 V19 M28 15 V20',
    'slynx-power': 'M10 8 L5 13 V20 L11 27 H21 L27 20 V13 L22 8 M16 3 V15',
    'slynxlock': 'M6 14 H26 V28 H6 Z M10 14 V8 L13 5 H19 L22 8 V14 M16 19 V23',
    'slynxvault': 'M5 5 H27 V25 H5 Z M9 9 H23 V21 H9 Z M18.5 15 A2.5 2.5 0 1 1 13.5 15 A2.5 2.5 0 1 1 18.5 15 M16 12.5 V11 M8 25 V28 M24 25 V28',
    'slynxbar': SCREEN + ' M3 21 H29 M6 23.5 H8 M10 23.5 H12 M24 23.5 H26',
    'slynxsvg': 'M5 25 L12 9 L20 19 L27 7 M3.5 23.5 H6.5 V26.5 H3.5 Z M10.5 7.5 H13.5 V10.5 H10.5 Z M18.5 17.5 H21.5 V20.5 H18.5 Z M25.5 5.5 H28.5 V8.5 H25.5 Z',
    'millersx': 'M3 5 H29 V27 H3 Z M11.5 5 V27 M20.5 5 V27 M5.5 11 H9 M14 16 H18 M23 21 H26.5',
    'slynxedit': PAGE + ' M11 14 H21 M11 18 H17 M11 22 H21 M11 26 H15 M20 16 V20',
    'slynxmail': 'M3 7 H29 V25 H3 Z M3 7 L16 17 L29 7 M21 19 H26 V22.5 H21 Z',       # an envelope with a stamp
    'slynxnews': 'M3 5 H24 V27 H6 L3 24 Z M24 11 H29 V24 L26 27 H24 M7 9.5 H20 M7 14 H13 V20 H7 Z M16.5 14 H20 M16.5 17 H20 M16.5 20 H20 M7 23.5 H20',   # a newspaper
    'slynxdisk': 'M11 3 H21 V9 M11 3 V9 M14 5 V7 M18 5 V7 M8 9 H24 V29 H8 Z M16 14 V23 M12.5 19.5 L16 23 L19.5 19.5',   # a stick, an arrow onto it
    'slynxcal': 'M4 7 H28 V28 H4 Z M4 13 H28 M10 4 V10 M22 4 V10 M8 17 H11 M14.5 17 H17.5 M21 17 H24 M8 22 H11 M14.5 22 H17.5 M20 20 H25 V25 H20 Z',   # a page of days, one picked
    'edit-select-all': 'M10 8 H22 L27 13 V29 H10 Z M22 8 V13 H27 M5 3 H17 L20 6 M5 3 V24 H10',
    'slynxshot': 'M3 10 V3 H10 M22 3 H29 V10 M29 22 V29 H22 M10 29 H3 V22 M16 10 V22 M10 16 H22',
    # a screen with the record dot in it, the timeline under it (two cuts): record, then cut
    'slynxmedia': ('M3 4 H29 V21 H3 Z M3 27 H29 M10 24.5 V29.5 M21 24.5 V29.5 ' + circle(16, 12.5, 5), circle(16, 12.5, 2.5)),
    # a speech bubble (its tail cut at 45°) with a voice's wave in it
    'aichatsx': 'M4 5 H22 V17 H11 L6 21 V17 H4 Z M22 11 H28 V23 H26 V27 L21 23 H13 V17',      # two speech bubbles
    'slynxvoice': 'M3 4 H29 V21 H13 L8 26 V21 H3 Z M8 11 V14 M11.5 8.5 V16.5 M15 10 V15 M18.5 7 V18 M22 9.5 V15.5 M25 11 V14',
    # a canvas on its easel, a picture on it
    'slynxart': 'M4 6 H28 V22 H4 Z M16 2.5 V6 M11 22 L8 29.5 M21 22 L24 29.5 M4 18.5 L11 12 L17 18 L20 15.5 L28 21 ' + circle(21.5, 10.5, 2),
    'slynxtraffic': 'M11 26 V6 M6 11 L11 6 L16 11 M21 6 V26 M16 21 L21 26 L26 21',
    'slynx-guardd': 'M16 3 L27 7 V16 L16 29 L5 16 V7 Z M11 16 L15 20 L21 12',
}

# ---- other programs in the user's menu: what they do, in our style (never a copy of their logo) ----
GAMEPAD = 'M7 9 H25 L30 21 L26 26 L21 21 H11 L6 26 L2 21 Z'
BROWSER = 'M3 5 H29 V27 H3 Z M3 10 H29 ' + circle(16, 18.5, 6) + ' M10 18.5 H22 M16 12.5 V24.5'


def pad(label):
    return (GAMEPAD, T(label, 16, 17.5, fit(label, 11, 4.5)))


def browser(letter):
    return (BROWSER, T(letter, 7, 8.75, 2.5))


OTHERS = {
    'aicove': ('M8 8 H24 V24 H8 Z M12 8 V4 M16 8 V4 M20 8 V4 M12 24 V28 M16 24 V28 M20 24 V28 M8 12 H4 M8 16 H4 M8 20 H4 M24 12 H28 M24 16 H28 M24 20 H28', T('AI', 16, 19, 5.5)),
    'ark': BOX,
    'org.kde.kalk': 'M7 3 H25 V29 H7 Z M10 6 H22 V11 H10 Z M10 15 H12 M15 15 H17 M20 15 H22 M10 19 H12 M15 19 H17 M20 19 H22 M10 23 H12 M15 23 H17 M20 23 H22',
    'org.xfce.screenshooter': 'M3 9 V3 H9 M23 3 H29 V9 M29 23 V29 H23 M9 29 H3 V23 M10 11 H22 V21 H10 Z',
    'kate': PAGE + ' M11 14 H21 M11 18 H17 M11 22 H15 M21 17 L23 19 L17 25 H15 V23 Z',
    'net.lutris.Lutris': pad('L'),
    'steam': pad('S'),
    'steam_icon_1091500': pad('CP'),
    'steam_icon_1172710': pad('DA'),
    'steam_icon_990080': pad('HL'),
    'steam_icon_1928980': pad('NG'),
    'steam_icon_1286830': pad('SW'),
    'gimp': 'M3 6 H23 V26 H3 Z M3 22 L10 15 L15 20 M29 3 L17 15 L15 19 L19 17 L29 7',
    'krita': 'M4 26 V12 L12 4 H24 L28 8 V18 L22 18 L20 22 L22 26 Z ' + circle(11, 12, 1.5) + ' ' + circle(18, 9, 1.5) + ' ' + circle(23, 13, 1.5) + ' ' + circle(10, 19, 1.5),
    'org.kde.koko': 'M7 3 H29 V21 H7 Z M3 7 V25 H25 M7 17 L13 11 L18 16 L21 13 L29 21',
    'gwenview': 'M3 5 H25 V21 H3 Z M3 18 L9 12 L14 17 L17 14 L22 19 ' + circle(23, 23, 4) + ' M26 26 L29 29',
    'org.xfce.ristretto': 'M3 5 H29 V23 H3 Z M3 19 L10 12 L16 18 L20 14 L29 23 M13 27 L19 27',
    'xpdfIcon': (PAGE, T('PDF', 16, 24, 5)),
    'chromium': circle(16, 16, 12.5) + ' ' + circle(16, 16, 4.5) + ' M16.00 11.50 L27.66 11.50 M12.10 18.25 L6.27 8.15 M19.90 18.25 L14.07 28.35',                                  # its round shape, three blades
    'firefox': circle(16, 17, 7) + ' M16 29.5 A12.5 12.5 0 1 0 7 8.3 L4.5 3.5 L10.5 5.8',   # a globe, the tail around it, an ear
    'filezilla': 'M3 8 H11 L12.5 9.5 H15 V20 H3 Z M17 12 H25 L26.5 13.5 H29 V24 H17 Z M6 25 H14 M11 22 L14 25 L11 28 M26 4 H18 M21 1 L18 4 L21 7',
    'signal-desktop': 'M4 5 H28 V21 H14 L8 27 V21 H4 Z M10 13 H12 M15 13 H17 M20 13 H22',
    'thunderbird': 'M3 7 H29 V25 H3 Z M3 7 L16 17 L29 7',
    'betterbird': 'M3 9 L9 14 H16 V9 L20 5 H24 L27 8 L30 10 L27 12 V18 L19 26 H10 L4 19 Z M10 17 H21 M10 17 L15.5 21 L21 17 M23 9 V9.5',
    'torguard': TORGUARD,
    'audacious': 'M3 5 H29 V27 H3 Z M7 22 V16 M11 22 V11 M15 22 V14 M19 22 V9 M23 22 V13 M7 24 H25',
    'preferences-other': 'M13 3 H19 L20 7 L24 5 L27 8 L25 12 L29 13 V19 L25 20 L27 24 L24 27 L20 25 L19 29 H13 L12 25 L8 27 L5 24 L7 20 L3 19 V13 L7 12 L5 8 L8 5 L12 7 Z M12 12 H20 V20 H12 Z',
    'org.pulseaudio.pavucontrol': 'M4 12 H9 L16 6 V26 L9 20 H4 Z M20 12 L22 16 L20 20 M24 8 L28 16 L24 24',
    'system-file-manager': FOLDER + ' M16 15 L21 17 V20 L16 24 L11 20 V17 Z',
    'gparted': 'M3 9 H29 V23 H3 Z M12 9 V23 M23 9 V23 M3 27 H12 M14 27 H29',
    'org.kde.isoimagewriter': circle(10, 16, 7) + ' ' + circle(10, 16, 1.5) + ' M18 16 H24 M21 13 L24 16 L21 19 M25 11 H30 V21 H25 Z',
    'utilities-system-monitor': SCREEN + ' M3 20 L9 20 L12 12 L16 23 L19 15 L22 20 H29',
    'org.xfce.taskmanager': 'M3 5 H29 V27 H3 Z M7 10 H11 M14 10 H25 M7 16 H11 M14 16 H21 M7 22 H11 M14 22 H18',
    'org.xfce.thunar': FOLDER + ' M10 16 H22 M10 19.5 H22 M10 23 H18',
    'org.xfce.terminal': SCREEN + ' M3 10 H29 M8 15 L12 18 L8 21 M14 22 H20',
    'millerx': 'M3 26 V8 L10 8 L16 16 L22 8 H29 V26 M8 26 V14 L16 24 L24 14 V26',
}

# ---- files ----------------------------------------------------------------------------------
MIME = {
    # text and code
    'text-x-generic': PAGE + LINES,
    'text-plain': PAGE + LINES,
    'text-x-log': page('LOG', ' M11 13 H21 M11 17 H21'),
    'text-markdown': (PAGE + ' M20.5 15 V23 M18 20.5 L20.5 23 L23 20.5', T('M', 13, 23, 6)),
    'text-x-patch': PAGE + ' M11 14 H17 M14 11 V17 M11 22 H17 M20 14 H22 M20 22 H22',
    'text-x-script': PAGE + ' M11 17 L14 20 L11 23 M16 24 H21',
    'application-x-shellscript': PAGE + ' M11 17 L14 20 L11 23 M16 24 H21',
    'text-html': PAGE + CODE,
    'text-xml': page('XML'),
    'application-xml': page('XML'),
    'text-css': page('CSS'),
    'text-csv': page('CSV', ' M11 13 H21 V18 H11 Z M16 13 V18'),
    'application-json': page('{}'),
    'text-x-csrc': page('C'),
    'text-x-chdr': page('H'),
    'text-x-c++src': page('C++'),
    'text-x-python': page('PY'),
    'text-x-javascript': page('JS'),
    'application-javascript': page('JS'),
    'text-x-go': page('GO'),
    'text-rust': page('RS'),
    'text-x-lua': page('LUA'),
    'application-x-php': page('PHP'),
    'text-x-java': page('JAVA'),
    'text-x-csharp': page('C#'),
    'text-x-perl': page('PL'),
    'text-x-ruby': page('RB'),
    'text-x-tex': page('TEX'),
    'text-x-makefile': page('MK'),
    'application-sql': page('SQL'),
    'application-x-object': page('OBJ'),
    # documents
    'application-pdf': (PAGE, T('PDF', 16, 24, 5)),
    'x-office-document': PAGE + LINES,
    'application-vnd.oasis.opendocument.text': page('ODT'),
    'application-msword': page('DOC'),
    'application-rtf': page('RTF'),
    'x-office-spreadsheet': PAGE + ' M10 13 H22 V26 H10 Z M10 17.5 H22 M10 22 H22 M14 13 V26 M18 13 V26',
    'application-vnd.oasis.opendocument.spreadsheet': page('ODS'),
    'x-office-presentation': 'M3 5 H29 V21 H3 Z M16 21 V25 M10 29 L16 25 L22 29 M9 17 V14 M14 17 V11 M19 17 V13 M24 17 V9',
    'application-vnd.oasis.opendocument.presentation': page('ODP'),
    'x-office-drawing': PAGE + ' M11 25 L19 15 L22 18 L14 26 Z M11 25 V26 H14',
    'application-epub+zip': page('EPUB'),
    # pictures, sound, film, fonts
    'image-x-generic': 'M3 6 H29 V26 H3 Z M3 22 L11 14 L17 20 L21 16 L29 24 ' + circle(22.5, 11.5, 2.5),
    'image-svg+xml': page('SVG'),
    'image-x-xcf': page('XCF'),
    'audio-x-generic': 'M12 24 V8 L25 5 V21 M12 12 L25 9 ' + circle(9, 24, 3) + ' ' + circle(22, 21, 3),
    'video-x-generic': 'M3 7 H29 V25 H3 Z M3 11 H29 M3 21 H29 M13 13 L19 16 L13 19 Z',
    'font-x-generic': (SCREEN, T('Aa', 16, 21, 9)),
    'font-ttf': page('TTF'),
    'application-x-font-ttf': page('TTF'),
    'font-otf': page('OTF'),
    # archives (a page with what it is) and packages (the box)
    'application-zip': page('ZIP'),
    # a voice (slynxvoice's .voice.zip): the page with slynxvoice's bubble and wave on it
    'application-x-slynx-voice': PAGE + ' M10 13 H22 V22 H15 L12 25 V22 H10 Z M13 16.5 V18.5 M16 15 V20 M19 16.5 V18.5',
    'application-x-tar': page('TAR'),
    'application-x-compressed-tar': page('TGZ'),
    'application-x-zstd-compressed-tar': page('ZST'),
    'application-gzip': page('GZ'),
    'application-x-xz': page('XZ'),
    'application-x-bzip': page('BZ2'),
    'application-x-7z-compressed': page('7Z'),
    'application-x-rar': page('RAR'),
    'package-x-generic': BOX,
    'application-x-slackware-package': boxed('S'),
    'application-x-deb': boxed('D'),
    'application-x-rpm': boxed('R'),
    'application-x-appimage': boxed('A'),
    'application-x-cd-image': circle(16, 16, 13) + ' ' + circle(16, 16, 3) + ' M16 7 A9 9 0 0 1 25 16',
    'application-x-iso9660-image': circle(16, 16, 13) + ' ' + circle(16, 16, 3) + ' M16 7 A9 9 0 0 1 25 16',
    # programs and the rest
    'application-x-executable': SCREEN + ' M3 10 H29 M8 15 L12 18 L8 21 M14 22 H20',
    'application-x-ms-dos-executable': page('EXE'),
    'application-x-sharedlib': page('LIB'),
    'application-x-desktop': SCREEN + ' M3 10 H29 M12 22 L20 14 M15 14 H20 V19',
    'application-x-sqlite3': 'M6 7 V25 L9 28 H23 L26 25 V7 L23 4 H9 Z M6 7 L9 10 H23 L26 7 M6 13 L9 16 H23 L26 13 M6 19 L9 22 H23 L26 19',
    'application-x-blender': page('3D'),
    'application-x-bittorrent': PAGE + ' M16 12 V24 M12 20 L16 24 L20 20 M12 14 L16 18 L20 14',
    'application-x-partial-download': 'M7 3 H11 M14 3 H19 L25 9 V12 M25 15 V19 M25 22 V29 H21 M18 29 H14 M11 29 H7 V25 M7 22 V18 M7 15 V11 M7 8 V3 M16 13 V24 M12 20 L16 24 L20 20',
    'application-octet-stream': page('BIN'),
    'application-x-generic': PAGE,
    'unknown': (PAGE, T('?', 16, 24, 9)),
}

# ---- common programs other people have: the Icon= names of Slackware's own .desktop files ----
TERM = SCREEN + ' M3 10 H29 M8 15 L12 18 L8 21 M14 22 H20'
CALC = OTHERS['org.kde.kalk']
GEAR = OTHERS['preferences-other']
KEY = 'M3 10 H13 V20 H3 Z M6.5 13.5 H9.5 V16.5 H6.5 Z M13 15 H29 M24 15 V19 M28 15 V20'
BUBBLE = 'M4 5 H28 V21 H14 L8 27 V21 H4 Z'
ENVELOPE = 'M3 7 H29 V25 H3 Z M3 7 L16 17 L29 7 M3 25 L12 16 M29 25 L20 16'
CORNERS = 'M3 9 V3 H9 M23 3 H29 V9 M29 23 V29 H23 M9 29 H3 V23'
CALENDAR = ('M3 6 H29 V28 H3 Z M3 12 H29 M9 3 V9 M23 3 V9 M7 16 H9 M12 16 H14 M17 16 H19 M22 16 H24 '
            'M7 20 H9 M12 20 H14 M17 20 H19 M22 20 H24 M7 24 H9 M12 24 H14 M17 24 H19')
CONTACT = 'M3 6 H29 V26 H3 Z ' + circle(11, 13, 3) + ' M6 22 V20 L8 18 H14 L16 20 V22 M19 12 H26 M19 16 H26 M19 20 H24'
TAG = 'M3 16 L10 7 H29 V25 H10 Z ' + circle(10, 16, 1.5) + ' M19 21 V12 L25 11 V19 ' + circle(17.5, 21, 1.5) + ' ' + circle(23.5, 19, 1.5)
NOTEBOOK = 'M7 3 H25 V29 H7 Z M11 3 V29 M4 8 H8 M4 14 H8 M4 20 H8 M4 26 H8 M15 10 H21 M15 14 H21'
PRINTER = 'M9 10 V3 H23 V10 M3 10 H29 V22 H3 Z M9 18 H23 V29 H9 Z M6 14 H8 M12 22 H20 M12 25.5 H18'
GLASS = 'M9 3 H23 V10 L16 17 L9 10 Z M9 7.5 H23 M16 17 V28 M10 28 H22'
PLAY = 'M16 11 L23 16 L16 21 Z'


def term(letter):
    return (TERM, T(letter, 7, 9.25, 2.5))


def player(letter):
    return (SCREEN + ' ' + PLAY, T(letter, 9.5, 18.5, fit(letter, 7, 5)))


def music(letter):
    return ('M3 5 H29 V27 H3 Z M18 21 V11 L26 9 V19 ' + circle(16.5, 21, 1.5) + ' ' + circle(24.5, 19, 1.5),
            T(letter, 9.5, 18.5, fit(letter, 7, 5)))


def chat(letter):
    return (BUBBLE, T(letter, 16, 16, fit(letter, 14, 6)))


COMMON = {
    # terminals
    'utilities-terminal': TERM,                       # Konsole, rxvt-unicode
    'org.xfce.terminalemulator': TERM,
    'org.gnome.Terminal': TERM,
    'xterm-color_48x48': term('X'),                   # XTerm, UXTerm
    'yakuake': 'M3 3 H29 V19 H3 Z M8 8 L12 11 L8 14 M14 15 H20 M12 23 L16 27 L20 23',
    # files
    'org.kde.dolphin': FOLDER + ' M10 16 H12 M15 16 H22 M10 19.5 H12 M15 19.5 H22 M10 23 H12 M15 23 H19',
    'org.xfce.filemanager': OTHERS['org.xfce.thunar'],
    'kfind': circle(13, 13, 9) + ' M19.5 19.5 L28 28 M9 11 H17 M9 15 H15',
    'krename': ('M3 9 H29 V23 H3 Z M8 12 V20 M6.5 12 H9.5 M6.5 20 H9.5', T('AB', 19.5, 19, 6)),
    'filelight': circle(16, 16, 13) + ' ' + circle(16, 16, 5) + ' M16 3 V11 M29 16 H21 M6.8 25.2 L12.5 19.5',
    'kdf': 'M3 10 L6 7 H26 L29 10 V25 H3 Z M3 19 H29 M7 22 H19',
    'kwikdisk': 'M3 10 L6 7 H26 L29 10 V25 H3 Z M3 19 H29 M7 22 H19',
    'partitionmanager': OTHERS['gparted'],
    # text
    'accessories-text-editor': PAGE + LINES,          # joe, jpico, jmacs, jstar
    'kwrite': PAGE + ' M11 14 H21 M11 18 H15 M21 17 L23 19 L17 25 H15 V23 Z',
    'org.xfce.mousepad': PAGE + ' M11 14 H21 M11 18 H21 M11 22 H16 M19 20 V27 M17.5 20 H20.5 M17.5 27 H20.5',
    'gvim': page('VIM'),
    'emacs': page('EMACS'),
    'org.kde.ghostwriter': MIME['text-markdown'],
    'org.kde.marknote': NOTEBOOK,
    'org.kde.klevernotes': NOTEBOOK,
    'okular': PAGE + ' M11 14 H21 M11 18 H14 ' + circle(18, 21, 4) + ' M21 24 L24 27',
    # calculators, tools
    'accessories-calculator': CALC,                   # KCalc
    'qalculate': CALC,
    'qalculate-qt': CALC,
    'accessories-character-map': ('M3 5 H29 V27 H3 Z M3 12.3 H29 M3 19.6 H29 M11.7 5 V27 M20.3 5 V27', T('A', 16, 18.2, 4)),
    'kcharselect': ('M3 5 H29 V27 H3 Z M3 12.3 H29 M3 19.6 H29 M11.7 5 V27 M20.3 5 V27', T('A', 16, 18.2, 4)),
    'kcolorchooser': 'M20 3 L29 12 L25 14 L18 7 Z M21 10 L10 21 H7 V24 L4 28 L8 25 H11 V22 L22 11',
    'kmplot': 'M5 3 V27 H29 M5 22 L10 17 L14 19 L20 10 L27 6',
    'org.kde.labplot': 'M5 3 V27 H29 M10 27 V20 M15 27 V13 M20 27 V17 M25 27 V8',
    'ktimer': circle(16, 18, 11) + ' M16 11 V18 L21 21 M12 3 H20 M16 3 V7',
    'kalarm': circle(16, 17, 11) + ' M16 11 V17 L20 19 M3 8 L8 3 M29 8 L24 3',
    'kteatime': 'M5 10 H23 V20 L19 26 H9 L5 20 Z M23 13 H27 V19 H23 M10 3 V6 M14 3 V6 M18 3 V6 M4 29 H24',
    'org.kde.kweather': circle(12, 12, 4) + ' M12 3 V5 M3 12 H5 M5.6 5.6 L7 7 M18.4 5.6 L17 7 M10 27 H26 L29 24 V21 L26 18 H22 L19 15 H15 L12 18 H10 L7 21 V24 Z',
    'help-browser': (circle(16, 16, 13), T('?', 16, 21.5, 11)),           # KHelpCenter
    'hwinfo': (circle(16, 16, 13), T('i', 16, 23, 13)),                   # Info Center
    'preferences-system': GEAR,
    'org.xfce.settings.manager': GEAR,
    'xscreensaver': SCREEN + ' M10 11 V15 M8 13 H12 M20 15 V21 M17 18 H23 M12 20 V23 M10.5 21.5 H13.5 M24 10 H25',
    # system watching
    'htop': SCREEN + ' M7 11 H25 M7 15 H19 M7 19 H22 M7 23 H14',
    'btop': SCREEN + ' M3 16 H29 M7 12 L11 9 L15 11 L19 8 L25 11 M7 23 V20 M11 23 V19 M15 23 V21 M19 23 V18 M23 23 V20',
    'utilities-log-viewer': MIME['text-x-log'],       # KSystemLog
    'zenmap': circle(16, 16, 13) + ' ' + circle(16, 16, 8) + ' ' + circle(16, 16, 3) + ' M16 16 L25 7',
    # keys, secrets
    'kleopatra': 'M16 3 L27 7 V16 L16 29 L5 16 V7 Z M9 12.5 H14 V17.5 H9 Z M14 15 H22 M20 15 V18',
    'kgpg': KEY,
    'gpa': KEY,
    'org.kde.kwatchgnupg': PAGE + ' M11 14 H21 M11 18 H21 M11 22 H21',
    'kwalletmanager': 'M3 8 H25 V26 H3 Z M3 8 L21 4 V8 M19 14 H29 V20 H19 Z M22 17 H23',
    'org.kde.keysmith': ('M9 3 H23 V29 H9 Z M14 25 H18', T('2FA', 16, 17.5, fit('2FA', 11, 4))),
    # pictures, painting, screen
    'digikam': 'M3 9 H10 L12 6 H20 L22 9 H29 V26 H3 Z ' + circle(16, 17, 5) + ' M25 12 H26',
    'showfoto': MIME['image-x-generic'],
    'org.geeqie.Geeqie': MIME['image-x-generic'],
    'geeqie': MIME['image-x-generic'],             # its .desktop file asks for this name
    'kolourpaint': 'M5 14 L14 5 L25 16 L16 25 Z M5 14 H25 M27 20 L29 24 L27 26 L25 24 Z',
    'xpaint': 'M4 28 L6 22 L22 6 L26 10 L10 26 Z M19 9 L23 13',
    'spectacle': CORNERS + ' ' + circle(16, 16, 5),
    'simplescreenrecorder': (CORNERS + ' ' + circle(16, 16, 6), circle(16, 16, 2.5)),
    # sound and film
    'mpv': player('M'),
    'mplayer': player('MP'),
    'xine': player('X'),
    'org.kde.haruna': player('H'),
    'dragonplayer': player('D'),
    'elisa': music('E'),
    'amarok': music('A'),
    'juk': music('J'),
    'xmms': music('X'),
    'org.kde.kwave': 'M3 16 H6 L8 10 L10 22 L12 6 L14 26 L16 9 L18 23 L20 12 L22 19 L24 14 L26 16 H29',
    'kdenlive': 'M3 5 H29 V18 H3 Z M13 8.5 L19 11.5 L13 14.5 Z M3 22 H17 V27 H3 Z M20 22 H29 V27 H20 Z',
    'k3b': circle(13, 16, 10) + ' ' + circle(13, 16, 2.5) + ' M26 6 V12 M23 9 H29',
    'easytag': TAG,
    'kid3': TAG,
    'kid3-qt': TAG,
    # web, mail, talk
    'konqueror': browser('K'),
    'falkon': browser('F'),
    'org.xfce.webbrowser': BROWSER,
    'seamonkey-icon': browser('S'),
    'kmail': ENVELOPE,
    'org.xfce.mailreader': ENVELOPE,
    'org.kde.merkuro.mail': ENVELOPE,
    'seamonkey-mail-icon': ENVELOPE,
    'korganizer': CALENDAR,
    'org.kde.merkuro.calendar': CALENDAR,
    'kaddressbook': CONTACT,
    'org.kde.merkuro.contact': CONTACT,
    'io.github.Hexchat': chat('H'),
    'pidgin': chat('P'),
    'org.kde.neochat': chat('N'),
    'konversation': 'M3 4 H21 V15 H11 L7 19 V15 H3 Z M24 10 H29 V24 H25 V28 L21 24 H11 V18',
    'ktorrent': 'M10 4 V16 M5 11 L10 16 L15 11 M22 4 V16 M17 11 L22 16 L27 11 M3 20 V27 H29 V20',
    'org.kde.kget': 'M16 4 V19 M10 13 L16 19 L22 13 M3 20 V27 H29 V20',
    # other machines, phone, printer, bluetooth, wine
    'krdc': 'M3 4 H18 V14 H3 Z M14 18 H29 V28 H14 Z M8 14 V23 H11 M9.5 21.5 L11 23 L9.5 24.5',
    'krfb': SCREEN + ' ' + circle(12, 16, 1.5) + ' ' + circle(20, 12.5, 1.5) + ' ' + circle(20, 19.5, 1.5) + ' M13.4 15.4 L18.6 13.1 M13.4 16.6 L18.6 18.9',
    'kdeconnect': 'M4 5 H20 V19 H4 Z M8 23 H16 M12 19 V23 M22 11 H29 V27 H22 Z M24.5 24 H26.5',
    'printer': PRINTER,
    'cups': PRINTER,
    'blueman': 'M10 10 L22 22 L16 28 V4 L22 10 L10 22',
    'blueman-device': 'M10 10 L22 22 L16 28 V4 L22 10 L10 22',
    'wine': GLASS,
    'winecfg': GLASS,
}


def gear(cx=16, cy=16, r_in=8.5, r_out=12.5, teeth=8, hole=3.5):
    """a gear: square teeth with straight flanks (no rounding but the hole, which is round)"""
    import math
    pts = []
    for k in range(teeth):
        a = 2 * math.pi * k / teeth
        for da, r in ((-0.24, r_in), (-0.16, r_out), (0.16, r_out), (0.24, r_in)):
            pts.append((cx + r * math.cos(a + da), cy + r * math.sin(a + da)))
    d = 'M' + ' L'.join(f'{x:.2f} {y:.2f}' for x, y in pts) + ' Z '
    return d + circle(cx, cy, hole)


# small buttons in a row (a list's row actions: slynxsys → AI), named as
# freedesktop's action icons so other themes have them too
ACTIONS = {
    'media-playback-start': 'M10 6 L24 16 L10 26 Z',
    'media-playback-pause': 'M8 8 H13 V24 H8 Z M19 8 H24 V24 H19 Z',
    'media-playback-stop': 'M9 9 H23 V23 H9 Z',
    'configure': gear(),
    'edit-delete': TRASH + ' M13.5 14 V24 M18.5 14 V24',
    'go-jump': 'M18 4 H28 V14 M28 4 L15 17 M24 19 V28 H4 V8 H13',     # open it (a page, a window)
    'list-add': 'M16 5 V27 M5 16 H27',
    'view-reveal': 'M3 16 L10 9 H22 L29 16 L22 23 H10 Z M16 12 L20 16 L16 20 L12 16 Z',    # show
    'dialog-password': 'M3 11 H13 V21 H3 Z M6.5 14.5 H9.5 V17.5 H6.5 Z M13 16 H29 M24 16 V21 M28 16 V20',  # copy password
    'avatar-default': circle(16, 10, 5) + ' M5 29 V24 L10 18 H22 L27 24 V29',          # copy user (a head is round)
    'document-edit': 'M5 27 L7 20 L20 7 L25 12 L12 25 Z M17 10 L22 15 M7 20 L12 25',
    'document-save': 'M16 4 V20 M10 14 L16 20 L22 14 M5 21 V27 H27 V21',                              # save a picture: down, into a tray
    'dialog-information': 'M4 4 H28 V28 H4 Z M16 14 V23 M16 9 V10',                     # details
    'view-refresh': 'M5 15 V9 H25 M21 5 L25 9 L21 13 M27 17 V23 H7 M11 19 L7 23 L11 27',  # sync, restart
    'text-x-log': PAGE + LINES,                                                         # a log
    'action-unavailable': circle(16, 16, 12) + ' M7.5 7.5 L24.5 24.5',                  # block (round: a sign)
    'network-connect': 'M11 3 V9 M21 3 V9 M7 9 H25 V16 L19 22 H13 L7 16 Z M16 22 V29',  # a plug
    'network-disconnect': 'M11 3 V9 M21 3 V9 M7 9 H25 V16 L19 22 H13 L7 16 Z M16 22 V29 M4 28 L28 4',
    'system-suspend': 'M20 4 A12 12 0 1 0 28 20 A10.5 10.5 0 0 1 20 4 Z',                  # a moon
    'system-reboot': 'M26 8 V14 H20 M25.5 13.5 A10.5 10.5 0 1 0 26.5 17',                  # round again
    'system-shutdown': 'M16 3 V14 M10 7 A11 11 0 1 0 22 7',                             # on at boot (round)
    'appointment-soon': circle(16, 16, 12) + ' M16 9 V16 H22',                          # a clock: jobs (round)
    'edit-undo': 'M11 5 L5 11 L11 17 M5 11 H20 Q27 11 27 18 Q27 25 20 25 H11',        # back: an arrow that turns round
    'edit-redo': 'M21 5 L27 11 L21 17 M27 11 H12 Q5 11 5 18 Q5 25 12 25 H21',
    # slynxmedia: a razor blade, aslant, its slot in the middle
    'slynx-razor': 'M4.0 18.1 L18.1 4.0 L20.2 6.1 L22.4 4.0 L28.0 9.6 L25.9 11.8 L28.0 13.9 L13.9 28.0 L11.8 25.9 L9.6 28.0 L4.0 22.4 L6.1 20.2 Z M10.3 20.2 L13.2 17.4 L11.8 16.0 L16.0 11.8 L17.4 13.2 L20.2 10.3 L21.7 11.8 L18.8 14.6 L20.2 16.0 L16.0 20.2 L14.6 18.8 L11.8 21.7 Z',
    'edit-copy': 'M11 10 H27 V29 H11 Z M6 23 V3 H21 V7',                               # copy: two pages
    'window-close': 'M8 8 L24 24 M24 8 L8 24',                                          # close, gone now: ×
    'starred': 'M' + ' L'.join(f'{16 + (12 if i % 2 == 0 else 5) * math.sin(i * math.pi / 5):.2f} '
                               f'{17 - (12 if i % 2 == 0 else 5) * math.cos(i * math.pi / 5):.2f}'
                               for i in range(10)) + ' Z',                                      # keep: a star
    'rating-up': 'M4 14 H9 V28 H4 Z M9 15 L15 4 H18 V12 H27 V17 L24 28 H9',            # good: a thumb up
    'rating-down': 'M4 18 H9 V4 H4 Z M9 17 L15 28 H18 V20 H27 V15 L24 4 H9',           # bad: a thumb down
    'audio-volume-high': 'M4 12 H10 L17 6 V26 L10 20 H4 Z M21 11 Q24 16 21 21 M24.5 7.5 Q30 16 24.5 24.5',  # listen: a speaker, two waves
    'system-run': 'M16 3 L23 10 V18 L28 29 H4 L9 18 V10 Z M12 12 L16 9 L20 12 V18 L16 21 L12 18 Z M14 15 H15 M17 15 H18',  # an agent: hood, cloak, eyes in the shadow
    # a file manager's toolbar (millerSX)
    'go-up': 'M16 27 V6 M7 15 L16 6 L25 15',                                            # the folder above
    'edit-find': circle(13, 13, 8) + ' M19 19 L27 27',                                  # search (a lens is round)
    'open-menu': 'M5 9 H27 M5 16 H27 M5 23 H27',                                        # the menu, ≡
    'view-left-close': 'M4 5 V27 M8 5 V27 M13 5 H28 V27 H13 Z M24 16 H17 M20 12 L16 16 L20 20',  # fold: two folded, an arrow into them
    # by chance (a name, a colour): a die, five; freedesktop's "random", so other themes have one
    'media-playlist-shuffle': 'M5 5 H27 V27 H5 Z' + ''.join(f' M{x} {y} h3 v3 h-3 Z' for x, y in
                                                            ((9, 9), (20, 9), (14.5, 14.5), (9, 20), (20, 20))),
}


def grid3(x0=5, y0=5, size=5, gap=3.5):
    """nine small squares, three by three"""
    d = ''
    for r in range(3):
        for c in range(3):
            x, y = x0 + c * (size + gap), y0 + r * (size + gap)
            d += f'M{x} {y} H{x + size} V{y + size} H{x} Z '
    return d.strip()


# slynxsys' places: its sidebar and the pages in a group's column ("so that it's
# clear those are tabs"), one family, named after the page
NAV = {
    'slynxsys-appearance': 'M4 4 H14 V14 H4 Z M11 11 H21 V21 H11 Z M18 18 H28 V28 H18 Z',      # colours in harmony
    'slynxsys-programs': grid3(),
    'slynxsys-system': 'M9 9 H23 V23 H9 Z M13 13 H19 V19 H13 Z M12 4 V9 M16 4 V9 M20 4 V9 M12 23 V28 M16 23 V28 M20 23 V28 '
                       'M4 12 H9 M4 16 H9 M4 20 H9 M23 12 H28 M23 16 H28 M23 20 H28',            # a chip
    'slynxsys-tools': 'M20 4 H24 L21 7 V11 H25 L28 8 V12 L24 16 H19 L7 28 L4 25 L16 13 V8 Z',   # a wrench
    'slynxsys-ai': 'M14 4 L17 13 L26 16 L17 19 L14 28 L11 19 L2 16 L11 13 Z M25 3 V9 M22 6 H28',  # a spark
    'slynxsys-security': 'M16 3 L27 7 V15 L16 29 L5 15 V7 Z M11 15 L15 19 L22 11',             # a shield
    'slynxsys-server': 'M4 4 H28 V11 H4 Z M4 13 H28 V20 H4 Z M4 22 H28 V28 H4 Z M8 7.5 H11 M8 16.5 H11 M8 25 H11',
    'slynxsys-documentation': 'M16 7 L4 4 V25 L16 28 L28 25 V4 Z M16 7 V28',                     # a book
    'slynxsys-input': 'M3 9 H29 V24 H3 Z M7 13 H9 M12 13 H14 M17 13 H19 M22 13 H25 M7 17 H9 M12 17 H14 M17 17 H19 '
                      'M22 17 H25 M10 21 H22',                                                    # a keyboard
    'slynxsys-sound': 'M4 12 H10 L17 6 V26 L10 20 H4 Z M21 12 L23 16 L21 20 M25 8 L28 16 L25 24',  # a speaker
    'slynxsys-network': 'M3 12 L16 4 L29 12 M8 17 L16 12 L24 17 M12 22 L16 19.5 L20 22 M15 26 H17',
    'slynxsys-power': 'M10 8 L5 13 V20 L11 27 H21 L27 20 V13 L22 8 M16 3 V15',  # the power symbol (a battery looked wrong on a desktop)
    'slynxsys-hardware': 'M3 10 H29 V20 H3 Z M7 13 H11 V17 H7 Z M14 13 H18 V17 H14 Z M21 13 H25 V17 H21 Z '
                         'M6 20 V24 M10 20 V24 M14 20 V24 M18 20 V24 M22 20 V24 M26 20 V24',      # a memory stick
    'slynxsys-disks': 'M14 18 V6 A12 12 0 1 0 26 18 Z M18 14 V3 A11 11 0 0 1 29 14 Z',           # a cake, a slice out
    'slynxsys-sensors': 'M13 18.5 V5 H19 V18.5 ' + circle(16, 23, 5.5) + ' M16 9 V23 M21 8 H24 M21 12 H24 M21 16 H24',
    'slynxsys-startup': 'M16 3 L22 9 V20 H10 V9 Z M10 15 L5 21 V25 L10 21 M22 15 L27 21 V25 L22 21 M13 24 L16 29 '
                        'L19 24 M14 11 H18 V14 H14 Z',                                            # a rocket
    'slynxsys-web': circle(16, 16, 12) + ' M4 16 H28 M7 9.5 H25 M7 22.5 H25 M16 4 L11 16 L16 28 L21 16 Z',
    'slynxsys-wireguard': 'M3 28 V14 L10 6 H22 L29 14 V28 M9 28 V17 L13 12 H19 L23 17 V28 M3 28 H29',  # a tunnel
    'slynxsys-remote': 'M3 5 H29 V22 H3 Z M11 27 H21 M16 22 V27 M10 18 L20 9 M14 9 H20 V15',      # a screen, out
}


# the menu's categories (slynxnav, with its icons switched on), named as freedesktop names them so
# other programs find them too; AI and Settings use their slynxsys page's (spark, gear)
CATS = {
    'applications-accessories': 'M6 26 L8 20 L22 6 L26 10 L12 24 Z M19 9 L23 13 M8 20 L12 24',          # a pencil
    'applications-development': 'M11 9 L4 16 L11 23 M21 9 L28 16 L21 23 M18 6 L14 26',                  # < / >
    'applications-education': 'M2 12 L16 6 L30 12 L16 18 Z M8 15 V22 L16 26 L24 22 V15 M28 13 V20',     # a cap
    'applications-games': 'M6 10 H26 L29 22 L25 25 L21 20 H11 L7 25 L3 22 Z M9 15 H14 M11.5 12.5 V17.5 '
                          'M20 14 H21 M23 17 H24',                                                     # a gamepad
    'applications-graphics': 'M3 6 H29 V26 H3 Z M3 22 L11 14 L17 20 L21 16 L29 24 ' + circle(22, 11, 2.5),  # a picture
    'applications-internet': NAV['slynxsys-web'],                                                     # the globe
    'applications-multimedia': 'M4 6 H28 V26 H4 Z M8 6 V26 M24 6 V26 M4 11 H8 M4 16 H8 M4 21 H8 M24 11 H28 '
                               'M24 16 H28 M24 21 H28 M13 12 L19 16 L13 20 Z',                       # a film strip
    'applications-office': 'M3 10 H29 V27 H3 Z M11 10 V6 H21 V10 M3 17 H29 M14 15 H18 V19 H14 Z',     # a briefcase
    'applications-science': 'M12 4 H20 M13 4 V12 L5 26 H27 L19 12 V4 M9 19 H23',                       # a flask
    'applications-system': NAV['slynxsys-system'],                                                    # the chip
    'applications-other': 'M5 9 H27 V27 H5 Z M5 9 L9 5 H23 L27 9 M12 15 H20',                           # a box
    'applications-ai': NAV['slynxsys-ai'],                                                            # the spark
}


# slynxbar's status (status/, names of our own so no other program takes them for its own): what
# isn't lit is drawn faint (Wi-Fi bars, sound waves); the battery's cells filled; low: the theme's
# danger colour. The bar loads only ours, so it looks the same with any icon theme.
WIFI = ['M15 26 H17', 'M12 22 L16 19.5 L20 22', 'M8 17 L16 12 L24 17', 'M3 12 L16 4 L29 12']   # dot … outer
PLUG = 'M11 3 V9 M21 3 V9 M7 9 H25 V16 L19 22 H13 L7 16 Z M16 22 V29'
# a cable connection: three computers joined (as network-workgroup; a plug looked like power);
# with a VPN the lock takes the place of the one bottom right
WIRED = 'M11 4 H21 V11 H11 Z M3 21 H13 V28 H3 Z M19 21 H29 V28 H19 Z M16 11 V16 M8 21 V16 H24 V21'
WIRED_LOCKED = 'M11 4 H21 V11 H11 Z M3 21 H13 V28 H3 Z M16 11 V16 M8 21 V16 H25.5 V20'
LOCK = 'M21 24 H30 V30 H21 Z M23 24 V21.5 L24.5 20 H26.5 L28 21.5 V24'
SPEAKER = 'M4 12 H10 L17 6 V26 L10 20 H4 Z'
WAVES = ['M20.5 13 L22 16 L20.5 19', 'M23.5 10 L26 16 L23.5 22', 'M26.5 7 L29.5 16 L26.5 25']
BODY = 'M3 13 H26 V25 H3 Z M26 17 H29 V21 H26'
CELLS = [f'M{5.5 + i * 5.05:g} 15.5 H{9.3 + i * 5.05:g} V22.5 H{5.5 + i * 5.05:g} Z' for i in range(4)]
BOLT = 'M18 2 L13.5 7 H18.5 L14 11.5'
PLUG_TOP = 'M13 7 H19 V10.5 H13 Z M14.5 4 V7 M17.5 4 V7'
NOTE = 'M12 24 V8 L25 5 V21 M12 12 L25 9 ' + circle(9, 24, 3) + ' ' + circle(22, 21, 3)
# Bluetooth's rune (ᛒ); connected: a dot either side of it
RUNE = 'M9 10 L23 22 L16 28 V4 L23 10 L9 22'
RUNE_DOTS = 'M4.5 16 H4.6 M27.4 16 H27.5'



def cloud(dx=0, dy=0):
    """one geometric cloud (its base at y 22 when not moved), so every weather icon has the same"""
    pts = [(7, 22), (25, 22), (29, 18), (29, 15), (26, 12), (23, 12), (20, 7), (13, 7), (9, 12), (9, 14), (7, 14), (3, 18)]
    return 'M' + ' L'.join(f'{x + dx} {y + dy}' for x, y in pts) + ' Z'


def sun(cx, cy, r, ray):
    rays = ''
    for k in range(8):
        a = k * 3.14159265 / 4
        x1, y1 = cx + (r + 2) * math.cos(a), cy + (r + 2) * math.sin(a)
        x2, y2 = cx + (r + 2 + ray) * math.cos(a), cy + (r + 2 + ray) * math.sin(a)
        rays += f' M{x1:.2f} {y1:.2f} L{x2:.2f} {y2:.2f}'
    return circle(cx, cy, r) + rays


def flake(cx, cy, r):
    return (f' M{cx} {cy - r} V{cy + r} M{cx - r * 0.87:.2f} {cy - r / 2} L{cx + r * 0.87:.2f} {cy + r / 2}'
            f' M{cx - r * 0.87:.2f} {cy + r / 2} L{cx + r * 0.87:.2f} {cy - r / 2}')

# ---- more icons to choose (slynxsys → slynxnav → Your menu → Icon…):
# useful categories, funny ones, weather, sport, music, nature, animals, the fun languages' and
# Wienerisch; in groups, as the chooser shows them ----
MORE = [
 ('Useful', {
  'cat-music': 'M11 24 V9 L25 6 V21 M11 13 L25 10 ' + circle(8.5, 24, 2.5) + ' ' + circle(22.5, 21, 2.5),
  'cat-video': 'M4 11 H28 V27 H4 Z M4 11 L6 5 H28 V11 M10 5 L8 11 M16 5 L14 11 M22 5 L20 11 M14 15 L20 19 L14 23 Z',
  'cat-photos': 'M3 10 H10 L12 6 H20 L22 10 H29 V26 H3 Z M24 13 H26 ' + circle(16, 18, 5),
  'cat-chat': 'M3 5 H21 V16 H11 L7 20 V16 H3 Z M24 10 H29 V22 H25 V26 L21 22 H13 V19',
  'cat-mail': 'M3 7 H29 V25 H3 Z M3 7 L16 17 L29 7',
  'cat-writing': 'M5 4 H18 L23 9 V28 H5 Z M9 13 H16 M9 17 H13 M13 26 L14 22 L27 9 L30 12 L17 25 Z',
  'cat-money': 'M3 9 H29 V23 H3 Z M7 13 V19 M25 13 V19 ' + circle(16, 16, 4),
  'cat-books': 'M5 5 H11 V27 H5 Z M11 8 H17 V27 H11 Z M19 6 L24 5 L28 26 L23 27 Z M3 27 H29',
  'cat-calendar': 'M4 7 H28 V28 H4 Z M4 13 H28 M10 4 V9 M22 4 V9 M9 18 H11 M15 18 H17 M21 18 H23 M9 23 H11 M15 23 H17',
  'cat-weather': 'M11 3 V5 M3 11 H5 M5.5 5.5 L7 7 M16.5 5.5 L15 7 ' + circle(11, 11, 3.5) +
                 ' M8 27 H24 L28 23 V20 L25 17 H21 L18 14 H14 L11 17 V20 L7 23 Z',
  'cat-maps': 'M16 29 L8.5 17.5 A9 9 0 1 1 23.5 17.5 Z ' + circle(16, 12, 3),
  'cat-virtual': 'M3 5 H29 V27 H3 Z M3 10 H29 M8 14 H24 V24 H8 Z M8 17 H24',
  'cat-retro': 'M7 4 H25 V20 L27 22 V28 H5 V22 L7 20 Z M10 8 H22 V16 H10 Z M9 25 V28 M13 25 V28 M17 25 V28 M21 25 V28',
  'cat-3d': 'M16 3 L28 9 V23 L16 29 L4 23 V9 Z M4 9 L16 15 L28 9 M16 15 V29',
  'cat-fonts': ('M4 28 H28', T('Aa', 16, 23, fit('Aa', 22, 14))),
  'cat-backup': 'M3 18 H29 V28 H3 Z M22 23 H24 M16 15 V3 M11 8 L16 3 L21 8',
  'cat-cloud': 'M7 25 H25 L29 21 V17 L25 13 H22 L19 8 H13 L9 13 V16 H7 L3 20 V22 Z',
  'cat-kids': ('M4 17 H14 V28 H4 Z M18 17 H28 V28 H18 Z M11 5 H21 V16 H11 Z',
               T('A', 9, 25.5, 5.5) + ' ' + T('B', 23, 25.5, 5.5) + ' ' + T('C', 16, 13.5, 5.5)),
 }),
 ('Funny', {
  'fun-lynx-paw': circle(16, 21, 6.5) + ' ' + circle(7.5, 13, 2.5) + ' ' + circle(12.5, 7.5, 2.5) + ' ' +
                  circle(19.5, 7.5, 2.5) + ' ' + circle(24.5, 13, 2.5),
  'fun-rubber-duck': 'M5 18 H13 L15 16 V12 L13 9 V6 L16 3 H21 L23 5 H28 L25 8 L22 10 V14 H26 L29 17 L27 24 L22 28 H10 L5 23 Z M19 6 H20',
  'fun-coffee': 'M6 11 H22 V22 L19 26 H9 L6 22 Z M22 13 H26 V18 L22 20 M4 29 H24 M11 4 L12 7 M15 4 L16 7',
  'fun-rocket': 'M16 2 L21 8 V20 H11 V8 Z M11 14 L6 20 V25 L11 22 M21 14 L26 20 V25 L21 22 M13 20 L14 26 L16 30 L18 26 L19 20 ' + circle(16, 11, 2),
  'fun-ghost': 'M7 29 V13 A9 9 0 0 1 25 13 V29 L22 26 L19 29 L16 26 L13 29 L10 26 Z M12 12 H14 V15 H12 Z M18 12 H20 V15 H18 Z',
  'fun-sleeping-cat': ('M3 27 L4 19 L6 13 L9 17 L13 16 L16 13 L17 19 H24 L28 22 V27 Z M6 21 L8 22 M12 21 L14 22 M28 22 L30 19 L29 15',
                       T('z', 25, 13, 4) + ' ' + T('z', 29, 7, 3)),
  'fun-robot': 'M8 10 H24 V24 H8 Z M16 10 V6 M14 4 H18 M12 15 H14 M18 15 H20 M12 20 H20 M8 15 H5 V19 H8 M24 15 H27 V19 H24 M11 24 V28 M21 24 V28',
  'fun-ufo': 'M3 18 L9 14 H23 L29 18 L23 22 H9 Z M11 14 L13 9 H19 L21 14 M8 25 L6 28 M16 24 V28 M24 25 L26 28',
  'fun-cactus': 'M13 29 V6 L16 3 L19 6 V29 M13 17 H8 V11 M19 14 H24 V8 M9 29 H23',
  'fun-crown': 'M4 25 L3 9 L10 16 L16 6 L22 16 L29 9 L28 25 Z M4 29 H28',
  'fun-wine': 'M9 3 H23 L22 12 L16 17 L10 12 Z M9.6 8 H22.4 M16 17 V28 M10 29 H22',
  'fun-beer': 'M6 9 H21 V28 H6 Z M21 13 H26 V23 H21 M10 14 V24 M14 14 V24 M18 14 V24 M5 9 L6 5 L10 6 L13 3 L17 5 L21 4 L22 9',
  # after a warning sign: hunched, head down, the drop and the little pile (drawn in slynxsvg);
  # the tail a little tighter and the cat in the middle, so it fills millerSX's trash button (full)
  'fun-puking-cat': 'M8 10 L5.25 5 H3 L2 8.25 M6.25 12.25 L9 7.75 L19.5 6.75 L23 9.5 L25.5 13.75 L26.75 11 L28.5 13.25 '
                    'L30 16 L29.5 19.25 L27.25 19.25 L24 17 L21.75 26 L21.25 26 L21.25 18.75 L14.5 12.75 L10.75 15 '
                    'L9 18.75 L9 26 L8 26.5 L6.25 13.75 Z M26.75 16 L27.25 16 M28.5 22.5 L28.5 23.25 '
                    'M25.5 27 L26.75 26 L28.5 26 L29.5 27 Z',
  # the sleeping cat without its z's, in the middle: millerSX's trash button while the trash is empty
  'fun-lying-cat': 'M2.5 23 L3.5 15 L5.5 9 L8.5 13 L12.5 12 L15.5 9 L16.5 15 H23.5 L27.5 18 V23 Z '
                   'M5.5 17 L7.5 18 M11.5 17 L13.5 18 M27.5 18 L29.5 15 L28.5 11',
 }),
 ('Fun languages', {
  'lolcat-cat': 'M5 14 L7 4 L13 10 H19 L25 4 L27 14 V22 L22 28 H10 L5 22 Z M10 15 L12 13 L14 15 M18 15 L20 13 L22 15 M10 19 L12 23 H20 L22 19 Z',
  'lolcat-cat-in-box': 'M5 18 H27 V29 H5 Z M3 15 L5 18 M29 15 L27 18 M9 18 V11 L11 6 L14 9 H18 L21 6 L23 11 V18 M13 13 H14 M18 13 H19',
  'pirate-hat': 'M2 20 L8 10 L16 13 L24 10 L30 20 L16 24 Z M13 15 L19 19 M19 15 L13 19',
  'pirate-parrot': 'M14 4 H20 L23 7 L28 9 L25 13 L22 12 L23 19 L20 24 L18 30 M14 4 L11 8 V16 L14 21 L20 24 M5 24 H27 M14 12 L18 17 ' + circle(18.5, 7.5, 1),
  'pirate-chest': 'M4 14 H28 V27 H4 Z M4 14 V10 L8 6 H24 L28 10 V14 M14 14 V19 H18 V14 M4 19 H14 M18 19 H28',
  'pirate-skull': 'M6 16 V12 L9 6 L13 4 H19 L23 6 L26 12 V16 L24 19 V23 H8 V19 Z M11 23 V27 H21 V23 M14 23 V27 M18 23 V27 '
               'M10 12 H14 V16 H10 Z M18 12 H22 V16 H18 Z M15 20 L16 18 L17 20 Z',
  'pirate-rum': ('M13 3 H19 V6 L18 7 V11 L22 15 V29 H10 V15 L14 11 V7 L13 6 Z M10 18 H22 M10 25 H22',
                 T('RUM', 16, 23.5, fit('RUM', 10, 3.5))),
  'pirate-flag': 'M5 29 V3 M5 4 H27 V20 H5 M10 18 L22 8 M10 8 L22 18 ' + circle(16, 11, 3.5),
  'wizard-hat': 'M5 27 H27 L24 23 H8 Z M9 23 L15 4 L22 10 L19 11 L23 23 M13 16 H15 M14 15 V17',
  'wizard-wand': 'M5 27 L19 13 M17 11 L21 15 M24 4 V10 M21 7 H27 M10 6 V8 M9 7 H11 M26 15 V17 M25 16 H27',
  'wizard-crystal-ball': circle(16, 13, 9) + ' M9 21 L7 28 H25 L23 21 M12 9 L14 7',
  'wizard-spellbook': 'M5 5 H24 V28 H5 Z M8 5 V28 M27 8 V28 H9 M16 11 L17.5 15 H21 L18 17 L19 21 L16 18.5 L13 21 L14 17 L11 15 H14.5 Z',
 }),
 ('Weather', {
  'weather-sunny': sun(16, 16, 6, 4),
  'weather-partly-cloudy': sun(11, 10, 4, 2.5) + ' ' + cloud(2, 6),
  'weather-cloudy': 'M12 7 L15 3 H21 L24 7 H27 L30 10 V13 ' + cloud(-1, 5),
  'weather-rain': cloud(0, -2) + ' M10 23 L8 28 M16 23 L14 28 M22 23 L20 28',
  'weather-heavy-rain': cloud(0, -3) + ' M8 22 L6 29 M12 22 L10 29 M16 22 L14 29 M20 22 L18 29 M24 22 L22 29',
  'weather-snow': cloud(0, -3) + flake(10, 26, 2.5) + flake(17, 27, 2.5) + flake(24, 25, 2.5),
  'weather-thunder': cloud(0, -3) + ' M18 20 L13 25 H18 L14 30',
  'weather-fog': 'M4 10 H28 M7 15 H25 M4 20 H28 M8 25 H24',
  'weather-wind': 'M3 11 H20 L23 8 L21 5 M3 16 H26 L29 19 L27 22 M3 21 H13 L15 24 L13 27',
  'weather-moon': 'M18 3 A13 13 0 1 0 29 20 A10.5 10.5 0 1 1 18 3 Z M24 6 V9 M22.5 7.5 H25.5',
  'weather-night-cloudy': 'M14 3 A8 8 0 1 0 22 11 A6.5 6.5 0 1 1 14 3 Z ' + cloud(2, 6),
  'weather-rainbow': 'M3 25 A13 13 0 0 1 29 25 M7 25 A9 9 0 0 1 25 25 M11 25 A5 5 0 0 1 21 25',
  'weather-hot': 'M14 4 H18 V19 L20 21 V25 L18 28 H14 L12 25 V21 L14 19 Z M16 10 V24 M22 6 H25 M22 10 H25 M22 14 H25',
  'weather-cold': flake(16, 16, 12) + ' M16 4 L13 7 M16 4 L19 7 M16 28 L13 25 M16 28 L19 25',
  'weather-sunrise': 'M3 24 H29 M9 24 A7 7 0 0 1 23 24 M16 13 V9 M13 12 L16 9 L19 12 M7 17 L5 15 M25 17 L27 15 M8 28 H24',
  'weather-umbrella': 'M3 15 L6 9 L11 5 H21 L26 9 L29 15 Z M16 15 V26 L14 28 L12 26 M16 3 V5 M10 15 L12 7 M22 15 L20 7',
 }),
 ('Sport', {
  'sport-football': circle(16, 16, 13) + ' M16 11 L20.8 14.5 L19 20 H13 L11.2 14.5 Z M16 11 V3 M20.8 14.5 L28.4 12 M19 20 L23.5 26.5 M13 20 L8.5 26.5 M11.2 14.5 L3.6 12',
  'sport-basketball': circle(16, 16, 13) + ' M3 16 H29 M16 3 V29 M7 6.5 A12 12 0 0 1 7 25.5 M25 6.5 A12 12 0 0 0 25 25.5',
  'sport-tennis': circle(13, 12, 9) + ' M9 3.94 V20.06 M13 3 V21 M17 3.94 V20.06 M4.94 8 H21.06 M4 12 H22 M4.94 16 H21.06 M19.5 18.5 L28 27 ' + circle(26, 6, 2.5),
  'sport-bicycle': circle(8, 21, 6) + ' ' + circle(24, 21, 6) + ' M8 21 L13 12 H22 L24 21 M13 12 L16 21 L22 12 M16 21 H8 M11 9 H15 M22 12 L21 8 H24',
  'sport-shoe': 'M3 23 V18 L7 14 L11 15 L14 10 L19 12 L23 17 L29 19 V23 Z M3 26 H29 M11 15 L13 18 M14 13 L16 16',
  'sport-dumbbell': 'M6 9 H10 V23 H6 Z M22 9 H26 V23 H22 Z M3 13 H6 V19 H3 M26 13 H29 V19 H26 M10 16 H22',
  'sport-trophy': 'M10 4 H22 V12 L19 17 H13 L10 12 Z M10 6 H5 V9 L10 13 M22 6 H27 V9 L22 13 M16 17 V22 M11 22 H21 V26 H11 Z M9 28 H23',
  'sport-medal': 'M10 3 L14 14 M22 3 L18 14 M13 3 H19 ' + circle(16, 21, 7) + ' M16 17 L17.2 19.6 H20 L17.8 21.3 L18.6 24 L16 22.4 L13.4 24 L14.2 21.3 L12 19.6 H14.8 Z',
  'sport-mountain': 'M2 27 L11 10 L16 18 L20 13 L30 27 Z M8 16 L11 18 L14 15',
  'sport-swimming': 'M3 22 L7 19 L11 22 L15 19 L19 22 L23 19 L27 22 L29 20.5 M3 27 L7 24 L11 27 L15 24 L19 27 L23 24 L27 27 L29 25.5 M5 16 L12 10 L19 14 ' + circle(23, 11, 2.5),
  'sport-stopwatch': circle(16, 18, 11) + ' M13 3 H19 M16 3 V7 M16 18 L21 13 M25 8 L27 6',
  'sport-chess': 'M8 28 H25 V25 H8 Z M11 25 L12 19 L18 14 L13 15 L10 17 L8 14 L13 6 L15 3 L17 6 L22 9 L24 15 L22 25 M15 9 H16',
 }),
 ('Music', {
  'music-guitar': 'M3 22 L5 17 L9 16 L12 12 L17 12 L19 15 L17 19 L16 23 L12 27 L7 28 L4 26 Z M16 13 L26 3 M18 15 L28 5 M26 3 L27 1 L30 2 L31 5 L28 5 M6 24 L9 27 ' + circle(11, 20, 2.2),
  'music-electric-guitar': 'M2 23 L4 17 L8 18 L10 14 L13 15 L15 13 L19 17 L17 19 L19 22 L15 24 L13 28 L8 29 L4 28 Z M16 14 L26 4 M18 16 L28 6 M26 4 L27 1 L31 2 L30 5 L28 6 M7 21 L10 24 M10 19 L13 22 M12 25 H13',
  'music-piano': ('M3 7 H29 V26 H3 Z M7.5 17 V26 M12 17 V26 M16.5 17 V26 M21 17 V26 M25.5 17 V26',
                  'M6.5 7 H9 V17 H6.5 Z M11 7 H13.5 V17 H11 Z M17.5 7 H20 V17 H17.5 Z M22 7 H24.5 V17 H22 Z'),
  'music-drum': 'M5 13 A11 4 0 1 0 27 13 A11 4 0 1 0 5 13 Z M5 13 V24 L16 28 L27 24 V13 M5 16 L10 26 L16 18 L22 26 L27 16 M10 9 L4 3 M22 9 L28 3',
  'music-microphone': 'M12 3 H20 V17 H12 Z M12 7 H20 M12 11 H20 M8 13 V18 L11 22 H21 L24 18 V13 M16 22 V27 M11 28 H21',
  'music-headphones': 'M5 20 V14 A11 11 0 0 1 27 14 V20 M4 19 H9 V28 H4 Z M23 19 H28 V28 H23 Z',
  'music-vinyl': circle(16, 16, 13) + ' ' + circle(16, 16, 4) + ' ' + circle(16, 16, 1) + ' M16 7 A9 9 0 0 1 25 16 M7 16 A9 9 0 0 0 16 25',
  'music-speaker': 'M7 3 H25 V29 H7 Z ' + circle(16, 20, 5) + ' ' + circle(16, 20, 1.5) + ' ' + circle(16, 9, 2.5),
  'music-cassette': 'M3 7 H29 V25 H3 Z M7 11 H25 V18 H7 Z M9 25 L11 21 H21 L23 25 ' + circle(11, 14.5, 2) + ' ' + circle(21, 14.5, 2),
  'music-metronome': 'M12 4 H20 L26 28 H6 Z M9 21 H23 M16 21 L21 7 M19.5 11 H22.5',
  'music-mixer': 'M3 5 H29 V27 H3 Z M9 9 V23 M16 9 V23 M23 9 V23 M7 13 H11 M14 19 H18 M21 11 H25',
  'music-radio': 'M3 11 H29 V27 H3 Z M7 11 L22 4 M7 16 H15 M7 20 H15 M7 24 H15 ' + circle(22, 19, 4),
 }),
 ('Nature', {
  'nature-mountains': 'M1 27 L10 11 L15 19 L21 8 L31 27 Z M7 16 L10 18 L13 15 M18 13 L21 15 L24 12',
  'nature-sea': 'M3 11 L7 8 L11 11 L15 8 L19 11 L23 8 L27 11 L29 9.5 M3 18 L7 15 L11 18 L15 15 L19 18 L23 15 L27 18 L29 16.5 M3 25 L7 22 L11 25 L15 22 L19 25 L23 22 L27 25 L29 23.5',
  'nature-sailboat': 'M16 4 V21 M17 6 L26 19 H17 M15 8 L7 19 H15 M4 22 H28 L25 26 H7 Z M3 29 H29',
  'nature-beach': 'M3 28 L8 25 H24 L29 28 M12 25 L14 13 M14 13 L8 11 M14 13 L9 17 M14 13 L19 10 M14 13 L20 16 M14 13 L13 7 ' + circle(25, 8, 3),
  'nature-island': 'M2 25 L6 22 H26 L30 25 M2 29 L6 27 L10 29 L14 27 L18 29 L22 27 L26 29 L30 27 M15 22 L17 11 M17 11 L11 9 M17 11 L12 15 M17 11 L22 8 M17 11 L23 14',
  'nature-pine': 'M16 3 L22 11 H19 L25 19 H21 L27 26 H5 L11 19 H7 L13 11 H10 Z M16 26 V30',
  'nature-tree': 'M10 3 H22 L28 9 V15 L22 21 H10 L4 15 V9 Z M16 21 V30 M12 30 H20',
  'nature-forest': 'M11 4 L16 11 H14 L19 18 H16 L20 24 H2 L6 18 H3 L8 11 H6 Z M11 24 V29 M23 9 L27 15 H25 L29 21 H26 L30 26 H16 M23 26 V29',
  'nature-flower': circle(16, 11, 2.5) + ' ' + circle(16, 5, 3) + ' ' + circle(21.5, 9, 3) + ' ' + circle(19.5, 15.5, 3) + ' ' +
                   circle(12.5, 15.5, 3) + ' ' + circle(10.5, 9, 3) + ' M16 18.5 V30 M16 25 L11 21 M16 27 L21 23',
  'nature-leaf': 'M5 27 L8 15 L15 7 L27 4 L25 15 L17 24 Z M5 27 L22 9 M12 20 H17 M15 16 V12',
 }),
 ('Animals', {
  'animal-fish': 'M4 16 L10 10 H18 L24 16 L18 22 H10 Z M24 16 L29 11 V21 Z M10 13 V19 M18 10 L15 7 ' + circle(19, 15, 1),
  'animal-bird': 'M6 17 L12 11 H18 L22 7 L26 8 L23 11 L22 16 L16 22 H10 L4 25 L7 19 Z M12 15 L17 17 M15 22 L14 27 M18 20 L19 27 ' + circle(21, 9.5, 0.8),
  'animal-owl': 'M7 6 L10 10 H22 L25 6 V24 L16 29 L7 24 Z M15 19 L16 21 L17 19 Z ' + circle(12, 15, 3) + ' ' + circle(20, 15, 3),
  'animal-fox': 'M3 5 L10 12 H22 L29 5 L27 15 L16 27 L5 15 Z M10 16 L13 17 M22 16 L19 17 M15 23 H17',
  'animal-dog': 'M9 6 H23 L26 12 V20 L21 26 H11 L6 20 V12 Z M9 6 L4 10 L5 19 L8 17 M23 6 L28 10 L27 19 L24 17 M12 14 H13 M19 14 H20 M14 19 H18 L16 21 Z',
  'animal-bear': 'M8 9 L6 6 L9 4 L12 7 H20 L23 4 L26 6 L24 9 L27 15 V21 L22 27 H10 L5 21 V15 Z M12 15 H13 M19 15 H20 M13 21 L16 19 L19 21 L16 24 Z',
  'animal-rabbit': 'M11 14 L9 3 L13 4 L14 13 M21 14 L23 3 L19 4 L18 13 M9 14 H23 L26 19 V24 L22 28 H10 L6 24 V19 Z M12 19 H13 M19 19 H20 M15 23 H17',
  'animal-butterfly': 'M16 9 V24 M16 12 L7 5 L4 12 L8 17 L16 15 M16 12 L25 5 L28 12 L24 17 L16 15 M16 17 L9 20 L10 26 L16 21 M16 17 L23 20 L22 26 L16 21 M16 9 L13 5 M16 9 L19 5',
  'animal-turtle': 'M6 20 L9 12 L16 9 L23 12 L26 20 Z M6 20 H26 M12 12 L14 20 M20 12 L18 20 M26 18 L30 17 V21 L26 20 M9 20 L8 24 M23 20 L24 24',
  'animal-whale': 'M3 18 L7 12 H19 L25 16 L29 11 V22 L25 19 L21 24 H9 Z M11 15 H12 M11 8 V11 M8 5 L11 8 L14 5',
  'animal-bee': 'M10 13 H22 L25 18 L22 23 H10 L7 18 Z M14 13 V23 M18 13 V23 M13 13 L10 6 L15 7 Z M19 13 L22 6 L17 7 Z M25 18 H28 M8 15 L5 12',
 }),
 ('Wienerisch', {
  'wien-melange': 'M8 12 H24 L22 26 H10 Z M8 12 L10 9 H22 L24 12 M5 29 H27 M24 15 H27 V20 L23 22 M12 9 L13 7 H19 L20 9',
  'wien-riesenrad': circle(16, 13, 10) + ' M16 3 V23 M6 13 H26 M9 6 L23 20 M23 6 L9 20 M16 13 L10 29 M16 13 L22 29 M7 29 H25',
  'wien-sachertorte': 'M4 15 L27 9 L28 13 Z M4 15 V23 L28 21 V13 M4 19 L28 17 M18 10 L20 5 L22 9',
  'wien-schnitzel': circle(16, 16, 13) + ' M8 15 L11 10 L18 9 L24 12 L23 19 L16 23 L9 21 Z M19 13 L23 13 L21 17 Z',
 }),
]
EXTRA = {name: d for _, group in MORE for name, d in group.items()}


def status_table():
    """name: (lit, faint, filled, danger)"""
    t = {}
    for n in range(5):                          # 0: none lit (connecting)
        lit, faint = ' '.join(WIFI[:n]), ' '.join(WIFI[n:])
        t[f'slynxbar-wifi-{n}'] = (lit, faint, '', 0)
        t[f'slynxbar-wifi-{n}-vpn'] = ((lit + ' ' + LOCK).strip(), faint, '', 0)
    t['slynxbar-wired'] = (WIRED, '', '', 0)
    t['slynxbar-wired-vpn'] = (WIRED_LOCKED + ' ' + LOCK, '', '', 0)
    t['slynxbar-offline'] = ('M4 28 L28 4', WIRED, '', 0)
    for n in range(4):
        t[f'slynxbar-sound-{n}'] = (SPEAKER + ' ' + ' '.join(WAVES[:n]), ' '.join(WAVES[n:]), '', 0)
    t['slynxbar-sound-muted'] = (SPEAKER + ' M21 12.5 L28 19.5 M28 12.5 L21 19.5', '', '', 0)
    t['slynxbar-sound-none'] = ('', SPEAKER + ' ' + ' '.join(WAVES), '', 0)
    for n in range(5):
        cells = ' '.join(CELLS[:n])
        t[f'slynxbar-battery-{n}'] = (BODY, '', cells, 0)
        t[f'slynxbar-battery-{n}-charging'] = (BODY + ' ' + BOLT, '', cells, 0)
        t[f'slynxbar-battery-{n}-plugged'] = (BODY + ' ' + PLUG_TOP, '', cells, 0)
    t['slynxbar-battery-low'] = (BODY, '', CELLS[0], 1)
    t['slynxbar-clipboard'] = ('M7 5 H25 V29 H7 Z M12 3 H20 V8 H12 Z M11 14 H21 M11 18 H21 M11 22 H17', '', '', 0)
    # slynxkbd, the on-screen keyboard: a wide board, two rows of keys, the space bar
    t['slynxbar-keyboard'] = ('M3 9 H29 V23 H3 Z M7 13 H8 M11 13 H12 M15 13 H16 M19 13 H20 M23 13 H24 '
                              'M9 16 H10 M13 16 H14 M17 16 H18 M21 16 H22 M11 19.5 H21', '', '', 0)
    t['slynxbar-music'] = (NOTE, '', '', 0)
    t['slynxbar-music-none'] = ('', NOTE, '', 0)
    t['slynxbar-bluetooth-off'] = ('', RUNE, '', 0)
    t['slynxbar-bluetooth-on'] = (RUNE, '', '', 0)
    t['slynxbar-bluetooth-connected'] = (RUNE + ' ' + RUNE_DOTS, '', '', 0)
    # the screens' colour temperature: a sun going down on the horizon; neutral: dim
    SUNSET = 'M3 22 H29 M9 22 V17 L13 13 H19 L23 17 V22 M16 9 V4 M7 13 L4 10 M25 13 L28 10 M9 26 H23'
    t['slynxbar-temperature-warm'] = (SUNSET, '', '', 0)
    t['slynxbar-temperature-off'] = ('', SUNSET, '', 0)
    # do not disturb: a bell, crossed out while it is quiet
    BELL = 'M16 4 V7 M7 23 V15 L10 9 L13 7 H19 L22 9 L25 15 V23 M4 23 H28 M13 27 H19'
    t['slynxbar-bell-on'] = (BELL, '', '', 0)
    t['slynxbar-bell-off'] = ('M4 28 L28 4', BELL, '', 0)
    t['torguard-off'] = ('', TORGUARD, '', 0)      # not connected (apps/control/tray.c)
    # the lock keys, for keyboards without lights: one key in two halves, an arrow (Caps Lock) and a
    # 1 (Num Lock); each half lit when on, dim when off, the line between them lit with either
    CAPS = 'M16 5 H3 V27 H16 M9.5 10 L13.5 15 H11.5 V19 H7.5 V15 H5.5 Z M7.5 22 H11.5'
    NUM = 'M16 5 H29 V27 H16 M20 12.5 L22.5 10.5 V22 M19.5 22 H25.5'
    MID = ' M16 5 V27'
    t['slynxbar-locks-off'] = ('', CAPS + ' ' + NUM + MID, '', 0)
    t['slynxbar-locks-caps'] = (CAPS + MID, NUM, '', 0)
    t['slynxbar-locks-num'] = (NUM + MID, CAPS, '', 0)
    t['slynxbar-locks-both'] = (CAPS + ' ' + NUM + MID, '', '', 0)
    return t


def status_svg(entry, width):
    lit, faint, filled, danger = entry
    line = (f'fill="none" stroke="{{}}" stroke-width="{width}" stroke-linejoin="miter" stroke-linecap="square" '
            'stroke-miterlimit="10"')
    ink = 'currentColor" class="slynx-danger' if danger else 'url(#g)'
    paths = ''
    if faint:
        paths += f'\n  <path d="{faint}" {line.format(ink)} stroke-opacity="0.3"/>'
    if lit:
        paths += f'\n  <path d="{lit}" {line.format(ink)}/>'
    if filled:
        paths += f'\n  <path d="{filled}" fill="{ink}" stroke="none"/>'
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32" width="32" height="32">
  <!-- slynx icon, drawn by tools/icons/draw.py -->
  <defs>
    <linearGradient id="g" gradientUnits="userSpaceOnUse" x1="3" y1="3" x2="29" y2="29">
      <stop offset="0" class="slynx-1" stop-color="currentColor"/>
      <stop offset="1" class="slynx-2" stop-color="currentColor"/>
    </linearGradient>
  </defs>{paths}
</svg>
'''


def svg(d, width):
    fill = ''
    if isinstance(d, tuple):
        d, fill = d
    f = f'\n  <path d="{fill}" fill="url(#g)" stroke="none"/>' if fill else ''
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32" width="32" height="32">
  <!-- slynx icon, drawn by tools/icons/draw.py -->
  <defs>
    <linearGradient id="g" gradientUnits="userSpaceOnUse" x1="3" y1="3" x2="29" y2="29">
      <stop offset="0" class="slynx-1" stop-color="currentColor"/>
      <stop offset="1" class="slynx-2" stop-color="currentColor"/>
    </linearGradient>
  </defs>
  <path d="{d}" fill="none" stroke="url(#g)" stroke-width="{width}" stroke-linejoin="miter" stroke-linecap="square" stroke-miterlimit="10"/>{f}
</svg>
'''


def letter(ch, width):
    """a program without an icon: its first letter, Orbitron Bold, filled (the
    icons are outlines, the letters read better solid); width is unused, both weights alike"""
    d = T(ch.upper(), 16, 24, fit(ch.upper(), 24, 16))
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32" width="32" height="32">
  <!-- slynx letter: Orbitron Bold (SIL OFL), filled, drawn by tools/icons/draw.py -->
  <defs>
    <linearGradient id="g" gradientUnits="userSpaceOnUse" x1="3" y1="3" x2="29" y2="29">
      <stop offset="0" class="slynx-1" stop-color="currentColor"/>
      <stop offset="1" class="slynx-2" stop-color="currentColor"/>
    </linearGradient>
  </defs>
  <path d="{d}" fill="url(#g)" stroke="none"/>
</svg>
'''


def write(sub, name, text):
    p = os.path.join(ROOT, sub)
    os.makedirs(p, exist_ok=True)
    with open(os.path.join(p, name + '.svg'), 'w') as f:
        f.write(text)


def main():
    n = 0
    for ctx, table in (('places', PLACES), ('emblems', EMBLEMS), ('apps', APPS), ('apps', OTHERS), ('apps', COMMON), ('mimetypes', MIME),
                       ('actions', ACTIONS), ('categories', NAV), ('categories', CATS), ('categories', EXTRA)):
        for name, d in table.items():
            write('scalable/' + ctx, name, svg(d, 1.5))
            write('scalable-light/' + ctx, name, svg(d, 1.0))
            n += 1
    for name, entry in status_table().items():
        write('scalable/status', name, status_svg(entry, 1.5))
        write('scalable-light/status', name, status_svg(entry, 1.0))
        n += 1
    for ch in 'abcdefghijklmnopqrstuvwxyz0123456789':
        write('scalable/letters', ch, letter(ch, 1.2))
        write('scalable-light/letters', ch, letter(ch, 0.8))
    print(f'{n} icons in two weights, 36 letters')


if __name__ == '__main__':
    main()
