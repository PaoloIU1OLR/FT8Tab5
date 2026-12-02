# FT8Tab5

Fork di [OLR Suite Tab5](https://github.com/PaoloIU1OLR/OLR-hamsuite-TAB5) di
IU1OLR per il M5Stack Tab5: firmware FT8 (decodifica RX + composizione/invio
TX assistiti) per Icom IC-705 (via WiFi, audio + CAT CI-V) e QRP Labs QMX /
RedCorner (via USB, solo CAT per il TX - vedi limiti sotto).

Non e' un pannello aggiuntivo dentro `OLR_Suite_Tab5_RTOS.ino`: e' uno
sketch Arduino a se stante (`FT8Tab5.ino`), piu' piccolo e piu' facile da
verificare in isolamento, pensato per essere eventualmente integrato nel
firmware principale come pannello in un secondo momento, una volta provato
su hardware vero.

## Origine e licenze

- Base di partenza: `OLR-hamsuite-TAB5` (IU1OLR) - riusa cosi' come sono
  `radio_link.h`, `radio_icom705.h`, `radio_icom705_link.h`, `qmx.h`,
  `radio_qmx_link.h`, `config.h`/`config.cpp`, `theme.h`, `panel_base.h`,
  `keyboard.h`. Le uniche modifiche a questi file sono il metodo
  `setPtt()` aggiunto a `RadioLink`, `Icom705Link` e `QmxLink` (vedi
  intestazione di ciascun file copiato per il dettaglio).
- Decodifica/codifica FT8: libreria vendorizzata **ft8_lib** di Kārlis
  Goba (kgoba/ft8_lib), licenza MIT - vedi `LICENSE-ft8_lib.txt` e i
  sorgenti in `src/ft8`, `src/fft`, `src/common` (copiati cosi' come sono,
  esclusi `audio.c/h` e `wave.c/h` che sono utilita' da riga di comando per
  PC, non servono su un microcontrollore).
- Tutto il resto (`ft8_audio_source.h`, `ft8_tx_audio.h`, `ft8_engine.h`,
  `panel_ft8.h`, `FT8Tab5.ino`, `audio_decim.h`) e' nuovo, scritto per
  questa fork.

## Cosa fa (e cosa NON fa ancora)

| Funzione | IC-705 (WiFi) | QMX / RedCorner (USB) |
|---|---|---|
| Decodifica FT8 (RX) | Si (audio WiFi gia' presente in OLR Suite Tab5, qui solo riusato) | **No - vedi limite sotto** |
| PTT via CAT | Si (CI-V `FE FE <a> <a> 1C 00 <01/00> FD`) | Si (comandi `TX;` / `RX;`, da manuale CAT QRP Labs) |
| Sintesi/invio audio FT8 (TX) | Si (uscita jack cuffie del Tab5 -> ingresso mic/dati della radio, via cavo audio esterno) | Si, idem |
| Composizione messaggi standard (CQ/rapporto/RR73/73) | Si | Si |
| QSO completamente automatico | **No, deliberatamente** | **No, deliberatamente** |

### Limite noto: nessuna decodifica FT8 dal QMX/RedCorner in questa v1

Nel codice di OLR Suite Tab5, `qmx::iqData()` NON restituisce campioni PCM
grezzi: restituisce i bin di ampiezza di una FFT gia' calcolata internamente
per il pannello Spettro/Waterfall (`g_iqMag[256]`), e questa pipeline si
attiva solo in modalita' I/Q grezza (comando CAT `Q9 1;`), che comunque non
e' quella giusta per FT8 (serve l'audio demodulato, non l'I/Q). Aggiungere un
nuovo "rubinetto" di campioni grezzi avrebbe richiesto scrivere codice USB
isocrono nuovo e mai provato, in un punto delicato e gia' funzionante del
progetto: si e' scelto di non farlo "alla cieca" senza hardware per
verificarlo. `ft8_audio_source.h::qmx_todo::start()` e' quindi uno stub
onesto che ritorna sempre `false` - il QMX/RedCorner in questa v1 puo'
**trasmettere** FT8 (PTT via CAT + audio sintetizzato sul jack cuffie) ma non
**ricevere/decodificare**.

### Nessuna automazione completa del QSO

L'operatore seleziona a schermo un CQ/messaggio decodificato e preme un
pulsante (CQ / Rapporto / RR73 / 73): il motore compone il testo standard e
lo trasmette. Non esiste una sequenza automatica "rispondi appena decodifichi
una chiamata": su una banda affollata un errore nella logica di sequenza puo'
generare una trasmissione fuori posto, e senza un QSO di prova su hardware
reale per validarla non sembrava prudente lasciarla fare da sola in questa
prima versione.

## File

```
FT8Tab5/
  FT8Tab5.ino            sketch principale (setup/loop)
  panel_ft8.h             UI: lista decodifiche, pulsanti QSO
  ft8_engine.h             scheduling slot 15s, decodifica, composizione/invio
  ft8_audio_source.h       sorgente audio RX (ring buffer, solo 705 WiFi)
  ft8_tx_audio.h           sintesi GFSK + riproduzione (M5.Speaker)
  audio_decim.h            decimatore FIR 48kHz->12kHz (estratto da cw_decoder.h)
  radio_link.h             copia + setPtt()
  radio_icom705.h          copia invariata
  radio_icom705_link.h     copia + setPtt() (CI-V 0x1C/0x00)
  qmx.h                    copia invariata
  radio_qmx_link.h         copia + setPtt() (CAT TX;/RX;)
  config.h / config.cpp    copia invariata (OlrConfig, SD config.txt)
  theme.h, panel_base.h, keyboard.h   copie invariate (necessarie per compilare
                           lo sketch: un .ino Arduino compila solo i file
                           dentro la sua stessa cartella, per questo sono
                           copiati qui invece che referenziati dall'originale)
  src/ft8, src/fft, src/common        ft8_lib vendorizzata (MIT, kgoba)
  LICENSE-ft8_lib.txt
```

## *** DA VERIFICARE SU HARDWARE REALE ***

Il Tab5 non era disponibile al momento di questa fork (come gia' per
OLR Suite Tab5): tutto quanto segue e' stato scritto e controllato solo a
livello sintattico (g++/clang++ sui singoli header, `gcc -c -std=c99` sui
sorgenti ft8_lib vendorizzati), MAI compilato con il toolchain ESP32-P4
Arduino ne' eseguito. In ordine di rischio percepito:

1. **Carico CPU/RAM della decodifica.** `ftx_find_candidates()` +
   `ftx_decode_candidate()` ogni 15s, sullo stesso task/core del resto della
   UI (v1 volutamente semplice, nessun secondo task FreeRTOS dedicato). Se il
   tempo di decodifica supera la finestra di silenzio fra uno slot e
   l'altro, va spostata su un task fissato sul secondo core del P4.
2. **Precisione del sync UTC.** Lo scheduling a 15s si appoggia a
   `gettimeofday()`, a sua volta dipendente dal sync NTP gia' presente in
   OLR Suite Tab5. Se l'orologio non e' sincronizzato, FT8Tab5 non decodifica
   nulla (slot disallineati dagli altri stabilitori) ma non va in crash -
   fallimento silenzioso e sicuro, da verificare che sia davvero cosi' in
   pratica.
3. **PTT IC-705 via CI-V (comando 0x1C/0x00).** Il comando e' documentato nel
   manuale CI-V Icom, ma le impostazioni "USB SEND"/"USB (B) Function" del
   705 potrebbero richiedere una configurazione specifica non verificata qui.
4. **PTT QMX/RedCorner via CAT (`TX;`/`RX;`).** Confermato nel manuale CAT
   QRP Labs per il QMX; la compatibilita' con RedCorner (basato su uSDX+) e
   la dipendenza dalla modalita' attiva (Digi/CAT vs CW) non sono verificate.
5. **Percorso audio TX fisico.** Serve un cavo dal jack cuffie del Tab5
   all'ingresso microfono/dati della radio: livello e impedenza non sono mai
   stati misurati, potrebbe servire un attenuatore esterno per non
   sovramodulare.
6. **Layout/tocco schermo.** Dimensionato sulla risoluzione nativa dichiarata
   in `theme.h` (1280x720) e sulla soglia minima di tocco gia' in uso nel
   progetto (`Theme::TOUCH_MIN`, 64px), ma mai visto su uno schermo vero.
7. **Rapporto dB mostrato/inviato.** `ftx_candidate_t::score` (punteggio di
   sincronismo Costas) non e' lo stesso numero del rapporto SNR di WSJT-X e
   non viene convertito automaticamente: il rapporto da inviare resta a
   scelta manuale dell'operatore (default -10 dB) invece di essere stimato,
   per non proporre un numero inventato.
8. **Estrazione del nominativo DX da un messaggio decodificato**
   (`panel_ft8.h::extractDxCall`) e' un'euristica semplice sul primo/secondo
   campo del testo: non gestisce tutti i formati non-standard.

## Prossimi passi (non ancora iniziati)

Richiesti esplicitamente dall'utente il 02/12/2026, dopo le prime prove su
hardware reale - solo annotati qui, nessun codice ancora scritto.

- **Modalita' FT4**: slot da 7,5 s (non 15 s come FT8), pattern di
  sincronizzazione Costas diverso, stessa famiglia di codifica LDPC/testo
  dei messaggi ma simboli diversi. `ft8_lib` (kgoba, vendorizzata in
  `src/ft8`) NON include FT4: servirebbe integrare (o portare a mano) i
  sorgenti equivalenti, e rendere `ft8_engine.h` consapevole di due
  protocolli/slot-time invece di uno solo (oggi `FT8_SLOT_TIME` e il
  formato messaggio sono assunti FT8 ovunque nel file - vedi anche
  `panel_ft8.h` per la UI di selezione modalita', da estendere). Lavoro
  circoscritto ma non banale.
- **JS8Call**: protocollo diverso da FT8/FT4 (framing, simboli e semantica
  dei messaggi - chat libera, non solo scambio rapporto/locatore), nessuna
  libreria gia' vendorizzata qui lo copre: servirebbe un motore di
  codifica/decodifica dedicato scritto da zero. Probabilmente il lavoro
  piu' grande dei due - "se possibile", come richiesto.

## Changelog

- **01/12/2026** - Prima stesura della fork (questa versione): vendorizzata
  ft8_lib, aggiunto `setPtt()` a `RadioLink`/`Icom705Link`/`QmxLink`,
  scritti `ft8_audio_source.h`, `ft8_tx_audio.h`, `ft8_engine.h`,
  `panel_ft8.h`, `FT8Tab5.ino`. Nessuna verifica su hardware reale (vedi
  sopra).
