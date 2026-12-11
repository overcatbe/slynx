# FAQ

**Is slynx a theme for XFCE (or a window manager with a panel)?**
No. It's a whole desktop: its own toolkit, compositor, window manager, bar, settings program,
file manager, terminal, editor, keyring, firewall and traffic guard, written in C on Xlib and Xft.
No GTK, no GLib, no GNOME, no KDE.

**Wayland?**
No. slynx is X11, and only X11, on purpose. It runs on X.Org and XLibre.

**Will it change my XFCE (or other desktop)?**
It writes its look where GTK, Qt and fontconfig read it, as every desktop does: the list is in
[Where slynx writes](where-slynx-writes.md). To try it without that, use a test user (the README
says how); to go back, `slynx-clean` takes it out again.

**Tabs and splits in the terminal?**
slynxterm is one window, one shell, on purpose. For tabs and splits there's tmux, or any terminal
that has them (xfce4-terminal, Konsole, kitty …): slynx runs them all. On a workspace with a
template, slynx-wm itself gives every program tabs (see [Tiling](tiling.md)).

**Which distributions?**
Made on Slackware -current; every release has packages for Slackware, Debian 13 and Arch. Another
distribution: packaging help is very welcome (see [CONTRIBUTING.md](../CONTRIBUTING.md)). It
The packages need OpenSSL 3.2 or newer and glibc 2.34 or newer, so they don't fit Slackware 15.0,
Debian 12 or Ubuntu 24.04. Built from source slynx runs there too (on 15.0, thanks to random_guy):
with OpenSSL 1.1.1 the keyring and slynxvault take Argon2id from libargon2 (Slackware 15.0 has it:
`l/argon2`), the same files as on -current. Without it, `meson setup build -Dkeyring=disabled`
leaves them out. The keyring is the newest part there: tell us how it goes.

**Does slynx go online?**
Only when you press something that says so: More languages… and the holidays' Fetch now. Never
by itself. See [Security](security.md).

**Pirate? Wizard? USS Enterprise?**
Yes. slynxsys → Appearance → Language & locale → More languages…. English, but funny.

**Where do I report a bug?**
On GitHub, or in the LinuxQuestions thread. The session's log helps:
`~/.local/state/slynx/session.log`.
