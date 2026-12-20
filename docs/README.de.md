# GTAVI Master für vodka

[English](../README.md) | [简体中文](README.zh-CN.md) | **Deutsch** | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Ein Einzelspieler-Trainer für GTA VI unter Windows x64, der mit den Runnern [vodka](https://github.com/skuza-oss/vodka) (larp) und [VIctory](https://github.com/Marvisak/VIctory) läuft. Er unterstützt den Build Scarlett `1.0.2.1`. Dies ist ein Fork von [oakboat/gta6master](https://github.com/oakboat/gta6master), angepasst an vodka.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Wenn der Trainer dein Spiel unterhaltsamer gemacht hat, spendier mir gern einen Kaffee. Das hält die Updates am Laufen. Vielen Dank für deine Unterstützung! ❤️</p>

<p align="center">
  <img src="images/menu-favorites.png" alt="Favoriten" width="49%">
  <img src="images/menu-vehicle.png" alt="Fahrzeug" width="49%">
</p>

## Schnellstart

1. Starte `vodka.exe` und lade den Story-Modus.
2. Starte `gta6master.exe`. Lass `gta6master.dll` und `gta6master-cli.exe` im selben Ordner.
3. Der Trainer injiziert sich automatisch in `vodka.exe`. Um selbst ein Fenster zu wählen, schalte **Optionen > Automatisch in vodka.exe injizieren** aus, wähle das Fenster und klicke auf **DLL injizieren**.
4. Drücke im Spiel **Einfg** (Insert) oder **Pos1** (Home), um das Menü zu öffnen. Mit **Esc** oder einem Klick auf **X** schließt du es.
5. Um den Trainer zu entfernen, ohne das Spiel zu beenden, klicke auf **DLL entladen** oder schließe einfach `gta6master.exe`. Beim Schließen entlädt der Loader den Trainer aus allen Spielen, in die er injiziert hat.

Injiziere in `vodka.exe`, nicht in `vodka-launcher.exe`. Solange das Menü geöffnet ist, liest das Spiel weder Tastatur noch Maus.

## Neu in diesem Fork

- **Suche.** Tippe in das Feld **Suchen (Strg+F)** oben im Menü, um jede Option auf jedem Tab zu finden. Kontrollkästchen lassen sich direkt in den Ergebnissen umschalten; andere Ergebnisse öffnen ihren Tab und heben das Element hervor. Ein Klick in das leere Feld zeigt deine letzten Suchen.
- **Favoriten.** Klicke auf den ☆-Stern neben einer Option, um sie zu den Favoriten hinzuzufügen. Sobald es mindestens einen Favoriten gibt, erscheint der Tab **Favoriten**. Ziehe einen Favoriten an seinem Griff oder nutze seine Pfeile, um die Reihenfolge zu ändern.
- **Favoriten beim Start einschalten.** Aktiviere im Tab Favoriten **Favorisierte Optionen beim Start des Trainers automatisch einschalten**. Sobald das Spiel bereit ist, werden deine Favoriten nacheinander eingeschaltet. Sie starten in der Reihenfolge der Liste; schalte die ▶-Taste eines Favoriten aus, damit er beim Start aus bleibt.
- **Automatisches Injizieren.** Der Loader injiziert in `vodka.exe`, sobald er es findet. Er wartet, bis das Spiel etwa 15 Sekunden läuft. Wenn du den Trainer manuell entlädst, wird er nicht erneut in dasselbe Spielfenster injiziert.
- **Pause, solange das Menü offen ist.** Schalte im Loader **Optionen > Spiel vor dem Anzeigen des Trainers pausieren (Esc)** ein. Beim Öffnen des Trainers per Hotkey wird im Spiel zuerst Esc gedrückt und beim Schließen des Menüs erneut, damit das Spiel weiterläuft. Nutze das nur, wenn das Spiel nicht schon pausiert ist, sonst setzt Esc es fort.
- **Nach dem Injizieren aus dem Weg.** Der Loader verschwindet in den Infobereich (die Symbole neben der Uhr), sobald der Trainer injiziert ist. Klicke auf sein Symbol, um ihn wieder zu öffnen, oder klicke mit der rechten Maustaste darauf, um den Loader zu schließen. Schalte das mit **Optionen > Loader nach dem Injizieren minimieren** aus.
- **Start aus dem Mods-Ordner von vodka.** Aktiviere im Loader **Optionen > Kopie im Mods-Ordner von vodka behalten**, dann startet der Trainer mit dem Spiel, ohne `gta6master.exe`. Der Loader findet ein laufendes vodka selbst oder fragt nach dem Ordner. Er aktualisiert die Kopie bei jedem Start, also öffne ihn ab und zu, um neue Versionen zu bekommen. Ein in vodka deaktivierter Trainer bleibt deaktiviert. Schalte die Option aus, um die Kopie zu entfernen.
- **Controller.** Halte **RT (R2)** gedrückt und drücke **Steuerkreuz links**, um das Menü zu öffnen oder zu schließen. Mit dem Steuerkreuz bewegst du dich durch das Menü, **A (×)** wählt aus, **B (○)** geht zurück oder schließt das Menü, **LB / RB (L1 / R1)** wechseln den Tab, **Y (△)** fügt das markierte Element den Favoriten hinzu oder entfernt es. Auf einem Schieberegler ändert Steuerkreuz links / rechts den Wert. Die Tastenkombination lässt sich unter **Einstellungen** abschalten.
- **Automatische Updates.** Der Loader sucht beim Start auf GitHub nach einer neuen Version, zeigt die Neuerungen und fragt vor der Installation nach. Er prüft den Download, entlädt den Trainer, ersetzt seine Dateien und startet neu. Abschalten kannst du das mit **Optionen > Beim Start nach Updates suchen**, manuell prüfen mit **Optionen > Jetzt nach Updates suchen**. Eine abgelehnte Version wird beim Start nicht erneut angeboten.
- **Mehr Sprachen.** Englisch, vereinfachtes Chinesisch, Deutsch, Französisch, Spanisch, Italienisch, brasilianisches Portugiesisch, Niederländisch, Japanisch und Arabisch.
- **Entladen beim Schließen.** Das Schließen von `gta6master.exe` entlädt den Trainer aus den Spielen, in die er injiziert hat.
- **Trainer-Symbol.** Die Programme verwenden das GTA-VI-Symbol mit einem roten „T“.
- Die Menütasten kollidieren nicht mit den F5–F10-Hotkeys von vodka: **Insert**/**Home** öffnen das Menü, **End** teleportiert zum Wegpunkt. Du kannst sie unter **Einstellungen** ändern.
- Checkbox **Gottmodus** im Tab **Spieler** und **Unbegrenzte Munition (alle Waffen)** im Tab **Waffen**.

## Funktionen

| Tab | Highlights |
| --- | --- |
| Spieler | Gottmodus, Gesundheit und Panzerung, unbegrenzte Ausdauer, Fahndungslevel und nie gesucht, schnelles Laufen, Unsichtbarkeit, kein Ragdoll, One-Shot-Kill, Teleport-Waffe |
| Fahrzeug | Spawnen aus 329 Modellen nach Kategorie, mit Favoriten und zuletzt erzeugten, Lackierung (Primär- und Sekundärfarbe), Reparatur und Auto-Reparatur, Boost, Nitro, kugelsichere Reifen, unbegrenzter Treibstoff, Türen, Lichter, Extras |
| Waffen | Waffen erhalten und ausrüsten, Waffensammlungen, Munition auffüllen und unbegrenzte Munition |
| Spiel-Cheats | Die eigenen Cheats des Spiels, frei kombinierbar: kein Fallschaden, Brandmunition, Explosiv-Schrotflinte, Bildschirmfilter, Geld, Panzerung, Fallschirm, Zeit und Wetter, Cheat-Fahrzeuge |
| Teleport | Teleport zum Wegpunkt und Auto-Teleport, gespeicherte Orte, Koordinaten, Teleport rückgängig machen |
| Welt | Zeit und Wetter, Spieltempo (0.1x-2x), Verkehrs- und Fußgängerdichte, Stromausfall, Aktionen in der Umgebung |
| Fortschritt | Charakterränge, kriminelles Profil und Wert, Beziehung (beides sperrbar), Geld und BuckMe-Bankeinzahlungen |
| Skripte | Eigene Lua-Tabs und Automatisierungen |
| Einstellungen | Sprache, Menütasten und Wegpunkt-Taste, Tacho-Overlay und Geschwindigkeitseinheit, Log |

Noclip ist nicht enthalten: Im vodka-Runner brachte es das Spiel zum Absturz ([#9](https://github.com/dliedke/gta6master-vodka/issues/9)). Nutze stattdessen das Noclip der [Kerosene](https://github.com/ACDevkit/Kerosene)-Mod.

Die Oberfläche gibt es auf Englisch, vereinfachtem Chinesisch, Deutsch, Französisch, Spanisch, Italienisch, brasilianischem Portugiesisch, Niederländisch, Japanisch und Arabisch. Standardmäßig folgt sie der Anzeigesprache von Windows und fällt sonst auf Englisch zurück. Eine andere Sprache wählst du im Loader unter **Sprache**. Deine Auswahl, Favoriten und Einstellungen werden für dein Windows-Konto gespeichert.

## Lua-Skripte

Lege `.lua`-Dateien in `%LOCALAPPDATA%\gta6master\scripts` ab und klicke im Tab **Skripte** auf **Skripte neu laden**. Skripte können Tabs hinzufügen, Trainer-Optionen schalten, Natives des Spiels aufrufen und Speicher lesen. Siehe die [Lua-Referenz](lua-scripting.md) (auf Englisch) und die [Beispiele](../examples/).

## Kommandozeile

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Fehlerbehebung

- Die Logs liegen in `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. Der Bereich **Log** im Tab **Einstellungen** zeigt die neuesten Meldungen.
- Wenn Optionen ausgegraut bleiben, lädt das Spiel noch. Warte einen Moment. Der Trainer versucht es nach dem Injizieren noch einige Minuten lang weiter.
- Viele Funktionen wurden im Spiel noch nicht vollständig getestet. Bitte melde alles, was nicht richtig funktioniert.

## Bauen

Du brauchst Visual Studio mit der Workload „Desktopentwicklung mit C++“ und CMake 3.24 oder neuer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Die Programme landen in `build\bin\Release`. GitHub Actions baut außerdem bei jedem Push auf `main` ein Release-ZIP.

## Danksagung

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** von oakboat und Mitwirkenden ist der ursprüngliche Trainer. Fast alles hier stammt aus diesem Projekt. Bitte gib ihm einen Stern und unterstütze es.
- **[vodka](https://github.com/skuza-oss/vodka)** und **[VIctory](https://github.com/Marvisak/VIctory)** sind die Runner, mit denen der Trainer funktioniert.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** und **[Lua](https://www.lua.org/)** werden unter ihren eigenen Lizenzen verwendet, die dem Release-ZIP beiliegen.

## Tipp: das Happy End

GTA VI hat ein Happy End, **Two Years Later** (Zwei Jahre später), in dem Jason und Lucia überleben und mit ihrem Sohn zusammenbleiben. Unten folgen Spoiler zum Ende der Geschichte.

<details>
<summary>So erreichst du das Ende <b>Two Years Later</b></summary>

**1. Vor der letzten Mission**

| Voraussetzung | Nötig | Im Trainer |
| --- | --- | --- |
| Beziehung | 🔥 Höchste Stufe (4/4) | Tab **Fortschritt**: **Beziehungspunkte** auf 100 setzen, **Setzen** klicken, dann **Beziehung sperren** einschalten |
| Jasons kriminelles Profil | Profi | Tab **Fortschritt**, **Jason**: in **Jasons Profil** **Profi** wählen, dann **Jasons Profil sperren** einschalten |
| Lucias kriminelles Profil | Profi | Tab **Fortschritt**, **Lucia**: in **Lucias Profil** **Profi** wählen, dann **Lucias Profil sperren** einschalten |
| BuckMe-Familiensparkonto | 2.000.000 $ | Tab **Fortschritt**, **Geld und Vorteile**: das Geld einzahlen und im Spiel aufs Familiensparkonto verschieben |

Das Geld muss auf dem Familiensparkonto liegen. Geld auf den eigenen Konten zählt nicht.

**2. Entscheidungen in der letzten Mission**

1. Erschieße Méndez und lehne seinen Deal ab.
2. Wähle auf der Brücke **Swim for It** (Wegschwimmen).
3. Wenn **Exit** (Aussteigen) erscheint, steig mit Lucia aus dem Auto, bevor die Zeit abläuft.
4. Jason muss unbewaffnet aussteigen.

**3. Was passiert im Happy End?**

Jason wird verhaftet, Lucia entkommt. Zwei Jahre später kauft sie ihn mit dem Geld frei, und die beiden gehen mit ihrem Sohn zusammen fort.

Wenn du die Geschichte schon beendet hast, musst du nicht unbedingt neu anfangen. Nach dem Abspann kannst du die kriminellen Profile noch verbessern und Geld sparen. Die Beziehungsstufe bleibt aber fest, deshalb brauchst du eventuell einen früheren Spielstand.

</details>
