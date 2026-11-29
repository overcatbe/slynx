# slynx: one place for the settings

On most desktops, settings are scattered: every program keeps its own, in its own menu, in the
desktop's settings, in a config file, in a dconf key. The difficulty is rarely that a setting is
missing; it is finding it.

slynx does it the other way round: **you set things once, properly, in one place: slynxsys. Then
you just use the system.** This is why slynxterm has no menu bar: its settings are in slynxsys.

## Why

- **One place to look.** Whatever it is, the answer is slynxsys, and its search finds it.
- **Settings that belong together sit together.** Bluetooth's "visible to everyone" is a switch next
  to the devices, in plain view, not three menus deep where it can stay on for months unnoticed.
- **Programs stay simple.** A program without settings of its own is one thing less to learn, to
  break, to keep in step with the rest.
- **Plain files underneath.** slynxsys writes plain text files you could just as well edit by hand
  (launchers, autostart, firewall.conf, the theme). Central, but not a locked box.
- **Real settings.** slynxsys shows everything that matters, as proper fields, in windows big enough
  for them. People have a whole screen for this when they need it.

## Where it ends

1. **Other programs keep their own settings.** Browsers, image editors, office programs: slynx doesn't
   take those over. It meets them where they touch the system: the theme reaches GTK and Qt programs
   (bridges), browsers are looked at from outside (their extensions, their policies), the default
   programs are chosen in slynxsys. slynx's own world is all in slynxsys; others are handled where
   they meet it. Settings for such a program may come into slynxsys later, if it's needed and widely
   used.
2. **slynxsys must stay manageable.** "Set it once" only works with good defaults, so that most
   people rarely need it, and with clear names and a search for the rest.
3. **What you change all the time isn't a setting.** Volume, brightness, a terminal's font size for a
   moment: those belong on keys and on the bar, at hand, not in a window.

## For the documentation

There is one place to document how slynx is set up: slynxsys, page by page.
