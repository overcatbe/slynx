# slynx

## What

A whole Linux desktop for X11 (perhaps XLibre later, let's see), written from scratch in C on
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

- Packages for Slackware, Debian 13 and Arch: [releases](https://github.com/overcatbe/slynx/releases)
- From source: the [README](https://github.com/overcatbe/slynx#readme)
- Then type `slynx`, or pick it in your login manager: [Getting started](../data/doc/start.md)

## Features

[Principles](principles.md) · [Security](security.md) ·
[Keyring](../data/doc/programs.md#slynx-keyring-your-programs-secrets) · [Tiling](tiling.md) ·
[Language & locale](language.md) · [Keys](../data/doc/keys.md) · [Themes](../data/doc/themes.md) ·
[Where slynx writes](where-slynx-writes.md)

## Programs

[slynxsys](../data/doc/programs.md#slynxsys-one-place-for-every-setting) ·
[slynx-wm](../data/doc/programs.md#slynx-wm-the-windows) ·
[slynxbar](../data/doc/programs.md#slynxbar-a-bar-if-you-want-one) ·
[slynxcal](../data/doc/programs.md#slynxcal-the-month) ·
[slynxnav](../data/doc/programs.md#slynxnav-the-menu) ·
[slynxcontrol](../data/doc/programs.md#slynxcontrol-everything-on-the-super-key) ·
[millerSX](../data/doc/programs.md#millersx-the-file-manager) ·
[slynxterm](../data/doc/programs.md#slynxterm-the-terminal) ·
[slynxedit](../data/doc/programs.md#slynxedit-the-editor) ·
[slynxview](../data/doc/programs.md#slynxview-pictures) ·
[slynxshot](../data/doc/programs.md#slynxshot-pictures-of-the-screen) ·
[slynxclip](../data/doc/programs.md#slynxclip-what-you-copied-stays) ·
[slynxlock](../data/doc/programs.md#slynxlock-the-locked-screen) ·
[slynxnote](../data/doc/programs.md#slynxnote-notifications) ·
[slynxtraffic](../data/doc/programs.md#slynxtraffic-who-talks-to-where) ·
[slynx-keyring](../data/doc/programs.md#slynx-keyring-your-programs-secrets) ·
[slynx-power](../data/doc/programs.md#slynx-power-battery-screen-and-sleep) ·
[slynx-mount](../data/doc/programs.md#slynx-mount-network-places-as-folders) ·
[slynxhandle](../data/doc/programs.md#slynxhandle-for-touch-screens) ·
[AIcoveSX](../data/doc/programs.md#aicovesx-ai-on-your-own-machine)

## More

[FAQ](faq.md) · [Changes](changes.md) · Contributors and packagers welcome:
[CONTRIBUTING.md](../CONTRIBUTING.md)

---

Written by overcatbe, with Claude as co-author. Anthropic, the Sith company, provided the dark side. 😈
