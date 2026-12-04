# Principles

1. **X11, and only X11.** No Wayland, on purpose (perhaps XLibre later, let's see).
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
