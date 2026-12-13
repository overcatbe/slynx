# Erste Schritte

slynx ist ein Desktop für X11: ein Fenstermanager, ein Menü, ein Terminal, ein Editor und ein
Einstellungsprogramm, alles in einem Look. Es steht dir nicht im Weg: keine Leisten, keine Symbole
auf dem Desktop, nichts läuft, worum du nicht gebeten hast.

## slynx starten

Melde dich auf der Konsole an und tippe `slynx`. Das startet X mit der slynx-Sitzung. Zum Gehen
wählst du **Abmelden** im Menü.

Damit `startx` slynx startet, wähle es in `xwmconfig`. Mit einem Login-Manager (SDDM,
LightDM) wählst du **slynx** in seiner Liste der Sitzungen.

## Der Desktop

Der Desktop ist mit Absicht leer. Zwei Dinge öffnen alles:

- **Super** (die Windows-Taste), allein angetippt: **slynxcontrol** erscheint in der Bildschirmmitte.
  Tippe, um Programme und Fenster zu suchen, Eingabe nimmt das erste. Es zeigt auch deine offenen Fenster,
  deine angehefteten Programme, die Uhr, Akku, Ton, Netzwerk, die letzten Benachrichtigungen und das Tray.
  Noch einmal Super, Esc oder ein Klick daneben schließt es.
- **Ein Rechtsklick auf den leeren Desktop**: das **Menü**. Deine Programme nach Kategorien, Terminal hier
  öffnen, Ordner / Datei anlegen, Bildschirm sperren, Bereitschaft, Abmelden, Neu starten, Herunterfahren.

Wenn du trotzdem eine Leiste haben willst (oder bis zu vier, an jedem Rand), schalte **slynxbar** ein, in [slynxsys → Programme → slynxbar](page:desktop/programs/slynxbar). Ein Klick auf ihre Uhr zeigt den Monat.

## Fenster

- Zieh an der **Titelleiste**, um ein Fenster zu verschieben.
- Zieh knapp **außerhalb seines Randes**, um die Größe zu ändern.
- **Alt** + Ziehen mit links irgendwo im Fenster verschiebt es, **Alt** + Ziehen mit rechts ändert die Größe.
- **Doppelklick** auf den Titel oder **□** maximiert; **–** minimiert (es wartet in slynxcontrol);
  **×** oder **Alt+F4** schließt.
- **Alt+Tab** geht zum Fenster davor; gehalten zeigt es alle Fenster dieser Arbeitsfläche, jedes
  mit einer Vorschau.
- **Zwei Monitore oder mehr**: Eine Arbeitsfläche reicht über alle. Ein Fenster maximiert, geht ins
  Vollbild, nimmt eine Hälfte (Super+← / →) und rastet auf dem Monitor ein, auf dem es ist; ein neues
  öffnet sich auf dem Monitor unter der Maus. Eine Kachel-Vorlage gilt auf jedem Monitor. slynxbar
  sitzt auf dem Hauptmonitor (dem primären von xrandr); steckst du einen ab, kommen seine Fenster herüber.

## Einstellungen

Jede Einstellung ist an einem Ort: **slynxsys**. Programme haben keine eigenen Einstellungsmenüs:
Stell die Dinge dort einmal ein und nutz dann einfach das System. Seine Suche findet Seiten so, wie du
sie nennen würdest („wlan“, „akku“, „schrift“).

## Benachrichtigungen

Meldungen von Programmen erscheinen oben rechts und verschwinden nach ein paar Sekunden; wichtige
bleiben, bis du sie anklickst. Die letzten findest du in slynxcontrol.
