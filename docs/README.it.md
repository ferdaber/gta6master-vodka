# GTAVI Master per vodka

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | **Italiano** | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Un trainer per la modalità giocatore singolo di GTA VI su Windows x64, che funziona con i runner [vodka](https://github.com/skuza-oss/vodka) (larp) e [VIctory](https://github.com/Marvisak/VIctory). Supporta la build Scarlett `1.0.2.1`. È un fork di [oakboat/gta6master](https://github.com/oakboat/gta6master) adattato per vodka.

<p align="center">
  <img src="images/menu-favorites.png" alt="Preferiti" width="49%">
  <img src="images/menu-vehicle.png" alt="Veicolo" width="49%">
</p>

## Avvio rapido

1. Avvia `vodka.exe` e carica la modalità Storia.
2. Esegui `gta6master.exe`. Tieni `gta6master.dll` e `gta6master-cli.exe` nella stessa cartella.
3. Il trainer si inietta automaticamente in `vodka.exe`. Per scegliere tu una finestra, disattiva **Opzioni > Inietta automaticamente in vodka.exe**, seleziona la finestra e fai clic su **Inietta DLL**.
4. Nel gioco, premi **Ins** (Insert) o **Home** per aprire il menu. Premi **Esc** o fai clic su **X** per chiuderlo.
5. Per rimuovere il trainer senza chiudere il gioco, fai clic su **Scarica DLL** o chiudi semplicemente `gta6master.exe`. Chiudendo il loader, il trainer viene scaricato da tutti i giochi in cui era stato iniettato.

Inietta in `vodka.exe`, non in `vodka-launcher.exe`. Mentre il menu è aperto, il gioco non legge tastiera e mouse.

## Novità di questo fork

- **Ricerca.** Scrivi nella casella **Cerca (Ctrl+F)** in alto nel menu per trovare qualsiasi opzione in qualsiasi scheda. Le caselle di controllo si attivano direttamente nei risultati; gli altri risultati aprono la loro scheda ed evidenziano il controllo. Fai clic sulla casella vuota per vedere le ricerche recenti.
- **Preferiti.** Fai clic sulla stella ☆ accanto a un'opzione per aggiungerla ai preferiti. La scheda **Preferiti** compare quando ne hai almeno uno.
- **Attiva i preferiti all'avvio.** Nella scheda Preferiti, spunta **Attiva automaticamente le opzioni preferite all'avvio del trainer**. Quando il gioco è pronto, i preferiti si attivano uno alla volta.
- **Iniezione automatica.** Il loader si inietta in `vodka.exe` appena lo trova. Aspetta che il gioco sia in esecuzione da circa 15 secondi. Se scarichi il trainer a mano, non viene iniettato di nuovo nella stessa finestra di gioco.
- **Pausa con il menu aperto.** Attiva **Opzioni > Metti in pausa il gioco (Esc) prima di mostrare il trainer** nel loader. Aprendo il trainer con il suo tasto, prima viene premuto Esc nel gioco, e chiudendo il menu Esc viene premuto di nuovo per riprendere. Usalo solo quando il gioco non è già in pausa, altrimenti Esc lo fa ripartire.
- **Fuori dai piedi dopo l'iniezione.** Il loader si nasconde nell'area di notifica (le icone accanto all'orologio) una volta iniettato il trainer. Fai clic sulla sua icona per riaprirlo, oppure fai clic destro su di essa per chiudere il loader. Disattiva questa funzione con **Opzioni > Riduci a icona il loader dopo l'iniezione**.
- **Avvio dalla cartella delle mod di vodka.** Attiva **Opzioni > Mantieni una copia nella cartella delle mod di vodka** nel loader e il trainer si avvia con il gioco, senza `gta6master.exe`. Il loader trova da solo vodka se è in esecuzione, altrimenti chiede la sua cartella. Aggiorna la copia a ogni avvio, quindi aprilo ogni tanto per ricevere le nuove versioni. Un trainer disattivato in vodka resta disattivato. Disattiva l'opzione per rimuovere la copia.
- **Controller.** Tieni premuto **RT (R2)** e premi **croce direzionale sinistra** per aprire o chiudere il menu. La croce direzionale si sposta nel menu, **A (×)** seleziona e **B (○)** torna indietro o chiude il menu, **LB / RB (L1 / R1)** cambiano scheda, **Y (△)** aggiunge o rimuove dai preferiti l’elemento evidenziato. Su un cursore, la croce sinistra / destra cambia il valore. Puoi disattivare la scorciatoia in **Impostazioni**.
- **Aggiornamenti automatici.** All'avvio il loader cerca una nuova versione su GitHub, mostra le novità e chiede prima di installarla. Verifica il download, scarica il trainer dal gioco, sostituisce i file e si riavvia. Disattivali con **Opzioni > Cerca aggiornamenti all'avvio**, oppure controlla a mano con **Opzioni > Cerca aggiornamenti ora**. Una versione rifiutata non viene più proposta all'avvio.
- **Più lingue.** Inglese, cinese semplificato, tedesco, francese, spagnolo, italiano, portoghese brasiliano, olandese, giapponese e arabo.
- **Scaricamento alla chiusura.** Chiudere `gta6master.exe` scarica il trainer dai giochi in cui era stato iniettato.
- **Icona del trainer.** I programmi usano l'icona di GTA VI con un badge «T» rosso.
- I tasti del menu evitano le scorciatoie F5–F10 di vodka: **Insert**/**Home** aprono il menu e **End** teletrasporta al waypoint. Puoi cambiarli in **Impostazioni**.
- Casella **Modalità dio** nella scheda **Giocatore** e **Munizioni infinite (tutte le armi)** nella scheda **Armi**.

## Funzionalità

| Scheda | In evidenza |
| --- | --- |
| Giocatore | Modalità dio, salute e armatura, stamina illimitata, livello di ricercato e mai ricercato, corsa veloce, invisibilità, niente ragdoll, uccisione con un colpo, pistola teletrasporto |
| Veicolo | Generazione tra 329 modelli per categoria, con preferiti e recenti, verniciatura (colore primario e secondario), riparazione e riparazione automatica, boost, nitro, gomme antiproiettile, carburante infinito, portiere, luci, extra |
| Armi | Ottieni ed equipaggia armi, collezioni di armi, ricarica e munizioni infinite |
| Trucchi del gioco | I trucchi del gioco stesso, combinabili: niente danni da caduta, munizioni incendiarie, fucile a pompa esplosivo, filtri schermo, denaro, armatura, paracadute, ora e meteo, veicoli dei trucchi |
| Teletrasporto | Teletrasporto al waypoint e automatico, posizioni salvate, coordinate, annulla teletrasporto |
| Mondo | Ora e meteo, velocità di gioco (0.1x-2x), densità di traffico e pedoni, blackout, azioni nella zona vicina |
| Progressi | Gradi del personaggio, profilo criminale, relazioni e denaro |
| Script | Le tue schede e automazioni Lua |
| Impostazioni | Lingua, tasti del menu e tasto del waypoint, tachimetro in sovrimpressione e unità, log |

Il noclip non è incluso: nel runner vodka faceva crashare il gioco ([#9](https://github.com/dliedke/gta6master-vodka/issues/9)). Usa invece il noclip della mod [Kerosene](https://github.com/ACDevkit/Kerosene).

L'interfaccia è disponibile in inglese, cinese semplificato, tedesco, francese, spagnolo, italiano, portoghese brasiliano, olandese, giapponese e arabo. Per impostazione predefinita segue la lingua di visualizzazione di Windows, altrimenti usa l'inglese. Per sceglierne un'altra usa **Lingua** nel loader. La scelta, i preferiti e le impostazioni vengono salvati per il tuo account Windows.

## Script Lua

Metti i file `.lua` in `%LOCALAPPDATA%\gta6master\scripts` e fai clic su **Ricarica script** nella scheda **Script**. Gli script possono aggiungere schede, attivare opzioni del trainer, chiamare le Native del gioco e leggere la memoria. Vedi il [riferimento Lua](lua-scripting.md) (in inglese) e gli [esempi](../examples/).

## Riga di comando

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Risoluzione dei problemi

- I log si trovano in `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. La sezione **Log** della scheda **Impostazioni** mostra gli ultimi messaggi.
- Se le opzioni restano in grigio, il gioco sta ancora caricando. Attendi un momento. Il trainer continua a riprovare per qualche minuto dopo l'iniezione.
- Molte funzionalità non sono state testate a fondo nel gioco. Segnala qualsiasi cosa non funzioni bene.

## Compilazione

Serve Visual Studio con il carico di lavoro «Sviluppo di applicazioni desktop con C++» e CMake 3.24 o successivo.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

I programmi vengono creati in `build\bin\Release`. GitHub Actions crea anche uno ZIP Release a ogni push su `main`.

## Crediti

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** di oakboat e collaboratori è il trainer originale. Quasi tutto qui viene da quel progetto. Lasciagli una stella e sostienilo.
- **[vodka](https://github.com/skuza-oss/vodka)** e **[VIctory](https://github.com/Marvisak/VIctory)** sono i runner con cui funziona il trainer.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** e **[Lua](https://www.lua.org/)** sono usati secondo le rispettive licenze, incluse nello ZIP della release.
