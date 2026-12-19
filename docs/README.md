# slynx

## What

A whole Linux desktop for X11 (X.Org and XLibre), written from scratch in C on
Xlib: its own toolkit, window manager, compositor, settings center and some programs. No GTK, no
GLib, no GNOME, no KDE, no Wayland. Sleek, beautiful, fast, simple and logical.

It runs GTK programs normally and styles them the slynx way: one desktop to rule them all. Later, once GTK 5 drops X11
sessions, the goal is a control layer that keeps them running on X11.

Born on Slackware. Contributors welcome.

## Why

GTK is walking away from X11, Plasma dropped its X11 session, and everybody is being pushed onto
Wayland. slynx stays on X11, modern, fancy, usable, with tight security, its own keyring and
private AI built in. Every setting in one place.

## How

- Packages for Slackware, Debian 13, Arch and Fedora: [releases](https://github.com/overcatbe/slynx/releases)
- From source: the [README](https://github.com/overcatbe/slynx#readme)
- Then type `slynx`, or pick it in your login manager: [Getting started](../data/doc/start.md)

## Principles

1. **X11, and only X11.** No Wayland, on purpose. Runs on X.Org and XLibre.
2. **Written from scratch, independent.** Its own toolkit, compositor and window manager, in C on
   Xlib and Xft. No GTK, GLib, Qt, GNOME or KDE: `meson test` checks every program on every build.
   More in [Design](design.md).
3. **Security built in from the start.** Root only through one small helper and polkit, nothing
   setuid. A firewall, and a traffic guard that shows which program talks to where. Its own keyring
   and polkit agent. SSH with keys only, or a password plus a code from your phone. More in
   [Security](security.md).
4. **Private AI built in.** Your models run on your own machine, with AIcoveSX: chat, pictures,
   voice. Nothing goes to a cloud.
5. **Nothing behind your back.** Nothing starts by itself, nothing goes online by itself: only
   what you press, and then anonymously.
6. **Says where it writes.** Every file outside its own folders is listed in
   [Where slynx writes](where-slynx-writes.md), and slynx-clean takes them out again.
7. **One place for settings: slynxsys.** Set things once, properly, then just use the system.
   Programs stay simple: that's why slynxterm has no menu. More in [One place](philosophy.md).
8. **Plain text underneath.** Every setting is a file in `~/.config/slynx` you could just as well
   edit by hand.
9. **Light and fast by default.** Whatever costs speed (shadows, fades, effects) is something you
   switch on yourself.
10. **Programs that do one thing well.** For more, use the specialists (tmux, other terminals,
    other editors): slynx runs them all.

## Programs

[slynxsys](../data/doc/programs.md#slynxsys-one-place-for-every-setting) ·
[slynx-wm](../data/doc/programs.md#slynx-wm-the-windows) ·
[slynxbar](../data/doc/programs.md#slynxbar-a-bar-if-you-want-one) ·
[slynxnav](../data/doc/programs.md#slynxnav-the-menu) ·
[slynxcontrol](../data/doc/programs.md#slynxcontrol-everything-on-the-super-key) ·
[millerSX](../data/doc/programs.md#millersx-the-file-manager) ·
[slynxterm](../data/doc/programs.md#slynxterm-the-terminal) ·
[slynxedit](../data/doc/programs.md#slynxedit-the-editor) ·
[slynxmail](../data/doc/programs.md#slynxmail-your-mail) ·
[slynxcal](../data/doc/programs.md#slynxcal-your-calendar) ·
[slynxview](../data/doc/programs.md#slynxview-pictures) ·
[slynxsvg](../data/doc/programs.md#slynxsvg-the-icon-editor) ·
[slynxshot](../data/doc/programs.md#slynxshot-pictures-of-the-screen) ·
[slynxmedia](../data/doc/programs.md#slynxmedia-recording-the-screen-and-its-sound) ·
[slynxdisk](../data/doc/programs.md#slynxdisk-an-image-onto-a-usb-stick) ·
[slynxclip](../data/doc/programs.md#slynxclip-what-you-copied-stays) ·
[slynxlock](../data/doc/programs.md#slynxlock-the-locked-screen) ·
[slynxsaver](../data/doc/programs.md#slynxsaver-the-screensaver) ·
[slynxnote](../data/doc/programs.md#slynxnote-notifications) ·
[slynxtraffic](../data/doc/programs.md#slynxtraffic-who-talks-to-where) ·
[slynx-keyring](../data/doc/programs.md#slynx-keyring-your-programs-secrets) ·
[slynxvault](../data/doc/programs.md#slynxvault-your-passwords) ·
[slynx-power](../data/doc/programs.md#slynx-power-battery-screen-and-sleep) ·
[slynx-mount](../data/doc/programs.md#slynx-mount-network-places-as-folders) ·
[slynx-btsend](../data/doc/programs.md#slynx-btsend-files-to-a-phone-over-bluetooth) ·
[slynxhandle](../data/doc/programs.md#slynxhandle-for-touch-screens) ·
[slynxkbd](../data/doc/programs.md#slynxkbd-a-keyboard-on-the-screen) ·
[slynxvoice](../data/doc/programs.md#slynxvoice-a-voice-tried-on-any-text) ·
[slynxart](../data/doc/programs.md#slynxart-pictures-with-your-own-ai) ·
[AIcoveSX](../data/doc/programs.md#aicovesx-ai-on-your-own-machine)

## Guides

[Getting started](../data/doc/start.md) · [AI: getting started](aicovesx.md) · [Voices](voices.md) · [Tiling](tiling.md) · [Keys](../data/doc/keys.md) ·
[Themes](../data/doc/themes.md) · [Language & locale](language.md) · [Security](security.md) ·
[Where slynx writes](where-slynx-writes.md) · [FAQ](faq.md) · [Changes](changes.md)

Contributors and packagers welcome: [CONTRIBUTING.md](../CONTRIBUTING.md)

---

Written by overcatbe, with Claude as co-author. Anthropic, the Sith company, provided the dark side. 😈
