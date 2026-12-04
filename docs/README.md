# slynx

slynx is a desktop for X11, and only X11 (perhaps XLibre later, let's see), written from scratch in C on Xlib and Xft: its own
toolkit (libslynx), its own compositor and window manager (slynx-wm), its own programs. No GTK, no
GLib, no GNOME, no KDE, no Wayland. Born on Slackware (**S**lackware in front, **X** at the end, a lynx in the middle),
with packages for Slackware, Debian and Arch. Want it on your distribution? Contributors welcome.

**[Principles](principles.md)**: what slynx stands for, in ten points.

## What's in it

- **slynx-wm**: window manager and compositor in one (vsync, no tearing, shadows and fades if you
  want them, games straight through); up to 8 workspaces, **tiling** with templates, the pin,
  Alt+Tab with previews
- **slynxbar**: up to four bars at any edge: launchers, drawers, open windows, tray, workspaces,
  network, sound, clipboard, the clock with **slynxcal**
- **slynxsys**: one place for every setting
- **slynxnav** (the right-click menu) and **slynxcontrol** (the Super key: programs, windows, the
  system)
- **millerSX** (files in Miller columns), **slynxterm**, **slynxedit**, **slynxview**,
  **slynxshot**, **slynxclip**
- **Security**: one root helper through polkit, nothing setuid; a firewall; a traffic guard that
  shows who talks where; its own keyring and polkit agent; SSH with keys or a password plus a
  phone code; nothing goes online unless you press it
- **AIcoveSX**: local AI, on your own machine
- Themes you make yourself, GTK and Qt programs follow them; HiDPI, touch screens; English,
  German, Greek and a few funny Englishes

## Using slynx

- [Getting started](../data/doc/start.md)
- [Programs](../data/doc/programs.md)
- [Keys](../data/doc/keys.md)
- [slynxsys](../data/doc/slynxsys.md)
- [Themes](../data/doc/themes.md)

## Topics

- [Tiling](tiling.md)
- [Language & locale](language.md)
- [Security](security.md)
- [Where slynx writes](where-slynx-writes.md)
- [FAQ](faq.md)
- [Changes](changes.md)

## Under the hood

- [Design](design.md): what slynx is, how it's built, the decisions, the road
- [The theme file](theme.md): all its variables
- [Icons](icons.md): slynx's icons

## Get it

Releases with packages for Slackware -current, Debian 13 and Arch:
<https://github.com/overcatbe/slynx/releases>. Building from source: the
[README](https://github.com/overcatbe/slynx#readme).

---

Written by overcatbe, with Claude as co-author. Anthropic, the Sith company, provided the dark side. 😈
