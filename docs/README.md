# slynx

slynx is a desktop for X11, and only X11 (perhaps XLibre later, let's see), written from scratch in C on Xlib and Xft: its own
toolkit (libslynx), its own compositor and window manager (slynx-wm), its own programs. No GTK, no
GLib, no GNOME, no KDE, no Wayland. Born on Slackware (**S**lackware in front, **X** at the end, a lynx in the middle),
with packages for Slackware, Debian and Arch. Want it on your distribution? Contributors welcome.

## Why slynx

GTK is walking away from X11, Plasma dropped its X11 session, and everybody is being pushed onto
Wayland whether they want it or not. slynx is the other way: a whole desktop that stays on X11,
sleek, fast, simple and logical, and does what you need without anything underneath that could
walk away. It started as a desktop for one person, and grew.

GTK and Qt programs (Firefox, GIMP, Steam …) run as always, and wear slynx's theme.

## Principles

[The ten principles](principles.md) <!-- wiki-include -->

## Programs

- **[slynxsys](../data/doc/programs.md#slynxsys-one-place-for-every-setting)**: the heart of slynx, the control center for everything: appearance, programs,
  network, sound, screens, keyboard, mouse and touchpad, power, startup and services, security,
  AI, updates, in one window with a search. Also a hardware page (CPU, RAM, GPU and who holds the
  VRAM, disks, every sensor), a system monitor, open ports, browser extensions and a web server
  page. No settings scattered over a dozen programs and menus: you set it once, there, and then
  just use your desktop.
- **[slynx-wm](../data/doc/programs.md#slynx-wm-the-windows)**: window manager and compositor in one: no tearing, shadows and fades if you want
  them, games straight through. Up to 8 workspaces, each free or with a tiling template; the pin
  keeps any window on top; Alt+Tab shows every window with a live preview and its title.
- **[slynxbar](../data/doc/programs.md#slynxbar-a-bar-if-you-want-one)**: up to four bars at any edge, with launchers, open windows, tray, network and sound.
- **[slynxcal](../data/doc/programs.md#slynxcal-the-month)**: a click on the bar's clock shows the month, public holidays if you want them.
- **[slynxnav](../data/doc/programs.md#slynxnav-the-menu)**: the classic right-click menu (as in Blackbox or Xfce), arranged by you, with a
  "show all" switch.
- **[slynxcontrol](../data/doc/programs.md#slynxcontrol-everything-on-the-super-key)**: the Super key: programs, windows and the system in one view.
- **[millerSX](../data/doc/programs.md#millersx-the-file-manager)**: the file manager, in Miller columns.
- **[slynxterm](../data/doc/programs.md#slynxterm-the-terminal)**: a quick and quiet terminal, one window, one shell.
- **[slynxedit](../data/doc/programs.md#slynxedit-the-editor)**: an editor for code and text, with a folder beside it and tabs.
- **[slynxview](../data/doc/programs.md#slynxview-pictures)**: pictures, fitted to the window, the next one with an arrow key.
- **[slynxshot](../data/doc/programs.md#slynxshot-pictures-of-the-screen)**: screenshots of a region, a window or the whole screen, then crop, pen, marker,
  blur or a solid box over what nobody should see.
- **[slynxclip](../data/doc/programs.md#slynxclip-what-you-copied-stays)**: what you copied stays, even when its program is closed; a history if you want
  one (20 by default), which never keeps passwords.
- **[slynxlock](../data/doc/programs.md#slynxlock-the-locked-screen)**: the locked screen, on your desktop's picture.
- **[slynxnote](../data/doc/programs.md#slynxnote-notifications)**: notifications and the tray, old XEmbed tray icons too.
- **[slynxtraffic](../data/doc/programs.md#slynxtraffic-who-talks-to-where)**: shows which program talks to where, and blocks places you never want reached.
- **[slynx-keyring](../data/doc/programs.md#slynx-keyring-your-programs-secrets)**: keeps your programs' passwords, opened by your login; imports your old
  keyring; with its own polkit agent.
- **[slynx-power](../data/doc/programs.md#slynx-power-battery-screen-and-sleep)**: battery, screen brightness, the lid, a charge limit, suspend and hibernate.
- **[slynx-mount](../data/doc/programs.md#slynx-mount-network-places-as-folders)**: your servers as folders every program can open: sftp, smb, rsh.
- **[slynxhandle](../data/doc/programs.md#slynxhandle-for-touch-screens)**: on a touch screen, one round handle for the menu and the bar.
- **[AIcoveSX](../data/doc/programs.md#aicovesx-ai-on-your-own-machine)**: AI on your own machine, nothing goes to a cloud.

## Built in

- **The network**: every saved connection (cable, Wi-Fi, VPN) with Connect, its own settings window
  and Forget; OpenVPN's settings in plain sections; passwords from slynx's keyring; the bar shows
  the connection and switches VPNs with a right click; Bluetooth and WireGuard too. NetworkManager
  underneath, no nm-applet.
- **Your machines**: your PCs and servers from `~/.ssh/config`, a terminal on each with one click,
  and their AI models usable from here.
- **The firewall**: decides what may come in from the network.
- **Root jobs**: one small helper through polkit, nothing setuid.
- **SSH**: keys only, or a password plus a code from your phone.
- **On demand**: programs that others may wake through D-Bus, a new one blocked until you allow it.
- **Themes**: you make your own, and GTK and Qt programs follow them; its own icon set (SVG, in
  the theme's colours).
- **HiDPI and touch screens**: scaled sharp, and fingers work too.
- **Laptop keys**: volume, brightness and the rest, read from the kernel.
- **Languages**: English, German, Greek, and a few funny Englishes.

## Extras

- **slynxcap**: an Xorg module that makes programs draw fewer frames.
- **slynx-clean**: takes away again what slynx wrote outside its package.

## The road ahead

When GTK 5 and Qt go Wayland-only, we won't give in: the plan is to run those programs anyway,
inside our X11, with slynx's own portal answering the sandbox's questions the X11 way.

## Wanted: contributors and packagers

slynx is made on Slackware, with packages for Slackware, Debian and Arch. Want it on your
distribution, in your language, or something fixed or added? Packagers, translators and
programmers are very welcome: see [CONTRIBUTING.md](../CONTRIBUTING.md).

slynx isn't finished, and it may lack things a big desktop has. Test it to the bones, report what
breaks, and bring your own ideas: there's just one wallpaper so far and no desktop icons, because the
person who started it doesn't use them.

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
