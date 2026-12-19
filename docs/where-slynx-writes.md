# Where slynx writes

slynx is a desktop, not a theme: like XFCE or KDE, it writes its settings where GTK, Qt and
fontconfig look for them, but only while you're in it. Here is every place outside its own folders, so
nothing is a mystery.

Only a slynx **session** does that. Its programs started in XFCE, KDE or any other desktop change nothing
there by themselves.

## In your home, during a slynx session

Written at login and when you change the theme. **At logout it's taken out again and what you had comes
back**, so your other desktops look as before:

- `~/.config/gtk-3.0/gtk.css` and `~/.config/gtk-4.0/gtk.css`: a block between
  `slynx theme: start` and `slynx theme: end`. Everything else in those files stays as it was.
- `~/.config/fontconfig/conf.d/50-slynx.conf`: how text is drawn (antialiasing, hinting).
- `~/.config/kdeglobals`: the colours and fonts for Qt and KDE programs. Yours wait in
  `~/.local/state/slynx/theirs` meanwhile.

You want slynx's look everywhere: slynxsys → Appearance → **slynx's colours in other desktops too**.

After a crash there was no logout: `/etc/xdg/autostart/slynx-leave.desktop` does it when another desktop
starts. If there's nothing to do, it does nothing.

## In your home, and it stays

- `~/.local/share/color-schemes/slynx.colors`: the same colours as a colour scheme, which KDE, Krita and
  other programs with a theme menu of their own list as "slynx".
- missing home folders (Desktop, Documents …) and `~/.config/user-dirs.dirs`, through
  `xdg-user-dirs-update`, as other desktops do.

## In your home, only when you choose something

- `~/.config/mimeapps.list`: default programs
- `~/.config/gtk-3.0/bookmarks`: bookmarks in millerSX
- `~/.local/share/icons/slynx-colors`: slynx's icons with their colours written in, for GTK and Qt
  (Appearance → Render slynx icons for GTK; about 4 MB; switched off, it goes)
- `~/.local/share/dbus-1/services`: the slynx keyring's files, once you switch it on (they make every
  program's passwords go to slynx-keyring, in your other desktops too)

## slynx's own

`~/.config/slynx` (slynxmail's mailboxes too), `~/.cache/slynx`, `~/.local/share/slynx` (the keyring,
slynxvault, slynxcal's lists, your own languages), `~/.local/state/slynx` (the session's log). Two
programs keep a folder of their own beside them: `~/.cache/slynxmail` (copies of your mails) and
`~/.local/state/aicovesx` (AIcoveSX's log and the backups of files an AI changed). AIcoveSX's
personas, chats and writing are yours, in `~/AIcoveSX`; so are slynxmedia's recordings in
`~/slynxmedia` and the AI models you download in `~/models` (both folders: yours to change in slynxsys).
slynxart's pictures, your looks and their LoRAs are in `~/.local/share/slynx` (`slynxart/pictures`, `looks`,
`loras`). While it's open, a LoRA from elsewhere is linked into `~/AIcoveSX/personas/.slynxart`, the only place
the picture server reads (from another disk: copied); it goes when slynxart closes. On another machine that
paints, the copy stays.

## The system, at install

- `/etc/rc.d/rc.slynx-guard` (**off** by default) and one block each in `/etc/rc.d/rc.local` and
  `/etc/rc.d/rc.local_shutdown`:

  ```sh
  # the slynx traffic guard (on while rc.slynx-guard is executable)
  if [ -x /etc/rc.d/rc.slynx-guard ]; then
    /etc/rc.d/rc.slynx-guard start
  fi
  ```

  It only does something while `rc.slynx-guard` is executable. A missing file is made with a
  `#!/bin/sh` line first; nothing else in them is touched.
- on systemd: `slynx-guard.service` and `slynx-firewall.service`, not enabled.

## The system, only when you apply it in slynxsys (with the root password)

- Firewall: `/etc/slynx/firewall.conf`, `/etc/rc.d/rc.firewall`
- Traffic guard: `/etc/slynx-guard/never`, `/var/log/slynx-guard.log` (only while it runs)
- SSH: `/etc/ssh/sshd_slynx.conf`, one Include line at the top of `sshd_config`, and for phone codes
  one line in `/etc/pam.d/sshd`
- Passwords & keyring → Move: three optional lines in `/etc/pam.d/system-auth`
- Browsers: `slynx.json` in the browser's managed policies
- WireGuard: `/etc/wireguard/NAME.conf`
- Input → your own keyboard layouts: `/usr/share/X11/xkb/symbols/NAME`, X's own folder, the only
  place setxkbmap looks. Only files with slynx's line on top (`// slynx: your own layout`) are
  written or deleted; X's own layouts and files put there by hand are never touched. `slynx-clean`
  leaves them too: they're yours.

## Going back: slynx-clean

`slynx-clean` takes it all back out. It comes with slynx: run it **before** removing the package.
Removed already? The same script is in the source and on GitHub:
[extras/slynx-clean](https://raw.githubusercontent.com/overcatbe/slynx/main/extras/slynx-clean)
(`sh slynx-clean`).

```sh
slynx-clean                 # shows what it would take away, changes nothing
slynx-clean --do            # as you: your home (the gtk.css blocks, 50-slynx.conf, slynx's colours in kdeglobals,
                            #   slynx.colors, the GTK icon copy, the keyring's D-Bus files)
slynx-clean --do            # as root: the system (rc.slynx-guard and its rc.local blocks, the log,
                            #   slynx's rc.firewall, its SSH and PAM lines, the browsers' slynx.json)
slynx-clean --do --own      # also slynx's own folders, after asking
```

Before `--own` asks, it says what of yours goes with those folders: slynxmail's mailboxes, slynxvault's
passwords, the keyring, slynxcal's lists (export what you want to keep first). Your own lines in
those files stay, `~/AIcoveSX` and `/etc/wireguard` are never touched.
