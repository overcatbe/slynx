# slynxsys: the settings and system program

slynxsys is the single place where slynx is configured: how the desktop looks and behaves, the
hardware, the network, security, the server side and local AI. slynx programs have no settings
windows of their own; their settings are pages in slynxsys.

The bridges that pass settings on to other programs (theme, GTK, Qt, fontconfig, Xresources,
keyboard) live in `apps/bridges/`; see [design.md](design.md).

## The window

```
┌──────────────────┬──────────────────────────────────────────────────┐
│ [ search…      ] │  Security                                        │
│                  │  Open ports · SSH · Browsers · Firewall · …      │
│ Appearance       │  ──────────────────────────────────────────────  │
│ Programs         │                                                  │
│ System           │   (the page; it scrolls when it is long)         │
│ Tools            │                                                  │
│ AI               │                                                  │
│ ▸ Security       │                                                  │
│ Server           │                                                  │
│ Documentation    │  ──────────────────────────────────────────────  │
│                  │  status line                    [Revert] [Apply] │
└──────────────────┴──────────────────────────────────────────────────┘
```

- **Sidebar:** eight areas. An area with several pages shows them as tabs under its title.
- **Search** above the sidebar finds pages by their name, area and tabs, and by the words each page
  lists for itself ("dpi", "port", "ssh").
- **Pages scroll** when they are longer than the window; nothing is squeezed.
- **Apply and Revert** per page. Where a change is visible at once (colours, fonts, keyboard) it
  applies live while you try it; Apply keeps it, Revert reads the files again. Pages that only
  show information have no Apply.
- **Deep links:** `slynxsys --page security/ssh` opens a page directly, so other programs can link
  to it. `slynxsys --apply` restores at login what has to be set again each session (keyboard,
  input, screens).

## The areas

| Area | Pages |
| --- | --- |
| Appearance | Themes, Edit (colours, harmony, shape, scale, shadows and fades), Fonts, Screen (monitors, snap, games straight to the screen), Workspaces (tiling), Touch, Language & locale |
| Programs | Default programs, and the settings of slynxnav, slynxcontrol, slynxbar, slynxterm, millerSX, slynxedit, slynxmail, slynxmedia, slynxshot, slynxlock, slynxsaver, slynxkbd, slynxvault |
| System | Input, Keys, Sound, Network (with Bluetooth), Power, Hardware, Disks, Frame rate limit, Sensors, Monitor, Task manager, Startup |
| Tools | the local services and helpers you run (sites, servers, AI helpers): state, start, stop, logs |
| AI | Defaults, Machines, Chat, Pictures, Voice, Listen, Search |
| Security | Open ports, SSH, Browsers, Firewall, Traffic, Updates, Passwords & keyring |
| Server | Web, WireGuard, Remote machines |
| Documentation | Getting started, Keys, Programs, slynxsys, Themes, Icons, About slynx |

## A page

Every page is one file in `apps/slynxsys/pages/`, described by one table:

```c
const SysPage page_ssh = {
    .area = N_("Security"), .name = N_("SSH"), .id = "security/ssh",
    .words = "ssh keys authorized_keys login remote phone code",
    .about = "...",
    .build = ssh_build,         /* makes its widgets with the form_* calls */
    .load = ssh_load,           /* reads its files into them */
    .apply = ssh_apply,         /* writes them; NULL: nothing to apply */
};
```

slynxsys knows nothing else about a page: adding one means adding a file and one line in
`pages/pages.c`. A group (an area with tabs) lists its pages in a `SysTab` table. A page never
touches another page's files.

## Where settings live

Plain text throughout, so everything can also be changed in an editor and kept under version
control.

- **slynx's own:** `~/.config/slynx/` (the theme, and one file per program: input, nav.conf,
  autostart, miller, …).
- **Other programs' formats** are written by the bridges: GTK's gtk.css, Qt's colour
  scheme, fontconfig, X resources (xrdb), XSETTINGS.
- **AI:** slynx's own, nothing shared with any other program. `~/.config/slynx/models/*.txt` (a model's
  settings: file, eyes, GPU layers, options), `~/.config/slynx/tools/*.txt` (the tools),
  `~/.config/slynx/ai` (models folder, llama-server, LoRA folder). Unknown keys and comments are
  preserved. llama-server is started by slynxsys itself on 127.0.0.1:8080, where chat programs talk to it.

## Privileged actions

slynxsys always runs as the user. Actions that need root (services, the firewall, updates, the SSH
server, disks, the charge limit) go through **one small helper**, `slynx-roothelper`, started
through polkit (`pkexec`) for one action at a time.

- The helper knows a **fixed list of actions**, each with checked arguments. It never runs a
  command it is handed.
- Before asking for the password, the page states exactly what will happen.
- Every action has its own polkit id (`org.slynx.root.services`, `org.slynx.root.firewall`,
  `org.slynx.root.sshd`, `org.slynx.root.disk` …), so a copy in `/etc/polkit-1/actions/` can
  loosen or tighten each one separately.

No part of slynxsys runs as root as a whole program.

## slynx-keyring

Programs keep their secrets (Chromium's password key, Signal's key, mail and chat logins) in a
keyring, through the freedesktop **Secret Service** on D-Bus. Desktops without their own usually
borrow gnome-keyring, which asks for its password whenever the login did not unlock it. slynx
brings its own:

- **slynx-keyring** (`apps/keyring/`): a C program that answers as the Secret Service
  (`org.freedesktop.secrets`) on the session bus: collections, items, search, aliases ("default"
  → "login"), sessions (plain, and the encrypted DH one libsecret prefers). Chromium, Signal and
  every libsecret program keep their secrets there without knowing the difference. libdbus, no
  GLib.
- **Its own small store** on this machine only: `~/.local/share/slynx/keyring/`. A random master
  key (256 bit) encrypts each collection's file with **AES-256-GCM**; the master key itself is
  kept locked with the **login password** through **Argon2id** (slow on purpose). Nothing syncs:
  these keys belong to this machine. OpenSSL's libcrypto does the cryptography.
- **Unlocked at login, asked for once at most**: a PAM module (`pam_slynx_keyring.so`, optional
  in `system-auth`, next to pam_gnome_keyring) takes the login password at login and puts it in
  the user's kernel keyring for a few minutes; slynx-keyring, started by slynx-session, takes it
  from there, unlocks the master key and forgets the password. Only if that didn't happen (another
  way of logging in, or the password changed elsewhere) does it ask, once, in a slynx window.
  Changing the password: the PAM module's password step locks the master key anew.
  Once open, the master key (never the password) waits in the user's kernel keyring for as long as
  the login lasts: leaving slynx and starting it again from the same console asks nothing. The
  PAM module removes it when the login ends; it never touches the disk.
- **Off, or gone**: slynxsys → Passwords & keyring → Switch it off… (`slynx-keyring --disable`: "use =
  no", its D-Bus files removed; what's in it stays, locked) or Delete it… (`--delete`: off, and
  "delete = yes"). The running keyring would write its files back, so they go at the next login:
  `--polkit-only`, which slynx-session starts while it's off, removes master.key and the .kr files
  (and the folder if nothing else is in it) before anything can use them. Switched on again before
  that, the mark is gone. Both say who keeps programs' secrets then: the program the system's
  `org.freedesktop.secrets.service` starts (gnome-keyring, oo7 …), or nobody.
- **root stays out**: root has its own password (polkit asks for it); the keyring is the user's.
- **polkit's agent** (`apps/keyring/polagent.c`) asks for that root password: slynxsys, millerSX's
  Open as root, the disks, the guard. It always runs, keyring or not: with the keyring off,
  slynx-session starts `slynx-keyring --polkit-only`, the agent alone. Switching the keyring on
  takes it over (D-Bus name `org.slynx.PolkitAgent`); the agent-only one leaves polkit and quits.
- **NetworkManager's secret agent** too (`apps/keyring/nmagent.c`): VPN and Wi-Fi passwords that a
  connection leaves to an agent (flags 1, or 2: asked each time) come from the keyring, or a slynx
  window asks for them once ("Remember it" keeps them). Registered on the system bus as
  org.slynx.keyring; only NetworkManager (root) may ask, and the system bus's own rules keep the
  rest out before it. Kept as libsecret keeps them (connection-uuid, setting-name, setting-key),
  as nm-applet does with gnome-keyring on other desktops.
- **Moving over from gnome-keyring**: while it still runs and is unlocked, `slynx-keyring
  --import` reads every collection and item from it as a client and writes them into the new
  store; gnome-keyring's files are left as they are. Only after checking that Chromium and Signal
  still find their keys does slynx-keyring take the name.
- slynxsys' *Passwords & keyring* page shows what is stored for which program, and removes secrets
  of programs that are gone.
- **slynx wants its own keyring in use.** A new user (no `~/.config/slynx/keyring`, no
  gnome-keyring files) gets it at the first login by itself. Anyone else keeps what they have,
  and slynxsys shows a yellow line over every page and a "!" on Security until they move:
  Security → Passwords & keyring → *Move to the slynx keyring…* (*Activate slynx keyring* when there's no
  gnome-keyring to move from) asks for the login password
  (`slynx-keyring --move`: our store opened or made, gnome-keyring's secrets imported, switched
  on), then for root's to let the login open it (`slynx-roothelper keyring-pam on`:
  the three lines below, or pam-auth-update on Debian; authselect systems by hand), and starts
  it. gnome-keyring's files stay; *Back to gnome-keyring* is always there.

### Moving over from gnome-keyring, step by step

Nothing changes until step 4; gnome-keyring keeps its files throughout, so going back is
switching off (step 6).

1. `meson install` puts `slynx-keyring` in `bin/` and `pam_slynx_keyring.so` in
   `lib64/security/` under the prefix (`/usr/local`); neither runs yet.
2. As root, three lines in `/etc/pam.d/system-auth` (all "optional": a problem never stops a
   login). auth and password go **before** `pam_unix`: Slackware has it "sufficient", which ends
   the stack when it succeeds, so nothing after it runs (that's why pam_gnome_keyring, after it,
   never gets the password and gnome-keyring asks later). The slynx module asks for the password itself
   ("Password:"), and pam_unix takes the same one (try_first_pass): typed once. The password
   line goes after pam_pwquality (which asks for the new one) and before pam_unix. It only acts
   for logins (login, xdm, sddm …), never for root or for su/sudo.
   `sed -i '/^auth *sufficient *pam_unix.so/i -auth       optional      /usr/local/lib64/security/pam_slynx_keyring.so' /etc/pam.d/system-auth`
   `sed -i '/^password *sufficient *pam_unix.so/i -password   optional      /usr/local/lib64/security/pam_slynx_keyring.so' /etc/pam.d/system-auth`
   `sed -i '/^-session *optional *pam_gnome_keyring.so/a -session    optional      /usr/local/lib64/security/pam_slynx_keyring.so' /etc/pam.d/system-auth`
   Then log in once on another console (Ctrl+Alt+F2) while a root shell stays open, before
   logging out of the session you're in.

   **On other systems** (the lines differ; without them nothing breaks, the keyring just asks
   for its password once after login):
   - **Debian, Ubuntu and theirs:** nothing to do. `meson install` puts
     `/usr/share/pam-configs/slynx-keyring` there and runs `pam-auth-update --package`, Debian's
     own tool: it adds the three lines to `common-auth`, `common-password` and `common-session`
     ("Additional", after pam_unix, where pam_gnome_keyring sits) and keeps them through updates.
     Out again: `pam-auth-update --remove slynx-keyring`.
   - **Arch:** the same three lines in `/etc/pam.d/system-auth` as on Slackware, but Arch's
     pam_unix lines aren't "sufficient", so the `sed` lines above don't find them: put the auth
     line right before `auth … pam_unix.so`, the password line right before
     `password … pam_unix.so`, the session line at the end. The module's path follows your
     prefix (`/usr/local/lib/security/` on Arch).
   - **Fedora:** `/etc/pam.d/system-auth` is made by authselect, which overwrites changes made by
     hand. Make a profile of your own and put the lines there (the same places as on Arch, in
     its `system-auth` and `password-auth`):
     `authselect create-profile slynx -b local`, edit the two files in
     `/etc/authselect/custom/slynx/`, then `authselect select custom/slynx`.
3. That login (the other console is enough: the kernel keyring is per user, not per session)
   leaves the password for ten minutes. Then, in a terminal of the X session, while
   gnome-keyring still answers:
   `slynx-keyring --import`. The first time it makes the slynx keyring with the login
   password (from the login, or asked in the terminal), then copies every collection and item;
   gnome-keyring may ask for its own password if its keyring is locked.
   `slynx-keyring --list` shows what arrived: names and programs, never a secret.
4. Switch it on: `slynx-keyring --enable`, log out and in. It writes `use = yes` in
   `~/.config/slynx/keyring` (slynx-session then starts slynx-keyring before any program) and
   the user's own D-Bus service files (`~/.local/share/dbus-1/services/`, which win over the
   system's): a call to org.freedesktop.secrets with nobody answering starts slynx-keyring, and
   org.gnome.keyring and the Secret portal's gnome-keyring backend start nothing. As root, the
   two pam_gnome_keyring lines go from system-auth (their `auto_start` started gnome-keyring at
   every login): `sed -i '/pam_gnome_keyring.so/d' /etc/pam.d/system-auth`.
   Chromium and Electron programs (Signal …) choose their keyring by the desktop's name, and
   don't know "slynx": they need `--password-store=gnome-libsecret` in their launcher (a copy
   in `~/.local/share/applications/`; Chromium has it in `/etc/chromium/`). slynx does not
   pretend to be another desktop to avoid this.
5. Check: Chromium shows its saved passwords; Signal starts with its chats.
6. Going back: `slynx-keyring --disable` (and the pam_gnome_keyring lines back), log out and in:
   gnome-keyring answers again, as before.

Tested with test secrets, a private D-Bus and a separate PAM stack (`pam_start_confdir`):
store, look up, replace, search and delete with libsecret's `secret-tool` over the encrypted (DH)
session; the password window; the PAM module's hand-over, a password change, a password changed
elsewhere; repeated imports from another Secret Service.
