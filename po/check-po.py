#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 overcatbe
"""check-po.py [--complete | --whole=SLYNX.POT] FILE.po [OUTPUT]: what msgfmt --check (%s, %d …) doesn't see. Anything found stops the build;
OUTPUT is made when all is right.
  letters     Latin everywhere, Greek only in el_GR.po, never both in one word; one the English text has too is fine.
              Burmese and Hindi letters were in the Greek texts from 0.2.2 to 0.6.1
  \\t, \\n      as many tabs (a menu's key is after one), as many line ends at the start and the end as in English
  --complete  no fuzzy and no empty translation: slynx would show the English text
  --whole     that, and every text of slynx.pot is in it: new texts in the code, and msgmerge forgotten
check-po.py --fun FILE.po OUT.mo: the fun languages never stop the build. A text with anything wrong (also what msgfmt
--check finds) is left out of OUT.mo and named: slynx shows it in English (UK)"""
import os
import re
import subprocess
import sys
import unicodedata


def texts(path):
    """(line, English, translation, fuzzy) of every entry in use; plurals: each form"""
    key, at, got, fuzzy = None, 0, {}, False
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate([*f, "\n"], 1):
            m = re.match(r'(msgid_plural|msgid|msgstr(?:\[\d+\])?|msgctxt)?\s*"(.*)"$', line.rstrip("\n"))
            if m and m[1] == "msgid" or not line.strip():
                for k, t in got.items():
                    if k.startswith("msgstr") and got.get("msgid"):
                        yield at, got["msgid"] if k in ("msgstr", "msgstr[0]") else got["msgid_plural"], t, fuzzy
                key, at, got = None, n, {}
                fuzzy = fuzzy and bool(m)
            if line.startswith("#,"):
                fuzzy = fuzzy or "fuzzy" in [f.strip() for f in line[2:].split(",")]
            if m:
                key = m[1] or key
                got[key] = got.get(key, "") + m[2]


def edges(t):
    """tabs, line ends at the start, at the end"""
    return t.count("\\t"), len(re.match(r"(?:\\n)*", t)[0]) // 2, len(re.search(r"(?:\\n)*$", t)[0]) // 2


def script(c):
    name = unicodedata.name(c, "?")
    if c in "µºª" or name.startswith("MODIFIER"):
        return None
    return name.split()[0]


def faults(ok, english, raw, fuzzy, complete):
    text = re.sub(r"\\[nt]", " ", raw)
    why = [f"{c} ({unicodedata.name(c, '?')})" for c in dict.fromkeys(text)
           if (unicodedata.category(c)[0] in "LM") and script(c) not in ok | {None} and c not in english]
    for word in re.findall(r"[^\W\d_]+", re.sub(r"%[-+ #0-9.*$]*[hlzjt]*[A-Za-z]", " ", text)):
        if word not in english and {"LATIN", "GREEK"} <= {script(c) for c in word}:
            why.append(f"{word}: Latin and Greek letters in one word")
    if raw and edges(raw) != edges(english):
        why.append("tabs or line ends not as in English")
    if complete and (fuzzy or not raw):
        why.append(f"{'fuzzy' if fuzzy else 'not translated'}: {english[:80]}")
    return why


def fun(path, mo):
    """the entries with a fault out, the rest into mo"""
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")

    def top(n):                             # an entry's first line, with its comments and flags
        while n > 1 and lines[n - 2].strip():
            n -= 1
        return n

    out = {}                                # line in the file: why its entry is left out
    for line, english, raw, fuzzy in texts(path):
        why = faults({"LATIN"}, english, raw, fuzzy, False)
        if why:
            out[top(line)] = ", ".join(why)
    while True:
        keep, drop = [], False
        for n, x in enumerate(lines, 1):
            drop = bool(x.strip()) and (drop or n in out)       # an entry ends at an empty line
            keep.append("" if drop else x)
        r = subprocess.run(["msgfmt", "--check", "-o", mo, "-"], input="\n".join(keep), text=True, encoding="utf-8",
                           capture_output=True, env={**os.environ, "LC_ALL": "C.UTF-8"})
        if r.returncode == 0:
            break
        new = 0
        for n in map(int, re.findall(r"^<stdin>:(\d+):", r.stderr, re.M)):
            at = top(n)
            if at > 1 and at not in out:
                out[at], new = "msgfmt --check refuses it", 1
        if not new:                         # not one text's fault: the whole file
            print(r.stderr, file=sys.stderr)
            return 1
    for n in sorted(out):
        print(f"{path}:{n}: {out[n]}: left out, English (UK) instead")
    return 0


def main():
    args = sys.argv[1:]
    if args[0] == "--fun":
        return fun(*args[1:])
    complete = args[0].startswith("--")
    pot = args[0].partition("=")[2]
    path, *output = args[complete:]
    ok = {"LATIN", "GREEK"} if os.path.basename(path) == "el_GR.po" else {"LATIN"}
    bad = 0
    for line, english, raw, fuzzy in texts(path):
        why = faults(ok, english, raw, fuzzy, complete)
        if why:
            bad += 1
            print(f"{path}:{line}: {', '.join(why)}\n    {raw}", file=sys.stderr)
    if pot:
        have = {english for _, english, _, _ in texts(path)}
        for line, english, _, _ in texts(pot):
            if english not in have:
                bad += 1
                print(f"{path}: not in it: {english[:100]} (slynx.pot:{line})", file=sys.stderr)
    if bad:
        print(f"{path}: {bad} texts to repair", file=sys.stderr)
        return 1
    if output:
        open(output[0], "w", encoding="utf-8").close()
    return 0


sys.exit(main())
