# Virtua Striker 4: Testliste vor dem Release

Was bisher nur auf einem System geprüft ist (Windows 10, NVIDIA RTX 3060,
2560x1440-Monitor mit 144 Hz und G-SYNC Compatible) und vor dem Release auf
anderen Rechnern getestet werden soll. Neue ungeprüfte Punkte kommen hier
dazu.

Für jeden Punkt hilft das Log der Konsole: die Zeile `[video] refresh: ...`
nennt, was gemessen und entschieden wurde und warum.

## Bildwiederholrate: VRR, Rate anpassen, Vollbild

Einstellungen (Menü Video oder `settings_vs4.toml`, Abschnitt `[video]`):
`even_pacing` (Frame pacing), `match_refresh_rate` (Match the refresh rate),
`window_mode` (Window mode), `fullscreen` (Full screen).

### AMD und Intel

- [ ] AMD FreeSync: im Fenster und im Vollbild misst das Spiel
      `variable refresh rate`, Frame pacing "Auto" ist an.
- [ ] Intel Adaptive-Sync: ebenso.
- [ ] Monitor mit FreeSync bzw. Adaptive-Sync, im Treiber ausgeschaltet:
      `fixed`, und der Hinweis "Your display supports a variable refresh
      rate, but it is off ..." erscheint (die EDID-Erkennung: FreeSync-Block,
      HDMI-VRR, DisplayID Adaptive-Sync, Frequenzbereich).
- [ ] Monitor ohne VRR: kein Hinweis.
- [ ] Fenster bzw. randlos, 144 Hz ohne VRR: der Desktop geht auf 120 Hz,
      beim Beenden zurück; nach einem erzwungenen Abbruch (Task-Manager:
      Task beenden) setzt der nächste Start die Rate zurück und löscht
      `refresh_rate_restore.txt` im Benutzerordner.
- [ ] `window_mode = "fullscreen"`, 144 Hz ohne VRR: Vollbild mit 120 Hz
      (`[video] full screen at ..., 120.00 Hz`), der Desktop bleibt
      unberührt; Alt-Tab, F11 hin und zurück, erzwungener Abbruch.

### NVIDIA G-SYNC (offen für spätere Versionen)

- [ ] G-SYNC an (Vollbild und Fenster), Start aus dem Launcher-Fenster,
      das Spiel bleibt vorne: misst `variable refresh rate`. Bisher misst
      derselbe Start mal `variable`, mal `fixed 144 Hz` (19.11.2026: 08:39
      fest, 09:05 variabel, gleicher Befehl). Vermutung: Der Treiber gibt
      VRR je nachdem, welches Fenster beim Messen vorne ist (Konsole der
      .bat oder Spiel). Mehrere Starts hintereinander vergleichen.

### Monitore und Systeme

- [ ] Monitor ohne 120 Hz in der Desktop-Auflösung (z. B. 144 Hz mit nur
      60/100/144): Rückfall auf 60 Hz (bisher nur als Unit-Test geprüft).
- [ ] Monitor, der weder 120 noch 60 Hz anbietet: bleibt, wie er ist, die
      Logzeile nennt den Grund.
- [ ] 75-Hz-Monitor: wird ohne Messung als feste Rate behandelt und auf
      60 Hz gestellt.
- [ ] 60-Hz- und 120-Hz-Monitore: keine Umstellung, nur die Anpassung des
      Spieltakts (`the game's clock runs at 100.098% ...`).
- [ ] Mehrere Monitore: Spiel auf dem zweiten Monitor, Fenster zwischen
      Monitoren verschieben; umgestellt und zurückgestellt wird nur der
      Monitor des Spiels.
- [ ] HDR an.
- [ ] Windows-Skalierung über 100 % (Vollbild in der richtigen Auflösung).
- [ ] Windows 11.

### Linux, macOS, Steam Deck

Dort wird die Bildwiederholung noch nicht gemessen (Punkt Q). Erwartet:
Logzeile `measured not measurable here ...; decided rate as it is`, keine
Umstellung, kein Hinweis, Frame pacing nach Einstellung ("Auto" = aus).

- [ ] Linux (X11 und Wayland): Start, Fenster, Vollbild in beiden
      `window_mode`, kein Hängen beim Start.
- [ ] Steam Deck.
- [ ] macOS.

## Zeitlimits und Presets

Geprüft mit Skript-Eingaben (1 und 2 Spieler): Teamwahl wartet bis zur
Bestätigung, Halbzeit wartet (Start → Spielerwechsel, Pass/Schuss von Spieler
1 oder 2 → zweite Halbzeit), Spielerwechsel wartet bis beide fertig sind,
Continue wartet (Schuss → Spielende), Preset "Original" zählt wie am Automaten.

- [ ] Namenseingabe nach einem Ranglistenplatz: wartet, END beendet sie (nur
      aus dem Code).
- [ ] Trainername und Karten-Verwaltung (nur mit Karte, Card R/W an): warten,
      Bestätigen beendet sie (nur aus dem Code).
- [ ] Continue mit Münze statt Free Play: Münze, dann Start.
- [ ] Ein Spieler tritt während der Teamwahl bei (2 Spieler): beide wählen,
      nichts läuft ab.
- [ ] Erster Start auf einem fremden Rechner: Preset "Recommended" aktiv,
      Menü zeigt "Recommended"; eine Einstellung ändern → "Custom".
- [ ] Standardsituationen mit Zeitlimits aus (headless geprüft: eigener
      Abstoß wartet, die Standards des Computers laufen weiter): eigener
      Einwurf, Eckball, Freistoß und Elfmeter warten, bis man ausführt; ein
      Elfmeter des Computers (man ist Torwart) läuft weiter; zwei Spieler:
      beide Seiten warten; Elfmeterschießen nach Verlängerung unverändert.

## Namen auf Trikots

Geprüft headless: Mexikos 9 zeigt BORGETTI über der Nummer (Torjubel), eine
Kopie dauert 1,1 ms, Schrift aus 195 von 320 Trikots.

- [ ] Ein ganzes Spiel mit Namen an: kein Ruckler beim Anstoß (alle Kopien
      auf einmal, ca. 25 ms), Wiederholungen und Torjubel zeigen die Namen.
- [ ] Torhüter (eigene Trikots), Auswechselspieler, zweite Halbzeit.
- [ ] Teams mit zweizeiligem Ländernamen (Costa Rica, Saudi-Arabien,
      Elfenbeinküste, Bosnien) und Bolivien weiß (hohle Schrift).
- [ ] Bulgarien rot (Eintrag 12): Name wird dort nicht gefunden, das Trikot
      zeigt das Land.
- [ ] Eigene Namen (names_edited.toml) mit Umlauten/Akzenten: MÜLLER →
      MUELLER, Ibáñez → IBANEZ, Weiß → WEISS.
- [ ] Im Menü während eines Spiels aus- und einschalten.

## Spieldauer (Match length)

Geprüft (1 Spieler, TIME SET 1'30"): mit 2× zählt die Uhr jeder Halbzeit
von 3:00, die erste Halbzeit dauert real 216 s statt 109 s; Halbzeit und
zweite Halbzeit laufen normal.

- [ ] 2 Spieler (TIME SET (VS)).
- [ ] Unentschieden mit G-GOAL TIME bzw. PK SYSTEM an (Testmenü): Golden Goal
      und Elfmeterschießen behalten ihre eigene Zeit (nur aus dem Code).
- [ ] Einstellung während eines Matches ändern: gilt erst ab dem nächsten.
- [ ] Spielende und Continue nach einem langen Match.

## Portabel (R2)

Geprüft (Datei-Watcher auf Benutzerprofil und ProgramData, HKCU vorher/nachher,
erster Start mit Bau und 90 s Spiel): nichts außerhalb des Ordners; der
NVIDIA-Shader-Cache liegt in `user/gpu-cache`. Andere Programme liefen nebenher
und sind von Hand herausgefiltert.

- [ ] Vor dem Release: Lauf mit Process Monitor (Sysinternals), Filter auf
      vs4-2006-enhanced.exe, vs4e-game.exe und den Compiler: vom ersten Start
      (Compiler-Download, Bau) bis Spielende keine Schreibzugriffe außerhalb
      des Ordners (außer kurzzeitig in Temp und aufgeräumt), keine
      Registry-Schreibzugriffe.
- [ ] Ordner löschen → nichts bleibt zurück.
- [ ] AMD- und Intel-Grafik: wo der Treiber seinen Shader-Cache ablegt
      (nicht von uns steuerbar; in der README genannt).
- [ ] Direct3D 12 statt Vulkan: ob NVIDIA den Cache auch dann in
      `user/gpu-cache` ablegt.

## Ein Programm (R1)

Geprüft (ohne Fenster): `--build` baut `build/game/vs4e-game.dll` mit
`.version` daneben; `--play` startet das Spiel im Launcher-Prozess, Log in
`user/log.txt` (bzw. im `--data-dir`); "Start directly" startet ohne Fenster;
Neustart des Spiels ins Testmenü (Test-Taste): neuer Prozess spielt weiter,
Log fortgesetzt, der alte endet sauber; `--check-names`, `--help`,
`--version`. Ein Absturz schreibt `user/crash-report.txt` (beim Fehler vor
Engine-Commit 6606831 gesehen).

- [ ] Fenster → Play: Fenster schließt, Spiel startet im selben Prozess.
- [ ] Spiel im Fenster beenden (Fenster schließen, Alt+F4, Menü "Quit"):
      Prozess endet ohne Absturzmeldung, kein `crash-report.txt`.
- [ ] Task-Manager und Taskleiste: nur `vs4-2006-enhanced.exe`.
- [ ] Overlays (Steam, Discord, NVIDIA, MSI Afterburner/RTSS): zeigen sich im
      Spiel und nennen `vs4-2006-enhanced.exe`.
- [ ] Rechner ohne Vulkan (oder `VK_ICD_FILENAMES` auf eine leere Datei):
      Meldung "needs a graphics card whose driver has Vulkan", kein Absturz.
- [ ] "Start directly" an: Start geht ins Spiel; mit gedrückter Shift-Taste
      und mit `--launcher` kommt das Fenster.
- [ ] Testmenü im Fenster (F2 und aus dem Spielmenü), zurück ins Spiel.
- [ ] Spiel nicht gebaut + `--play`: Meldung, Exit-Code 3.

## Update-Prüfung

- [ ] Nach dem Hochladen von v1.0: Info-Seite zeigt "this is the newest (1.0)",
      `--check-update` ebenso (vorher: "no release found on GitHub").
- [ ] Neuere Version (z. B. `VS4E_UPDATE_REPOSITORY=libsdl-org/SDL` gesetzt):
      grüner Hinweis oben auf der Play-Seite und unter der Version links,
      "Open the download page" öffnet die Release-Seite im Browser.
- [ ] Ohne Internet: keine Meldung auf der Play-Seite, Fenster bleibt flüssig,
      Info zeigt "could not check: no connection to GitHub".
- [ ] "Check for updates" aus: steht in `user\launcher.toml`
      (`check_updates = false`), beim nächsten Start keine Abfrage;
      "Start directly" bleibt dabei erhalten.

## Grafik im eigenen Faden (P1)

Geprüft (ohne Fenster): ganze Matches, 2 Spieler mit Halbzeit, 10 Minuten
Attract mit EFB-Lesezugriffen, Neustart ins Testmenü. Hauptschleife 7,6 ms
je Bild (Median), 99 % unter 10 ms (Ryzen 5 5600X).

- [ ] Nach langen Sitzungen (mehrere Matches, Wiederholungen, Testmenü) in
      `user/log.txt` nach "[gx] the decoding fell 32 MiB behind" suchen:
      darf nie vorkommen. Kommt es vor: melden (Restrisiko, dass Spiel und
      Grafik aufeinander warten).
- [ ] Schwächere CPU (z. B. Ryzen 5 2600 / Core i5-8400): ganzes Match ohne
      Ruckler? (README-Schätzung bestätigen.)

## Testmenü-Steuerung

- [ ] Testmenü: Pfeil hoch/runter, Stick hoch/runter bewegen; Enter,
      Kurzpass (A) wählen; F1/F2 wie am Automaten.
- [ ] INPUT TEST: Hebel frei testbar, springt nicht heraus.
