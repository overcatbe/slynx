# Programme

Die Programme, die mit slynx kommen. Keins davon hat ein Einstellungsmenü: Ihre Einstellungen sind in
slynxsys.

## slynxsys: ein Ort für jede Einstellung

Der ganze Rechner in einem Fenster: wie slynx aussieht, seine Programme, das System (Tastatur, Ton,
Netzwerk, Energie, Hardware, Sensoren, was startet), die KI darauf, wie sicher er ist und was er anbietet.
Keins der slynx-Programme hat ein eigenes Einstellungsmenü: Du stellst die Dinge hier ein, einmal.

Die Suche oben links findet jede Seite nach dem, was darauf steht. Eine Seite mit etwas zum Speichern hat
unten Übernehmen und Zurücksetzen.

`slynxsys --page system/sound` öffnet direkt eine Seite; `slynxsys --list` zeigt die Namen aller Seiten.

## slynxnav: das Menü

Ein Rechtsklick auf den leeren Desktop öffnet es, an der Maus: slynxsys ganz oben, deine Programme in
deinen Kategorien, ein Terminal hier, Ordner / Datei anlegen, Bildschirm sperren, Bereitschaft, Ruhezustand (nur
wenn der Rechner kann: Swap und Resume eingerichtet), Abmelden, Neu starten und Herunterfahren (die letzten drei
fragen erst).

Was es zeigt und in welcher Reihenfolge, stellst du in [slynxsys → Programme → slynxnav](page:desktop/slynxnav) ein: Hak Programme an oder zieh
sie in dein Menü, sortiere es durch Ziehen, Rechtsklick dort für Kategorien. Alle zeigen im Menü
zeigt kurz jedes Programm. Icons in the menu (zuerst aus): jedes Programm mit seinem Symbol, jede
Kategorie mit dem von slynx.

## slynxcontrol: alles auf der Super-Taste

Tipp Super an (die Windows-Taste) oder im Touch-Modus den runden Griff, und es nimmt den ganzen Bildschirm ein, über
einem abgedunkelten Desktop: der Name deines Computers, darunter deine angehefteten Programme (groß genug für Finger),
**Alle Programme** (jedes Programm, A bis Z, Seite für Seite) und **Einstellungen**; darunter jedes offene Fenster
als Livebild, egal auf welcher Arbeitsfläche (ein kleines W2 sagt, wo, wenn du mehr als
eine hast; minimierte Fenster warten auch hier). Rechts Datum und Uhrzeit, Akku, Lautstärke, Netzwerk,
das Tray und die letzten drei Meldungen. Noch einmal Super, Esc, ein Tippen auf freie Fläche oder eine Auswahl
schließt es.

Welche Programme daran angeheftet sind: [slynxsys → Programme → slynxcontrol](page:desktop/slynxcontrol).

## slynxbar: eine Leiste, wenn du eine willst

slynx braucht keine Leiste, aber wenn du eine möchtest: [slynxsys → Programme → slynxbar](page:desktop/programs/slynxbar) schaltet sie ein.
Bis zu vier Leisten, alle gleich: jede an dem Rand, den du wählst (unten, oben, links oder rechts; links und
rechts stehen sie, nur Symbole, außer die Leiste ist breit), so dick du willst und mit dem, was du für sie
ankreuzt. Alles wird dort eingestellt, nichts an der Leiste selbst. Ein Rand, eine Leiste: stellst du eine dorthin, wo schon eine ist, tauschen sie; die Zeile oben sagt, wo jede ist (Leiste 1 · Unten, Leiste 3 · aus). „Fenster aller Arbeitsflächen“ (ein Schalter für alle Leisten, aus, solange du ihn nicht einschaltest) zeigt nach den Fenstern dieser Fläche die der anderen, gedimmt, mit A2 · vor dem Titel; ein Klick geht dorthin. Leiste 1, wie sie kommt, von links nach rechts: das Menü, deine angehefteten Programme und die offenen Fenster dieser Arbeitsfläche
(ein Klick holt eins nach vorn, ein Klick auf das vorderste minimiert es, × schließt es). Rechts:
das Tray, die Nummern der Arbeitsflächen (wenn es mehr als eine gibt: ein Klick oder das Mausrad
wechselt), das Netzwerk, der Ton, die Zwischenablage und Datum und Uhrzeit.

- Arbeitsflächen: mit „Fenster beim Zeigen auf eine Arbeitsfläche“ eingeschaltet
  (wie es kommt aus) zeigt die Maus, die auf einer Nummer ruht, diese Arbeitsfläche klein: jedes
  Fenster ein Rahmen dort, wo es ist, mit Symbol und Titel, das vorderste markiert. Ein Klick auf ein
  Fenster geht zu ihm, ein Klick daneben zur Arbeitsfläche. Nur wo sie sind, keine Bilder: slynx-wm
  versteckt die Fenster anderer Arbeitsflächen.
- Netzwerk: Kabel oder WLAN mit seiner Stärke, ein kleines Schloss, solange ein VPN läuft. Ein Klick öffnet
  [Netzwerk](page:system/network), ein Rechtsklick listet deine VPNs zum Ein- oder Ausschalten.
- Ton: Ein Klick öffnet ein kleines Fenster mit einem Lautstärkeregler, Stumm und dem Weg zu [Ton](page:system/sound);
  das Mausrad macht lauter oder leiser, ein Mittelklick schaltet stumm.
- Zwischenablage: wird gezeigt, solange slynxclip läuft; ein Klick zeigt, was du vorher kopiert hast (wenn der Verlauf an ist).
- Tastatur (in slynxsys → slynxbar hinzufügen): die Belegung, die gerade gilt, mit ihrem Namen (my_keyboard, de). Ein Klick zeigt die aktiven Belegungen aus [Eingabe](page:system/input), die aktuelle abgehakt; ein Klick auf eine andere wechselt. Es folgt Win + Leertaste und jedem anderen Wechsel sofort.
- Musik: was spielt, von jedem Player, der MPRIS spricht (Strawberry, VLC, Spotify, die Browser),
  und von MPD, wenn seine Adresse eingetragen ist. Ein Klick: Abspielen, Stopp, weiter, die Player;
  „Immer diesen vorziehen“ bleibt bei deinem, wann immer er offen ist. Ein Rechtsklick: die
  Einstellungen (Knöpfe auf der Leiste, MPD, ein Playlist-Editor).
- Uhr: die Zeit, wie slynxsys → slynxbar → Elemente → Uhr sie einstellt (24 oder 12 Stunden, das
  Datum, Sekunden). Ein Klick öffnet den Kalender neben der Leiste: ein, zwei oder drei Monate
  untereinander, heute und die Wochenenden in den Farben des Themas, das Mausrad oder ‹ › für die
  Monate davor und danach, ein Klick auf den Namen eines Monats zurück zu heute; Escape oder ein
  Klick daneben schließt ihn. Nichts zum Ausfüllen. Ein Rechtsklick auf die Uhr öffnet
  [ihre Einstellungen](page:desktop/programs/slynxbar/Widgets): der erste Tag der Woche, wie viele
  Monate, ein eigenes Kalenderprogramm (sein Knopf unter den Monaten) und gesetzliche Feiertage,
  wenn du willst (aus, bis du es einschaltest): ein Land und Jetzt holen, das die des letzten,
  dieses und nächsten Jahres von Nager.Date (nagerholidays.com) holt; nur Land und Jahr werden
  gesendet. Sie erscheinen getönt mit einem Punkt, ihre Namen unter jedem Monat. Der Kalender
  selbst geht nie online.

Wird eine Leiste voll, behält die rechte Seite (das Tray, der Status, die Uhr) ihren Platz. Angeheftete
Programme, die nicht passen, kommen hinter ein **»**, ein Klick listet sie (eine Schublade als Untermenü). Die
Fenster werden schmaler, bis auf ihr Symbol; dann werden die Programme mit den meisten Fenstern gruppiert, ein
Knopf je Programm (ein Klick listet seine Fenster, minimierte leise), bis sie passen, und wieder getrennt, sobald
Platz ist; danach kommt der Rest hinter sein eigenes **»**.

Sie kann sich verstecken, bis die Maus den unteren Rand berührt. Was sie zeigt, und die Uhr (Uhrzeit, Datum und
Uhrzeit, mit Sekunden): ihre eigene Seite. Sie fragt nichts ständig neu ab: Netzwerk, Ton und
Zwischenablage sagen ihr Bescheid, wenn sie sich ändern.

## slynx-wm: die Fenster

Zeichnet die Rahmen und Titelleisten der Fenster und bringt sie ohne Tearing auf den Bildschirm. Zieh an einer
Titelleiste, um ein Fenster zu verschieben. Ein Rechtsklick auf den Desktop öffnet das Menü, ein Antippen von Super öffnet
slynxcontrol.

Arbeitsflächen: eine zu Beginn, bis zu acht ([slynxsys → Aussehen → Arbeitsflächen](page:desktop/appearance/Workspaces)). Strg+Alt+← und → oder
Strg+Alt+1 … 8 wechseln zwischen ihnen; mit Umschalt kommt das Fenster, in dem du bist, mit.

Kacheln: eine Arbeitsfläche kann eine Vorlage haben, auf derselben Seite: Hälften, oben und unten,
Drittel oder 2×2. Zieh die Linien im Bild, bis es passt, wähl für jeden Bereich ein Programm (ein
Terminal bekommt auch einen Ordner), Übernehmen. Ab dann:

- beim Anmelden starten diese Programme in ihren Bereichen (4 Terminals warten auf Arbeitsfläche 2);
- das Programm eines Bereichs kommt in seinen Bereich; alles andere, was du dort öffnest, nimmt einen
  leeren Bereich, sonst einen Reiter im Bereich, in dem du arbeitest;
- mehrere Fenster in einem Bereich sind ein Stapel: Reiter in der Titelleiste, ein Klick oder
  Super+PgUp / PgDn wechselt;
- auf einer Arbeitsfläche mit Vorlage schwebt nichts frei: zieh ein Fenster (oder einen Reiter eines
  Stapels) in einen anderen Bereich, er leuchtet auf, loslassen, und es ist dort;
- das Fenstermenü (Alt+Leertaste) hat Auf Arbeitsfläche → Arbeitsfläche 2 → Bereich 1 … 4;
- Abstand: Platz zwischen den Bereichen und rundherum (0 … 32 px); ein Rechtsklick dort öffnet das Menü.

Neu starten heißt: das Programm neu starten, nicht seine Reiter, offenen Dateien oder ssh-Sitzungen.
Vorlage entfernen setzt wirklich alles zurück: die Fenster der Arbeitsfläche schließen sich, ihre
Einrichtung ist vergessen.

Firefox kommt ohne Titelleiste: es zeichnet dort seine Tabs, bekommt deshalb keinen slynx-Rahmen und
lässt sich nicht in eine Zone ziehen. Schalte seine Titelleiste ein: Rechtsklick auf seine Tabs →
Symbolleiste anpassen… → Titelleiste ankreuzen (unten links).

## slynxterm: das Terminal

Ein Fenster, eine Shell, keine Tabs. Farben, Schrift und was der Rechtsklick tut, stellst du ein in
[slynxsys → Programme → slynxterm](page:desktop/terminal). Es versteht alles, was ein modernes Terminalprogramm braucht
(vim, mc, htop und Ähnliche, Farben, die Maus), behält 5000 Zeilen zum Zurückblättern und kopiert und
fügt ein wie andere X-Programme: mit der Maus auswählen, mit der mittleren Taste einfügen, oder
Strg+Umschalt+C und Strg+Umschalt+V.

`slynxterm -d folder` startet in diesem Ordner, `slynxterm -e command` führt darin einen Befehl aus. Wo ein neues
startet, sagt Startet in (Persönlicher Ordner, Desktop oder ein Ordner von dir); in einem Ordner geöffnet
(millerSX, Neues Fenster) startet es dort.

Auf dem Tab **Funktionen** in slynxsys: ein **eigener Startbefehl** statt deiner Shell (`bash -l`,
`tmux new -A -s main`, `ssh myserver` …; ein Programm, das slynx verlangt, etwa ssh aus slynxsys oder ein
Update, startet weiterhin; schlägt dein Befehl fehl, bleibt das Fenster offen und sagt, wie er endete), und
**Vorschläge beim Tippen** (bash): der Rest eines Befehls, leise hinter dem Cursor, aus dem in diesem Fenster
Getippten, deinem bash-Verlauf, dann der eigenen Liste von slynx mit häufigen Befehlen. → übernimmt ihn; er
wird nie von selbst ausgeführt. bash markiert dafür selbst seine Eingabezeile (nichts wird in deine .bashrc
geschrieben); wo es keine Markierung gibt (eine andere Shell, eine Passwortabfrage, vim, ssh, tmux), wird
nichts vorgeschlagen.

## millerSX: der Dateimanager

Deine Dateien in Miller-Spalten: Jeder Ordner von `/` bis dorthin, wo du bist, steht in einer eigenen Spalte,
und was du wählst, wird rechts gezeigt: ein Bild, an den Bereich angepasst, Seite 1 eines PDFs, ein Einzelbild
eines Videos, das Cover einer Musikdatei, der Anfang einer Textdatei, was in einem Archiv ist, und die Details
(Größe, Datum, Rechte, Besitzer); ein Doppelklick auf ein Bild öffnet es. Ein Ordner zeigt seine
Bilder als Galerie oder, wenn du willst, als Liste mit Größe, Typ, Datum, Rechten und Besitzer:
die Leiste oben in der Vorschau eines Ordners schaltet alle Ordner zwischen Galerie und Details um
(ebenso slynxsys → Programme → millerSX → Ordner zeigen); ein Klick auf eine Spaltenüberschrift
sortiert den Ordner. Rechtsklick → „…“ sortieren gibt einem Ordner seine eigene Reihenfolge. Den
Anfang einer Textdatei und die Liste eines Archivs kannst du lesen und kopieren: mit der Maus über die
Zeilen ziehen, dann Strg+C (oder ein Mittelklick in einem anderen Programm); hineinschreiben lässt
sich dort nichts.

Oben entlang: Hoch, Persönlicher Ordner, `/` (Computer: deine Platten, USB-Sticks und Freigaben, mit Einhängen und sicherem
Entfernen), Lesezeichen, der Ort (tipp einen Pfad, Eingabe geht hin), Suchen und das Menü (neues Fenster,
Einstellungen, Suchen, als root öffnen, versteckte Dateien).

- Die Lesezeichen sind dieselben, die millerX, Thunar und die Dateidialoge zeigen. Das Menü setzt ein Lesezeichen
  für den Ordner, in dem du bist (Strg+D), oder entfernt es, und öffnet den Papierkorb.
- Der Papierkorb öffnet sich in einem eigenen Fenster (schließ es, und du bist, wo du warst), mit allem im
  Papierkorb von jeder Platte, nach Name, Löschdatum, ursprünglichem Ort oder Größe: Zurücklegen (Eingabe) bringt es zurück,
  wo es war, Endgültig löschen (Entf) und Papierkorb leeren fragen erst.
- Der Papierkorb hat auch einen eigenen Knopf in der Werkzeugleiste: ein Klick öffnet ihn, ein Rechtsklick leert ihn.
  Sein Symbol ist eine Katze, die schläft, solange der Papierkorb leer ist, und sich übergibt, wenn er voll ist.
  slynxsys → Programme → millerSX → Papierkorb nimmt den Knopf oder die Zeile in den Lesezeichen weg oder zeigt einen Eimer.
- Zieh am rechten Rand einer Spalte, um sie breiter oder schmaler zu machen; ein Doppelklick auf den Rand stellt sie zurück.

- Pfeiltasten bewegen durch die Spalten, Eingabe öffnet (eine Datei mit ihrem Programm), Tippen springt zu einem Namen.
- Nichts läuft, ohne zu fragen: Ein Programm sagt, dass es eins ist (egal wie es heißt), ein Starter zeigt den
  Befehl, den er ausführen würde, ein Skript fragt, ob es laufen soll oder ob du es lesen willst.
- Kopieren und Einfügen klappt auch mit anderen Dateimanagern (Thunar, millerX, Dateidialoge). Ein gewählter
  Ordner bekommt, was du einfügst. Ziehen und Ablegen auch: Strg kopiert, Umschalt verschiebt, beide verknüpfen, Alt oder
  Ziehen mit der rechten Taste fragt.
- Entf legt Dinge in den Papierkorb (denselben Papierkorb, den andere Dateimanager nutzen), Umschalt+Entf löscht
  endgültig, nachdem es gefragt hat. Wenn schon etwas da ist, wählst du: Überspringen, Beide behalten, Ersetzen oder
  Zusammenführen. Kopieren und Verschieben laufen im Hintergrund.
- Das Rechtsklick-Menü: Öffnen mit (deine Programme dafür, Anderes Programm…, Dateityp prüfen),
  Als Standard festlegen, Archive (Hier entpacken, Entpacken nach…, Packen …), Zwei vergleichen, Prüfsummen, Pfad kopieren,
  Terminal hier öffnen, Eigenschaften (Alt+Eingabe, auch die Rechte) und Als root öffnen.
- Packen … öffnet ein Fenster: Name und Art (zip, tar.gz, tar.xz, tar.zst, 7z), wo es gespeichert
  wird (Wählen… nimmt einen anderen Ordner), wie stark gepackt wird (Keine, Schnell, Normal, Am
  besten) und, bei zip, ein Passwort (mindestens 12 Zeichen, zweimal getippt; AES-256 oder
  ZipCrypto). Kein Passwort: ein normales zip.
- Ein verschlüsseltes zip fragt beim Entpacken zuerst nach seinem Passwort; ein falsches fragt
  noch einmal. Verschlüsselte 7z- oder rar-Archive öffnet 7-Zip oder ein anderes Archivprogramm
  (Öffnen mit …).
- Eigenschaften zeigt die Rechte als Zahl (755), die du tippen kannst: Eingabe oder das Schließen
  des Fensters wendet sie an, auch auf mehrere Einträge auf einmal. Die Häkchen folgen ihr.
- Eigenschaften eines Ordners: Alles darin … setzt eine Zahl für alle Dateien darin und eine für
  alle Ordner, so tief es geht. Links wird nicht gefolgt, andere darin eingehängte Laufwerke
  bleiben unberührt, und was sich nicht ändern ließ, steht am Ende in einer Liste.
- Die Spalten folgen Änderungen auf der Platte von selbst.
- Suchen (Strg+F) findet Namen, die enthalten, was du tippst, in dem Ordner, in dem du bist, und in jedem Ordner
  darunter. Wähl einen Fund, um ihn rechts zu sehen, Eingabe öffnet ihn in den Spalten, Escape geht zurück.
- Mehr Spalten als hineinpassen: Die älteren rutschen nach links weg. Die Leiste unter den Spalten,
  Umschalt+Mausrad oder Kippen des Mausrads blättern sie sanft; eine Auswahl zeigt wieder die neueste.
- Als root (Als root öffnen) werden für die Vorschau keine Bilder, Videos, PDFs oder Archive gelesen: nur
  ihre Details.

Seine Einstellungen: [slynxsys → Programme → millerSX](page:desktop/programs/millersx) (auch Strg+,).
`millersx folder` öffnet dort.

## slynxedit: der Editor

Für Code und Text. Links: der Ordner, in dem du arbeitest, den du im Feld darüber wählst
(er wird gemerkt). Dateien öffnen sich als Tabs; ein • auf einem Tab heißt, sie ist nicht gespeichert. Neu laden, rechts
von den Tabs, ist für eine Datei da, die sich auf der Platte geändert hat, während deine nicht gespeichert ist. Der Rand zwischen Ordner und Dateien ist ein Griff: zieh ihn, um den Ordner breiter oder
schmaler zu machen; fast zugezogen, verschwindet der Ordner. Ein Doppelklick darauf oder Strg+B blendet ihn aus oder ein.

Oben: **Datei** (Neu, einen Ordner oder eine Datei öffnen, wie beim letzten Mal öffnen, Speichern, Speichern unter,
Schließen) und **Text** (Kommentar an oder aus, Zeilen und Wörter zählen, nebeneinander, und die Farben, Kodierung
und Zeilenenden der Datei). Eine Datei bleibt, wie sie war: UTF-8 oder Latin-1, Linux- (LF) oder Windows-Zeilenenden
(CRLF); Text → Kodierung oder Zeilenenden (oder ein Rechtsklick auf ihren Tab) ändert das fürs nächste Speichern.

Ein Fenster: eine Datei, die du öffnest, während slynxedit offen ist, kommt dort als Tab hinein. Der Rechtsklick auf einen
Tab gibt ihr ein **eigenes Fenster** oder stellt sie **nebeneinander**; oder zieh ihn: an eine andere Stelle der Tabs, auf
die linke oder rechte Hälfte des Editors (nebeneinander), auf ein anderes slynxedit-Fenster oder auf den Desktop (ein
eigenes Fenster). Was nicht gespeichert ist, geht mit. Datei → Neues Fenster öffnet ein zweites.
Nebeneinander hat jede Spalte ihre eigenen Tabs; ein Tab, in die andere Reihe gezogen, kommt in diese Spalte. Ein
Fenster, dessen letzter Tab weggezogen wurde, schließt sich.

- Farben je nach Sprache: C, Shell, Python, PHP, JavaScript, CSS, HTML, Lua, Markdown, JSON,
  Konfigurationsdateien, Perl, YAML, SQL, Rust, Go und BBCode (Forenbeiträge: Tags, die Zitate leise).
  Die Farben kommen aus deinem Thema. Ein Rechtsklick auf den Reiter einer Datei → Farben wählt sie
  von Hand (BBCode in einer .txt …), solange sie offen ist.
- Eine Datei, die ein anderes Programm auf der Platte ändert (eine KI, ein Skript, git), wird von selbst neu geladen. Wenn du
  sie auch geändert und nicht gespeichert hast, überschreibt slynxedit deine Arbeit nicht: Es sagt es dir, und
  Neu laden nimmt die Fassung von der Platte.
- Es schließt nie eine ungespeicherte Datei, ohne zu fragen.

`slynxedit folder` öffnet diesen Ordner, `slynxedit file …` öffnet Dateien.

## slynxview: Bilder

Öffnet ein Bild, an das Fenster angepasst, nie größer, als es ist: JPEG, PNG, WebP, SVG, und mit
ffmpeg auch AVIF, HEIC, TIFF und GIF.

- ← und → (Space, Backspace) gehen zum nächsten und zum vorigen im selben Ordner.
- Das Mausrad oder + und − zoomen um die Maus herum, 1 zeigt es so groß, wie es ist, 0 passt es wieder an; zieh,
  um ein großes herumzuschieben.
- F Vollbild, R und L drehen es, ein Rechtsklick hat Öffnen mit, In millerSX zeigen und den Rest.

`slynxview picture` oder `slynxview folder` öffnet dort.

## slynxshot: Bilder vom Bildschirm

Die Ausschnitt-Taste (Super+Umschalt+S, auf vielen Laptops Fn+F6) und die Print-Taste machen sofort ein Bild: einen
Bereich, ein Fenster oder den ganzen Bildschirm, wie eingestellt in [slynxsys → Programme → slynxshot](page:desktop/programs/slynxshot). Für einen Bereich
steht der Bildschirm still: Zieh einen Rahmen, klick ein Fenster für nur dieses, Eingabe für alles, Esc für
nichts.

Dann ein kleines Fenster mit dem Bild und seinen Werkzeugen, um es zu bearbeiten, bevor es irgendwohin geht:

- **Zuschneiden**: den Teil ziehen, der bleiben soll.
- **Stift**: darauf zeichnen. **Marker**: ein durchsichtiger Rahmen über das, worauf es ankommt.
- **Weichzeichnen**: ein Rahmen, der unlesbar macht. **Rahmen**: ein gefüllter, der sicherste Weg,
  persönliche Daten zu verbergen (Verschwommenes lässt sich manchmal zurückraten).
- Sechs Farben und **Rückgängig** (Strg+Z).

Dann Speichern (in deinen Bilder-Ordner), Kopieren, oder Öffnen mit einem anderen Programm. In
slynxsys lässt sich das Fenster weglassen: Dann wird sofort gespeichert und kopiert.

Es speichert PNG, JPG oder WebP: die Liste neben dem Namen (ein Name auf .jpg oder .webp sagt es auch),
und das zuletzt benutzte bleibt. Die Qualität von JPG stellst du in slynxsys ein (90 ab Werk); WebP ist
verlustfrei. In die Zwischenablage kommt immer PNG. Für ein einzelnes Fenster: der Bereich und ein Klick
darauf, oder Aktives Fenster mit einer Verzögerung (Zeit, das gewünschte Fenster nach vorne zu holen).

## slynxtraffic: wer wohin spricht

Jede ausgehende Verbindung, nach Programm: welches Programm sich verbunden hat, mit welchem Namen und welcher Adresse.

- **Live**: die neuesten Verbindungen zuerst.
- **Nach Programm**: jedes Programm, wie oft, zu wie vielen Orten; wähl eins, um zu sehen, wohin.
- **Nie**: Orte, die niemand auf diesem Rechner erreichen darf. **Nie** bei einer Verbindung fügt sie hinzu; ein Name
  wie `*.example.com` deckt alles darunter ab. **Wieder erlauben** nimmt ihn wieder heraus.

Es braucht den laufenden Wächter von slynx (Starten, mit dem Root-Passwort; Stopp beendet ihn). Der
Wächter schreibt nur mit und lässt alles durch, außer deiner Nie-Liste. Beim Hochfahren ist er aus, bis du
ihn einschaltest: [slynxsys → Sicherheit → Verkehr](page:security/traffic), dort läuft slynxtraffic auch im Reiter.

## slynxclip: was du kopiert hast, bleibt

Arbeitet im Hintergrund, ohne Fenster. Kopier etwas und schließ das Programm, aus dem du kopiert
hast: Auf anderen Desktops ist es weg, hier behält slynxclip es, Texte, Bilder und Dateien gleichermaßen.
Passwörter bleiben nie: Was ein Passwortmanager als Passwort markiert, geht mit seinem Programm.

Wenn du willst, merkt es sich die zuletzt kopierten Texte, nur im Speicher, nie auf der Platte: Schalte das ein in
[slynxsys → slynxbar → Elemente → Zwischenablage](page:desktop/programs/slynxbar/Widgets). slynxcontrol zeigt sie dann,
ein Klick kopiert einen wieder.

## slynx-keyring: die Geheimnisse deiner Programme

Arbeitet im Hintergrund, ohne Fenster: Dort bewahren Chromium, Signal und andere Programme ihre
Passwörter und Schlüssel auf (der Secret Service). Es startet beim Anmelden und wird mit deinem
Login-Passwort geöffnet, also fragt es nie. Nur wenn es beim Anmelden das Passwort nicht bekommen hat, fragt ein kleines Fenster
danach, einmal.

Was es aufbewahrt, und dein Passwortspeicher: [slynxsys → Sicherheit → Passwörter & Schlüsselbund](page:security/keyring).

## slynxvault: deine Passwörter

Deine eigenen Zugänge (Websites, Server, Mail) in einer Datei, die nur dein Master-Passwort öffnet:
Argon2id und AES-256-GCM, auch die Namen verschlüsselt, ohne das Passwort verrät die Datei also
nichts, nicht einmal, welche Konten es gibt. Er ist eine Seite von slynxsys: [Programme →
slynxvault](page:desktop/programs/slynxvault) (slynxvault im Menü öffnet ihn dort). Beim ersten Mal
legt er den Tresor an: ein Master-Passwort mit mindestens 12 Zeichen, zweimal getippt (Erzeugen
schlägt eins vor; schreib es auf: niemand kann es zurückholen, auch slynx nicht).

Offen zeigt er alle Passwörter in einer Liste, gefunden, während du tippst. Die Symbole jeder Zeile:
zeigen (ein Fenster bei der Zeile; das Passwort hinter Punkten, bis du Verbergen ausschaltest), das
Passwort kopieren (nach 45 Sekunden wieder aus der Zwischenablage), den Benutzer kopieren,
bearbeiten, löschen. Neu … legt einen an, mit einem starken Passwort bereit. Importieren … holt
Passwörter herein, direkt auf der Seite: aus pass (~/.password-store; GnuPG fragt einmal nach
seiner Passphrase, der Speicher bleibt, wie er ist), aus dem Schlüsselbund (eine Kopie; die
Programme behalten ihre, und ihre binären Schlüssel bleiben draußen), aus Chromium, aus einem
CSV-Export (Chromium, Firefox, Bitwarden) oder aus einem slynxvault-Export; du hakst an, was hinein
soll, was schon im Tresor ist, ist nicht angehakt. In den Einstellungen (zugeklappt): wann er sich
sperrt (wie er kommt nach 5 Minuten ohne Benutzung; er sperrt sich auch, wenn du die Seite
verlässt), wie lange ein kopiertes Passwort bleibt, Exportieren … (alle Passwörter in eine Datei
unter ihrem eigenen Passwort: Importieren liest sie wieder ein, hier oder auf einem anderen Rechner)
und Master-Passwort ändern …. Die eigenen Geheimnisse der Programme (Chromiums Schlüssel, WLAN)
bleiben im Schlüsselbund; der Tresor gehört dir.

## slynxlock: der gesperrte Bildschirm

Bildschirm sperren im Menü. Dein Passwort öffnet ihn wieder. Ist fortune installiert, steht ein
Spruch unter der Zeile. In [slynxsys → Programme → slynxlock](page:desktop/programs/slynxlock) wählst du seine
Sammlungen, nur Sprüche mit bestimmten Wörtern („Twain, Wilde“), stattdessen die MOTD (/etc/motd) oder nichts.

## slynxnote: Benachrichtigungen

Zeigt, was Programme melden, oben rechts. Du startest es nicht: Das macht die Sitzung.
