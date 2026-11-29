# Captain's log: taking command

*Captain's log, stardate 2026.11. We have taken command of a new vessel. Her name is slynx.
She is lean, quiet and answers to her captain alone.*

slynx is a desktop for X11: a window manager, an ops panel, a bridge console, an editor and one
ship's systems program, all in one livery. She stays out of your way: no clutter on the
bridge, no icons on the main viewscreen, nothing running that you didn't order.

## Coming aboard

Come aboard at the console and type `slynx`. It starts X with the slynx session. To leave, choose
**Leave the bridge** in the ops panel.

To make slynx what `startx` starts, choose it in `xwmconfig`. With a login manager (SDDM,
LightDM), pick **slynx** in its list of sessions.

## The bridge

The bridge (the desktop) is empty on purpose. A clean bridge is a happy bridge. Two things open
everything:

- **Super** (the Windows key), tapped alone: **slynxcontrol** comes up in the middle of the screen.
  Type to scan for programs and viewports, Enter engages the first. It also shows your open
  viewports, your crew on station (pinned programs), the chronometer, power cells, audio,
  subspace comms, recent hails and the auxiliary panel (the tray).
  Super again, Esc or a click beside it dismisses it.
- **A right click on the empty bridge**: the **ops panel** (the menu). Your programs by category,
  **Open console here**, **Create bay…** / **Create record…** / **Create launcher…**,
  **Lock out the bridge**, **Leave the bridge**, **Cold restart**, **Power down**.

If you'd like a status display along the bottom after all, switch on **slynxbar** in [slynxsys → Crew roster → slynxbar](page:desktop/programs/slynxbar). Make it so.

## Viewports (windows)

- Drag the **title bar** to move a viewport.
- Drag just **outside its edge** to resize it.
- **Alt** + left drag anywhere in a viewport moves it, **Alt** + right drag resizes it.
- **Double-click** the title, or **□**, for full magnification (maximise); **–** sends it to
  standby (it waits in slynxcontrol); **×** or **Alt+F4** says "Dismissed" and closes it.
- **Alt+Tab** goes to the next viewport.

## Standing orders (settings)

Every setting is in one place: **slynxsys**, the ship's systems. Programs have no settings
menus of their own: give your standing orders once there, then just fly the ship. Its scan finds
pages by what you'd call them ("wifi", "battery", "font"). "Computer, find the battery." It will.

## Incoming hails (notifications)

Messages from programs appear top right and leave after a few seconds; important ones stay on
screen until you acknowledge them with a click. The recent ones are logged in slynxcontrol.
