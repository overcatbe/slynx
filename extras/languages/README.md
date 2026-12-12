# Fun languages

slynx speaks English, German, Greek and Spanish out of the box. These six come along in the source but
aren't installed unless you ask for them:

| Language | What it is |
|---|---|
| `pirate` | Pirate speak, family-friendly: the trash is Davy Jones' Locker, root is the cap'n |
| `pirate-salty` | Pirate speak for grown-ups: swears like a sailor. **Not** family-friendly |
| `wizard` | English, of a sort: Move to trash is "Banish to the Void" |
| `wienerisch` | Viennese slang: root is "da Kaiser" |
| `lolcat` | I CAN HAZ FILEZ: the trash is TEH LITTERBOX |
| `enterprise` | USS Enterprise: the bridge of a starship, the trash is the recycler |

They are millerX's fun languages (extras/languages there), grown to cover slynx too.

## Getting them

```
meson configure build -Dfun_languages=true
ninja -C build
meson install -C build        # as root
```

Then slynxsys → Appearance → Language lists them; pick one, and every slynx program speaks it
from its next start.

slynx only reads translations that were installed with it (never a file from elsewhere): a
translation's `%s` that doesn't match the English one could crash a program. Every one of these is
checked with `msgfmt --check` when it is built.

## Make your own

Copy `../../po/slynx.pot` to `yours.po`, fill in the `msgstr` lines (keep every `%s`, `%d` and tab
as they are), add it to `FUN` in `../../po/meson.build`, and build. Send it in!
