# GTAVI Master voor vodka

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | **Nederlands** | [日本語](README.ja.md) | [العربية](README.ar.md)

Een singleplayer-trainer voor GTA VI op Windows x64 die werkt met de runners [vodka](https://github.com/skuza-oss/vodka) (larp) en [VIctory](https://github.com/Marvisak/VIctory). Hij is gemaakt voor de build Scarlett `1.0.2.1`. Dit is een fork van [oakboat/gta6master](https://github.com/oakboat/gta6master), aangepast voor vodka.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Maakt de trainer je spel leuker? Trakteer me dan op een kopje koffie. Zo blijven de updates komen. Heel erg bedankt voor je steun! ❤️</p>

<p align="center">
  <img src="images/menu-favorites.png" alt="Favorieten" width="49%">
  <img src="images/menu-vehicle.png" alt="Voertuig" width="49%">
</p>

## Snel aan de slag

1. Start `vodka.exe` en laad de verhaalmodus.
2. Start `gta6master.exe`. Houd `gta6master.dll` en `gta6master-cli.exe` in dezelfde map.
3. De trainer injecteert zichzelf automatisch in `vodka.exe`. Wil je zelf een venster kiezen, zet dan **Opties > Automatisch injecteren in vodka.exe** uit, selecteer het venster en klik op **DLL injecteren**.
4. Druk in het spel op **Insert** of **Home** om het menu te openen. Druk op **Esc** of klik op **X** om het te sluiten.
5. Om de trainer te verwijderen zonder het spel te sluiten, klik je op **DLL ontladen** of sluit je gewoon `gta6master.exe`. Bij het sluiten ontlaadt de loader de trainer uit alle spellen waarin hij is geïnjecteerd.

Injecteer in `vodka.exe`, niet in `vodka-launcher.exe`. Zolang het menu open is, leest het spel je toetsenbord en muis niet.

## Nieuw in deze fork

- **Zoeken.** Typ in het vak **Zoeken (Ctrl+F)** boven in het menu om elke optie op elk tabblad te vinden. Selectievakjes schakel je direct in de resultaten; andere resultaten openen hun tabblad en markeren het element. Klik in het lege vak om je recente zoekopdrachten te zien.
- **Favorieten.** Klik op de ster ☆ naast een optie om die aan je favorieten toe te voegen. Zodra je er minstens één hebt, verschijnt het tabblad **Favorieten**. Sleep een favoriet aan de greep, of gebruik de pijlen, om de volgorde te wijzigen.
- **Favorieten aanzetten bij het starten.** Vink op het tabblad Favorieten **Favoriete opties automatisch inschakelen bij het starten van de trainer** aan. Zodra het spel klaar is, gaan je favorieten een voor een aan. Ze gaan aan in de volgorde van de lijst; zet de ▶-knop van een favoriet uit om hem bij het starten uit te laten.
- **Automatisch injecteren.** De loader injecteert in `vodka.exe` zodra hij het vindt. Hij wacht tot het spel ongeveer 15 seconden draait. Als je de trainer handmatig ontlaadt, wordt hij niet opnieuw in hetzelfde spelvenster geïnjecteerd.
- **Pauze zolang het menu open is.** Zet **Opties > Spel pauzeren (Esc) voordat de trainer verschijnt** aan in de loader. Als je de trainer met zijn sneltoets opent, wordt eerst Esc in het spel ingedrukt, en bij het sluiten van het menu nog een keer om verder te spelen. Gebruik dit alleen als het spel nog niet gepauzeerd is, anders hervat Esc het spel.
- **Uit de weg na het injecteren.** De loader verdwijnt naar het systeemvak (de pictogrammen naast de klok) zodra de trainer is geïnjecteerd. Klik op het pictogram om hem weer te openen, of klik er met de rechtermuisknop op om de loader te sluiten. Zet dit uit met **Opties > Loader minimaliseren na het injecteren**.
- **Starten vanuit de modsmap van vodka.** Zet **Opties > Een kopie in de modsmap van vodka bewaren** aan in de loader en de trainer start met het spel mee, zonder `gta6master.exe`. De loader vindt een draaiende vodka zelf, of vraagt om de map. Hij werkt de kopie bij elke start bij, dus open hem af en toe voor nieuwe versies. Een trainer die je in vodka hebt uitgeschakeld, blijft uitgeschakeld. Zet de optie uit om de kopie te verwijderen.
- **Controller.** Houd **RT (R2)** ingedrukt en druk op **D-pad links** om het menu te openen of te sluiten. Met de D-pad beweeg je door het menu, **A (×)** selecteert en **B (○)** gaat terug of sluit het menu, **LB / RB (L1 / R1)** wisselen van tabblad, **Y (△)** zet het gemarkeerde item in of uit de favorieten. Op een schuifregelaar wijzigt D-pad links / rechts de waarde. Zet de sneltoets uit bij **Instellingen**.
- **Automatische updates.** Bij het starten zoekt de loader op GitHub naar een nieuwe versie, toont hij wat er nieuw is en vraagt hij of je die wilt installeren. Hij controleert de download, ontlaadt de trainer, vervangt de bestanden en start opnieuw. Zet dit uit met **Opties > Bij opstarten op updates controleren**, of controleer handmatig met **Opties > Nu op updates controleren**. Een geweigerde versie wordt bij het starten niet opnieuw aangeboden.
- **Meer talen.** Engels, vereenvoudigd Chinees, Duits, Frans, Spaans, Italiaans, Braziliaans Portugees, Nederlands, Japans en Arabisch.
- **Ontladen bij sluiten.** Als je `gta6master.exe` sluit, wordt de trainer ontladen uit de spellen waarin hij is geïnjecteerd.
- **Trainerpictogram.** De programma's gebruiken het GTA VI-pictogram met een rode „T”.
- De menutoetsen botsen niet met de F5–F10-sneltoetsen van vodka: **Insert**/**Home** openen het menu en **End** teleporteert naar het waypoint. Je kunt ze wijzigen bij **Instellingen**.
- Selectievakje **Godmodus** op het tabblad **Speler** en **Oneindige munitie (alle wapens)** op het tabblad **Wapens**.

## Functies

| Tabblad | Hoogtepunten |
| --- | --- |
| Speler | Godmodus, gezondheid en pantser, onbeperkt uithoudingsvermogen, wanted-niveau en nooit gezocht, snel rennen, onzichtbaarheid, geen ragdoll, in één schot dood, teleportgeweer |
| Voertuig | Spawnen uit 329 modellen per categorie, met favorieten en recent, lak (primaire en secundaire kleur), reparatie en automatische reparatie, boost, nitro, kogelvrije banden, oneindige brandstof, deuren, lichten, extra's |
| Wapens | Wapens krijgen en uitrusten, wapencollecties, munitie bijvullen en oneindige munitie |
| Spelcheats | De eigen cheats van het spel, vrij te combineren: geen valschade, brandmunitie, explosief jachtgeweer, schermfilters, geld, pantser, parachute, tijd en weer, cheatvoertuigen |
| Teleport | Teleporteren naar het waypoint en automatisch, opgeslagen locaties, coördinaten, teleport ongedaan maken |
| Wereld | Tijd en weer, spelsnelheid (0.1x-2x), verkeers- en voetgangersdichtheid, stroomuitval, acties in de omgeving |
| Voortgang | Rangen van het personage, crimineel profiel en score, relatie (beide te vergrendelen), geld en BuckMe-bankstortingen |
| Scripts | Je eigen Lua-tabbladen en automatiseringen |
| Instellingen | Taal, menutoetsen en waypoint-toets, snelheidsmeter-overlay en eenheid, log |

Noclip zit er niet in: in de vodka-runner liet het de game crashen ([#9](https://github.com/dliedke/gta6master-vodka/issues/9)). Gebruik in plaats daarvan de noclip van de [Kerosene](https://github.com/ACDevkit/Kerosene)-mod.

De interface is beschikbaar in het Engels, vereenvoudigd Chinees, Duits, Frans, Spaans, Italiaans, Braziliaans Portugees, Nederlands, Japans en Arabisch. Standaard volgt hij de weergavetaal van Windows en anders Engels. Kies een andere taal via **Taal** in de loader. Je keuze, favorieten en instellingen worden voor je Windows-account opgeslagen.

## Lua-scripts

Zet `.lua`-bestanden in `%LOCALAPPDATA%\gta6master\scripts` en klik op **Scripts opnieuw laden** op het tabblad **Scripts**. Scripts kunnen tabbladen toevoegen, traineropties schakelen, Natives van het spel aanroepen en geheugen lezen. Zie de [Lua-referentie](lua-scripting.md) (in het Engels) en de [voorbeelden](../examples/).

## Opdrachtregel

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Problemen oplossen

- De logs staan in `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. Het onderdeel **Log** op het tabblad **Instellingen** toont de nieuwste berichten.
- Als opties grijs blijven, is het spel nog aan het laden. Wacht even. De trainer blijft na het injecteren nog een paar minuten opnieuw proberen.
- Veel functies zijn nog niet volledig in het spel getest. Meld alles wat niet goed werkt.

## Bouwen

Je hebt Visual Studio nodig met de workload "Desktopontwikkeling met C++" en CMake 3.24 of nieuwer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

De programma's komen in `build\bin\Release`. GitHub Actions bouwt ook bij elke push naar `main` een Release-ZIP.

## Dankwoord

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** van oakboat en bijdragers is de oorspronkelijke trainer. Bijna alles hier komt uit dat project. Geef het een ster en steun het.
- **[vodka](https://github.com/skuza-oss/vodka)** en **[VIctory](https://github.com/Marvisak/VIctory)** zijn de runners waarmee de trainer werkt.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** en **[Lua](https://www.lua.org/)** worden gebruikt onder hun eigen licenties, die in de release-ZIP zitten.

## Tip: het happy end

GTA VI heeft een happy end, **Two Years Later** (Twee jaar later), waarin Jason en Lucia overleven en samen met hun zoon verder gaan. Hieronder staan spoilers over het einde van het verhaal.

<details>
<summary>Zo krijg je het einde <b>Two Years Later</b></summary>

**1. Voor de laatste missie**

| Voorwaarde | Nodig | In de trainer |
| --- | --- | --- |
| Relatie | 🔥 Hoogste niveau (4/4) | Tab **Voortgang**: zet **Relatiepunten** op 100, klik op **Instellen** en zet **Relatie vergrendelen** aan |
| Crimineel profiel van Jason | Professional | Tab **Voortgang**, **Jason**: kies **Professional** bij **Profiel van Jason** en zet **Profiel van Jason vergrendelen** aan |
| Crimineel profiel van Lucia | Professional | Tab **Voortgang**, **Lucia**: kies **Professional** bij **Profiel van Lucia** en zet **Profiel van Lucia vergrendelen** aan |
| BuckMe-gezinsspaarrekening | $ 2.000.000 | Tab **Voortgang**, **Geld en extra's**: stort het geld en zet het daarna in het spel over naar de gezinsspaarrekening |

Het geld moet op de gezinsspaarrekening staan. Geld op de eigen rekeningen telt niet mee.

**2. Keuzes in de laatste missie**

1. Schiet Méndez neer en weiger zijn deal.
2. Kies op de brug **Swim for It** (Wegzwemmen).
3. Als **Exit** (Uitstappen) verschijnt, stap dan met Lucia uit de auto voordat de tijd om is.
4. Jason moet ongewapend uitstappen.

**3. Wat gebeurt er in het happy end?**

Jason wordt gearresteerd en Lucia ontsnapt. Twee jaar later koopt ze hem met het geld vrij, en samen vertrekken ze met hun zoon.

Heb je het verhaal al uitgespeeld, dan hoef je niet per se opnieuw te beginnen. Na de aftiteling kun je de criminele profielen nog verbeteren en geld sparen. Het relatieniveau ligt dan wel vast, dus misschien heb je een eerdere save nodig.

</details>
