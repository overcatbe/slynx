# The holodeck: themes

*Captain's log, supplemental. The crew has asked for a change of scenery. I have authorised
holodeck time.*

Everything slynx draws comes from one holo-program (theme): colours, lettering, sizes, corners,
spacing. Change it on [slynxsys → Holodeck](page:desktop/appearance), and every slynx program
follows at once. Programs from other fleets (GTK and Qt programs, browsers) get the lettering
and as much of the look as their own designs allow.

## Choosing and writing holo-programs

The Holodeck has six tabs: **Holo-programs**, **Modify**, **Lettering**, **Viewscreen**,
**Touch** and **Language**.

- [Holo-programs](page:desktop/appearance/Themes) lists your holo-programs and the ones that ship
  with slynx. **Run program** switches to one, **Modify** opens it on the Modify tab,
  **Decommission** removes one of yours (click it twice: the computer asks
  **Really decommission?** first).
- [Modify](page:desktop/appearance/Edit) shows at the top which holo-program you're editing.
  **Log it** keeps your changes. To write a new one instead, enter a name under
  **or create new** (or let 🎲 come up with one) and then Log it. **↺** beside the name restores
  the program as it was last logged. "Computer, end program. Restore from the last save."
- [Lettering](page:desktop/appearance/Fonts): the fonts, and how text is drawn. They're the same
  in every holo-program: **Make it so** writes them into all your logged themes, so switching
  programs never changes your fonts.
- [Viewscreen](page:desktop/appearance/Screen): the screens and their sizes, slynxbar (a status
  display along the bottom, if you want one), how fullscreen games are shown, shadows and fades,
  the decks (workspaces).
- [Touch](page:desktop/appearance/Touch): bigger rows and buttons for fingers, the
  **Long-press**, the **Handle** in a bottom corner, and viewports docking to half the viewscreen.
- [Language](page:desktop/appearance/Language): which language slynx speaks. The universal
  translator, set once.

## One colour, worked out

A holo-program starts from **Tone** (**Dark** or **Light**: night shift or day shift) and
**Your colour**. The **Harmony** plots two more colours from yours on the wheel: **Mono**,
**Analogous**, **Complementary**, **Split**, **Triadic** or **Tetradic**. Your colour is command
gold, the accent (what's chosen, the main button); colour 2 is the helm focus (keyboard focus).

- Drag a dot round the wheel to set course for colour 2 or 3 yourself.
- **↺** beside Your colour works everything out from it again.
- **Starfield** (the desktop): one colour (**Solid**) or a fade (**Fade ↕** or **Fade ↔**) from
  one colour to another.
- **Viewports → Tint**: grey viewports (**None (grey)**), or a hint of **Colour 1**,
  **Colour 2** or **Colour 3**.

## The colours

The harmony works out every colour, so they're stowed away. Open **Colours** (under Viewports)
to set one yourself:

| Colour | Where |
|---|---|
| Hull | the viewports (windows' background) |
| Dark hull | sidebars, the editor |
| Panels, conduits | text fields, buttons, borders and the lines between rows |
| Text, Quieter text | words, and quieter words |
| Red alert | warnings, things that delete |
| All clear | good news, strings in code |

Below them: **Corners**, **Borders**, **Padding** and **Spacing** in px, the **GTK theme** that
GTK programs get, and the **Icons**: slynx's own (**slynx only**), slynx's with another theme as
a backup (**slynx with backup**), or one of your own (**Custom**).

## Lettering (fonts)

**Normal** for everything and **Headings** for headings. Small text takes the normal font, a
bit smaller. The bridge console's font is on [slynxsys → Crew roster → slynxterm](page:desktop/terminal).
Any installed font works; pt sizes grow with the scale, px sizes hold their exact size, so bitmap
fonts like Terminus stay sharp, crisp as a fresh uniform.

On the right, **How text is drawn**: **Smooth edges (antialiasing)**, **Hinting**, and the
**Subpixel order** (**None** draws grey edges, the others colour them for your viewscreen's pixel
layout).
