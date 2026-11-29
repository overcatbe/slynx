# Liveries (themes)

Everythin' slynx draws comes from one livery: colours, letterin', sizes, corners, spacin'. Change
it in [slynxsys → Livery](page:desktop/appearance), and every slynx program falls in line at once,
or gets keelhauled. Programs that aren't slynx's (GTK and Qt programs, browsers) get the
letterin' and as much o' the look as the stubborn bastards allow.

## Choosin' and makin' liveries

Livery has six tabs: **Liveries**, **Edit**, **Lettering**, **Screen**, **Touch** and **Lingo**.

- [Liveries](page:desktop/appearance/Themes) lists yer own liveries and the ones that come with
  slynx. **Use** slaps one on the hull, **Edit** opens it on the Edit tab, **Sink** sends one o'
  yers to the bottom (click it twice, so ye don't scuttle the wrong one with a fat finger).
- [Edit](page:desktop/appearance/Edit) shows at the top which livery ye're messin' with. **Stow it**
  keeps yer changes. To make a new one instead, type a name under **or build a new one** (or let
  🎲 cook one up, if yer own head's empty) and then Stow it. **↺** beside the name drags the livery
  back to how it was last stowed, for when ye've made a right bloody mess of it.
- [Lettering](page:desktop/appearance/Fonts): the fonts, and how text is drawn. They're the same in
  every livery: Make it so writes them into all yer stowed liveries, so switchin' liveries never
  buggers up yer fonts.
- [Screen](page:desktop/appearance/Screen): the screens and their sizes, slynxbar (a bar at the
  bottom, if ye must), how fullscreen games are shown, shadows and fades, the decks (workspaces).
- [Touch](page:desktop/appearance/Touch): bigger rows and buttons for fat fingers, the long-press,
  the handle in a bottom corner, and windows snappin' to half the screen.
- [Lingo](page:desktop/appearance/Language): which damn language slynx speaks.

## One colour, worked out

A livery starts from **Tone** (Dark or Light) and **Yer colour**. The **Harmony** picks two more
colours from yers on the wheel: Mono, Analogous, Complementary, Split, Triadic or Tetradic. Yer
colour is the accent (what's chosen, the main button), Colour 2 the keyboard focus.

- Drag a dot round the wheel to pick Colour 2 or Colour 3 yerself.
- **↺** beside Yer colour works the whole bloody lot out from it again.
- **Deck**: one colour (Solid) or a gradient (↕ or ↔) from one colour to another.
- **Windows → Tint**: grey windows, or a hint o' Colour 1, 2 or 3.

## The colours

The harmony works out every colour, so they're folded away where ye can't fiddle with them by
accident. Open **Colours** (under Windows) to set one yerself:

| Colour | Where |
|---|---|
| Background | the windows |
| Dark background | sidebars, the editor |
| Fields, lines | text fields, buttons, borders and the lines between rows |
| Text, Quieter text | words, and words that mutter under their breath |
| Danger | warnings, things that sink stuff |
| All good | good news, strings in code |

Below them: **Corners**, **Borders**, **Padding** and **Spacing** in px, the **GTK theme** that GTK
programs get, and the **Icons**: slynx's own (slynx only), slynx's with another icon theme as a
backup (slynx with backup), or one o' yer own (Custom).

## Lettering (fonts)

**Normal** for everythin' and **Headings** for headings. Small text takes the normal font, a bit
smaller. The terminal's font is on [slynxsys → The crew → slynxterm](page:desktop/terminal). Any
font ye've got aboard works; pt sizes grow with the scale, px sizes stay exact, so bitmap fonts
like Terminus stay sharp as a bosun's tongue.

On the right, how text gets painted: smooth edges (antialiasing), hinting, and the subpixel order
(None draws grey edges, the others colour them for yer screen's pixel layout, so stop squintin').
