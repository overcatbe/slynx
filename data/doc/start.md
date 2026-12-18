# Getting started

slynx is a desktop for X11: a window manager, a menu, a terminal, an editor and one settings
program, all in one look. It stays out of your way: no icons on the desktop, a bar that
hides, nothing running that you didn't ask for.

## Starting slynx

Log in on the console and type `slynx`. It starts X with the slynx session. To leave, choose
**Log out** in the menu.

To make slynx what `startx` starts, choose it in `xwmconfig`. With a login manager (SDDM,
LightDM), pick **slynx** in its list of sessions.

## The desktop

The desktop is empty on purpose. Two things open everything:

- **Super** (the Windows key), tapped alone: **slynxcontrol** takes the whole screen. Your pinned
  programs, **All apps**, every open window as a live picture, the clock, battery, sound, network,
  the latest notifications and the tray. Super again, Esc or a click on empty space closes it.
- **A right click on the empty desktop**: the **menu**. Your programs by category, then two
  flyouts: **Tools** (Run, a terminal here, Create folder / file) and **Session** (Lock, Suspend,
  Log out, Restart, Shut down).

**slynxbar** waits hidden at the bottom edge: move the mouse there. Keep it in sight, add more (up
to four, one at each edge) or switch it off in [slynxsys → Programs → slynxbar](page:desktop/programs/slynxbar). A click on its clock shows the month.

## Windows

- Drag the **title bar** to move a window.
- Drag just **outside its edge** to resize it.
- **Alt** + left drag anywhere in a window moves it, **Alt** + right drag resizes it.
- **Double-click** the title, or **□**, to maximise; **–** minimises (it waits in slynxcontrol);
  **×** or **Alt+F4** closes.
- **Alt+Tab** goes to the window before; held, it shows all of this workspace's windows with a
  preview each.
- **Two monitors or more**: one workspace spans them all. A window maximises, goes fullscreen,
  takes a half (Super+← / →) and snaps on the monitor it's on; a new one opens on the monitor under
  the mouse. A tiling template counts on every monitor. slynxbar sits on the main monitor (xrandr's
  primary); unplug one, and its windows come over.

## Settings

Every setting is in one place: **slynxsys**. Programs have no settings menus of their own:
set things once there, then just use the system. Its search finds pages by what you'd call them
("wifi", "battery", "font").

## Notifications

Messages from programs appear top right and go after a few seconds; important ones stay until
you click them. The recent ones are in slynxcontrol.
