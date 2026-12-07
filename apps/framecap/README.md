# slynxcap: the frame rate limit (an extra, highly experimental)

**Highly experimental: build it and use it at your own risk.** It runs inside Xorg; if something
goes wrong, switch it off (below) and log in again.

A small Xorg module that makes programs draw fewer frames, instead of throwing away frames they
already drew. slynx-wm gives each window a budget (slynxsys → Appearance → Screen → Frame rate
limit); slynxcap holds back a frame that comes too early, so the program can't start the next one
until its turn. Without this module the setting does nothing, and nothing breaks.

It's an extra because it only loads into the Xorg it was built for (Xorg 21.1 and Xorg 26 differ).
You need Xorg's SDK (`pkg-config xorg-server`; Slackware has it, Debian: `xserver-xorg-dev`,
Arch: `xorg-server-devel`).

**Building and installing** (in this folder):

    make
    make install                 # as root

**Switching it on:** slynxsys → System → Frame rate limit → "On, at every login", then log in again
(the page also says whether the module is there for the Xorg that runs). By hand, as root:

    cp 50-slynxcap.conf /etc/X11/xorg.conf.d/

**Seeing it work:** `grep slynxcap /var/log/Xorg.0.log` says **ready** when the module is loaded.
Want to see it at work? `make clean && make CFLAGS="-O2 -DSLYNXCAP_FRAME_LOG"`, and the log lists
every 30 s which program drew how many frames and how many had to wait.

**Another Xorg** (a test one in /opt, say): build it in a clean folder against that one:

    make clean
    PKG_CONFIG_PATH=/opt/xorg-26/lib64/pkgconfig make
    PKG_CONFIG_PATH=/opt/xorg-26/lib64/pkgconfig make install    # as root

**Getting rid of it:** switch it off there (or `rm /etc/X11/xorg.conf.d/50-slynxcap.conf`) and log in again: Xorg is exactly
as before. `make uninstall` (as root) takes the module away too.

Found something? An issue with your graphics chip, what you did, and the `slynxcap` lines from
Xorg.0.log.
