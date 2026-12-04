# slynx

slynx is a desktop for X11, and only X11 (perhaps XLibre later, let's see), written from scratch in C on Xlib and Xft: its own
toolkit (libslynx), its own compositor and window manager (slynx-wm), its own programs. No GTK, no
GLib, no GNOME, no KDE, no Wayland. Born on Slackware (**S**lackware in front, **X** at the end, a lynx in the middle),
with packages for Slackware, Debian and Arch. Want it on your distribution? Contributors welcome.

**[Principles](principles.md)**: what slynx stands for, in ten points.

## What's in it

- **slynx-wm**: window manager and compositor in one: no tearing, shadows and fades if you want
  them, games straight through.
- **Workspaces**: up to 8, each free or with a tiling template (halves, thirds, 2×2).
- **Alt+Tab**: held, every window of the workspace with a live preview and its title.
- **The pin**: keeps any window on top.
- **slynxbar**: up to four bars at any edge, with launchers, open windows, tray, network and sound.
- **slynxcal**: a click on the bar's clock shows the month, public holidays if you want them.
- **slynxsys**: the heart of slynx, the control center for everything: appearance, programs,
  network, sound, screens, security, AI, updates, services and the hardware, in one window with a
  search.
  No settings scattered over a dozen programs and menus: you set it once, there, and then just
  use your desktop.
- **slynxnav**: the menu on a right click on the desktop.
- **slynxcontrol**: the Super key: programs, windows and the system in one view.
- **millerSX**: the file manager, in Miller columns.
- **slynxterm**: a quick and quiet terminal, one window, one shell.
- **slynxedit**: an editor for code and text, with a folder beside it and tabs.
- **slynxview**: pictures, fitted to the window, the next one with an arrow key.
- **slynxshot**: screenshots of a region, a window or the whole screen, then crop, pen, marker,
  blur or a solid box over what nobody should see.
- **slynxclip**: what you copied stays, even when its program is closed.
- **slynxlock**: the locked screen, on your desktop's picture.
- **slynxnote**: notifications and the tray, quiet and in the theme's colours.
- **slynx-power**: battery, screen brightness, the lid, suspend and hibernate.
- **slynx-mount**: network places (sftp://) as folders every program can open.
- **slynxhandle**: on a touch screen, one round handle for the menu and the bar.
- **The firewall**: decides what may come in from the network.
- **slynxtraffic**: shows which program talks to where, and blocks places you never want reached.
- **slynx-keyring**: keeps your programs' passwords, opened by your login; with its own polkit agent.
- **On demand**: programs that others may wake through D-Bus, a new one blocked until you allow it.
- **Root jobs**: one small helper through polkit, nothing setuid.
- **SSH**: keys only, or a password plus a code from your phone.
- **AIcoveSX**: AI on your own machine, nothing goes to a cloud.
- **Themes**: you make your own, and GTK and Qt programs follow them.
- **HiDPI and touch screens**: scaled sharp, and fingers work too.
- **Languages**: English, German, Greek, and a few funny Englishes.
- **Extras**: slynxcap (an Xorg module that makes programs draw fewer frames) and slynx-clean
  (takes away again what slynx wrote outside its package).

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
