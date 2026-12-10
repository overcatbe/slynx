# Language & locale

slynxsys → Appearance → **Language & locale** keeps two things apart that Linux usually lumps
together in `LANG`:

- **The locale**: how dates, numbers, paper, units, money, phone numbers and addresses look.
  Every program of the session follows it (Chromium, LibreOffice, printing), from the next login.
  Type a part of its name or code (`gre`, `en-us`) and pick it from the list. Nothing picked: the
  one the system has (`LANG`).
- **The language** slynx speaks: **As the locale** takes the locale's language if slynx has it,
  else English (a Croatian locale: English with Croatian formats). Or pick one by hand: Greece and
  English go together fine.
- **Dates**: the one place where Linux keeps both a format and its words (month and day names).
  Shown only when the locale's language and slynx's differ: dates in the locale's language, or in
  slynx's (for English: day before month, Monday first, 24 hours, English names).

slynx-session sets it at login (`slynxsys --locale-env`), so it holds for the whole session.

## More languages

slynx comes in English, German, Greek and Spanish. The **fun languages** (English, but funny: Pirate,
Pirate salty, Wizard, Wienerisch, LOLCAT, USS Enterprise) are one click away:

- **More languages…** lists the ones in slynx's `extras/languages` on GitHub that you don't have
  yet; pick one and it's fetched, checked and chosen. Only that file is fetched, nothing about you
  is sent.
- **Import…** takes a `.po` or `.mo` someone gave you (named after the language: `pirate.po`).

Both go into your own folder (`~/.local/share/slynx/locale`), no root needed, and only after
`msgfmt --check` passed them: a translation whose `%s`, `%d` … don't match the English ones could
crash a program, so it never gets in. An installed language always wins over one in your folder.

Settings: `~/.config/slynx/language` (`locale`, `lang`, `dates`).
