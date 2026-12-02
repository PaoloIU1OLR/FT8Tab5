// =============================================================================
// FT8Tab5 (fork di OLR Suite Tab5, 01/12/2026)
// panel_ft8.h - pannello UI FT8: lista messaggi decodificati, stato QSO,
//               pulsanti per le risposte standard (CQ / rapporto / RR73 / 73).
//
// Nuovo file. Riusa lo schema "Panel" di OLR Suite Tab5 (panel_base.h) e lo
// stile grafico di theme.h, cosi' da restare visivamente coerente con gli
// altri pannelli (Log, Cluster, Satelliti, ecc.) se in futuro si decidesse di
// integrare FT8Tab5 come pannello aggiuntivo dentro OLR_Suite_Tab5_RTOS.ino
// invece che come sketch separato (per ora e' uno sketch a se' stante, vedi
// FT8Tab5.ino).
//
// *** DA VERIFICARE SU HARDWARE REALE ***
// Layout, dimensioni testo e coordinate di tocco sono scritti "alla cieca"
// (nessuno schermo Tab5 disponibile al momento della prima stesura): servono
// margini di tolleranza generosi sulle aree di tocco (vedi hitTest*) e
// andranno probabilmente ritoccati a vista.
//
// 01/12/2026: riscritto per usare davvero la "shell" di OLR Suite Tab5
// (Dashboard/sidebar + barra di stato, vedi FT8Tab5.ino) invece di disegnare
// a schermo intero per conto proprio, su richiesta esplicita dell'utente
// ("manterrei un layout preso dal nostro progetto tab5 in modo da poterlo
// integrare li' in futuro"). Di conseguenza:
//   - il canvas passato a draw() NON e' piu' tutto lo schermo, ma solo
//     l'area del pannello (sidebar e barra di stato gia' tolte dal .ino) -
//     quindi qui dentro si usa SEMPRE canvas.width()/height() (cache in
//     panelW_/panelH_, usata anche da onTouch() che non riceve un canvas),
//     mai Theme::screenW()/screenH() come nella primissima stesura;
//   - il costruttore prende OlrConfig& e RadioLink** (non RadioLink*),
//     stesso schema di LogPanel/ClusterPanel nel progetto originale: la
//     radio attiva puo' cambiare a runtime dal pannello Settaggi (IC-705 <->
//     QMX), e un puntatore singolo preso una volta sola sarebbe rimasto
//     agganciato alla radio di quando il pannello FT8 e' stato aperto la
//     prima volta.
//
// 02/12/2026: terza passata, solo grafica, su richiesta esplicita dell'utente
// ("diamogli un aspetto grafico in linea con la suite TAB5... cosi' un domani
// da poterla inserire nella suite"). La barra in alto e la sidebar erano gia'
// condivise (vedi sopra); mancava pero' lo stile "a card" introdotto in
// OLR Suite Tab5 v1.37 (ui_widgets.h: UI::header/card/pill/button, usato da
// Loop/Rotore/Satelliti/Waterfall) - prima questo pannello disegnava righe e
// pulsanti a mano con fillRect/drawRect, uno stile piu' vecchio (quello di
// Log/Cluster, mai aggiornati). Copiato ui_widgets.h invariato e riscritti
// intestazione, stato e pulsanti con quei componenti, cosi' il pannello FT8
// e' visivamente indistinguibile da un pannello "nativo" della suite invece
// di un corpo estraneo - nessun cambiamento funzionale, stessa logica di
// prima dietro la nuova grafica.
//
// 02/12/2026 (quarta passata): aggiunti tasto RX, tasto TX e selettore di
// modalita' (Manuale / Auto CQ / Auto Risposta), su richiesta esplicita
// dell'utente ("tasto RX e tasto TX... una modalita' manuale... AUTO CQ...
// AUTO Risposta"). La logica vera e propria (sequenza a 6 messaggi,
// automazione, log) e' tutta in ft8_engine.h (vedi quel file per il dettaglio
// e il consueto *** DA VERIFICARE, MAI PROVATO IN UN QSO VERO ***); qui si
// aggiungono solo i comandi touch e la loro resa grafica, riusando lo stesso
// stile a pillole/pulsanti gia' in uso. Il "tasto TX" fa da interruttore
// generale: quando e' spento NESSUN invio parte (ne' quello automatico delle
// due modalita' Auto, ne' quello manuale dei 4 pulsanti), cosi' si puo'
// osservare cosa farebbe l'automazione prima di armarla davvero. Il "tasto
// RX" accende/spegne la sola pipeline audio/decodifica (utile per risparmiare
// CPU o per una pausa, senza dover uscire dal pannello) - non esiste sul
// QMX/RedCorner, che non ha mai RX (vedi onEnter()).
// =============================================================================

#pragma once

#include "panel_base.h"
#include "theme.h"
#include "ui_widgets.h"
#include "keyboard.h"
#include "radio_link.h"
#include "ft8_engine.h"
#include "ft8_audio_source.h"
#include "config.h"
#include "text_input.h"  // 02/12/2026: selettore frequenza "libera", vedi startFreqEdit()

// 02/12/2026: elenco frequenze standard FT8 (dial USB, come in WSJT-X),
// su richiesta esplicita dell'utente ("elenco a cascata delle frequenze
// standard ft8 + una libera"). Valori piu' diffusi a livello mondiale -
// *** DA VERIFICARE ***: alcune bande hanno varianti regionali (es. 60m
// non e' disponibile ovunque, 6m puo' differire IARU Regione 1/2/3) - qui
// si riusano gli stessi valori di default di WSJT-X, modificabili comunque
// con la voce "Libera" sotto.
struct Ft8Band { const char *label; double hz; };
static const Ft8Band kFt8Bands[] = {
  {"160m", 1840000.0},
  {"80m",  3573000.0},
  {"60m",  5357000.0},
  {"40m",  7074000.0},
  {"30m",  10136000.0},
  {"20m",  14074000.0},
  {"17m",  18100000.0},
  {"15m",  21074000.0},
  {"12m",  24915000.0},
  {"10m",  28074000.0},
  {"6m",   50313000.0},
  {"2m",   144174000.0},
};
static const int kFt8BandCount = sizeof(kFt8Bands) / sizeof(kFt8Bands[0]);

class FT8Panel : public Panel {
 public:
  FT8Panel(OlrConfig &cfg, RadioLink **radioPtr)
      : cfg_(cfg), radioPtr_(radioPtr), selected_(-1), ready_(false) {
    // Nominativo/locatore: presi dai campi reali di OlrConfig (config.h),
    // gia' usati dagli altri pannelli (String callsign; String locator;).
    refreshIdentity();
  }

  const char* name() const override { return "FT8"; }

  void onEnter() override {
    refreshIdentity();  // il nominativo/locatore puo' essere cambiato in Settaggi da quando il pannello e' stato creato
    ready_ = ft8eng::init();
    ft8eng::setRadio(*radioPtr_);
    ft8eng::qsoReset(myCall_, myGrid_);
    selected_ = -1;

    // Avvio sorgente audio: icomStart() registra solo un callback
    // (icom705::setAudioSink()), e' transport-agnostico - funziona sia in
    // WiFi (sessione UDP, confermata su hardware) sia via USB (interfaccia
    // audio USB del 705, aggiunta 02/12/2026, mai provata su hardware vero -
    // vedi radio_icom705.h). Se la radio attiva e' il QMX, il pannello resta
    // utilizzabile (si vede la UI, si puo' comunque provare a trasmettere)
    // ma non decodifichera' mai nulla in RX - lo segnaliamo in draw().
    if (cfg_.radioType == 0 /* IC-705 */) {
      ft8audio::icomStart();
    }
  }

  void onExit() override {
    ft8audio::stop();
    ft8eng::shutdown();
    ready_ = false;
    // 02/12/2026: se si cambia pannello (es. Settaggi) mentre si stava
    // digitando una frequenza "libera", la tastiera non deve restare
    // agganciata in modalita' testo (stesso problema che avrebbe
    // panel_settings.h se non chiudesse l'editing all'uscita).
    if (editingFreq_) cancelFreqEdit();
    showFreqMenu_ = false;
  }

  // Da chiamare ad ogni giro di loop() mentre il pannello e' attivo (non solo
  // durante draw(), che avviene a frequenza di refresh schermo, piu' bassa di
  // quella richiesta per non perdere campioni audio). Il main .ino la invoca
  // esplicitamente - vedi FT8Tab5.ino.
  void service() {
    if (!ready_) return;
    bool wasTransmitting = ft8eng::isTransmitting();  // PRIMA di pollTx(): puo' cambiare entro questa chiamata
    if (ft8eng::poll()) {
      dirty_ = true;  // uno slot e' stato decodificato: ridisegna alla prossima draw()
    }
    ft8eng::pollTx();
    // autoTick() non fa nulla in Manuale (vedi ft8_engine.h): nelle due
    // modalita' Auto decide se e cosa trasmettere, rispettando lo slot
    // 15s "nostro" e il "tasto TX" (isTxEnabled()). Va chiamata spesso
    // quanto poll()/pollTx(), non solo a ogni draw() (frequenza schermo
    // piu' bassa di quella richiesta per non perdere il proprio turno).
    ft8eng::autoTick();
    if (wasTransmitting != ft8eng::isTransmitting()) {
      dirty_ = true;  // la trasmissione e' appena iniziata O finita: aggiorna la pillola di stato
    }
  }

  // Layout pensato per il Tab5 reale (1280x720, vedi theme.h): righe e
  // pulsanti scalati su Theme::TOUCH_MIN (64 px, dita non stilo), testo a
  // Theme::TXT_BODY, palette Theme::COL_* (niente TFT_* grezzi, per restare
  // sullo stesso stile scuro/alto-contrasto degli altri pannelli). Lo
  // sfondo pieno (fillSprite) ad ogni draw() rende sicuro l'uso di
  // setTextColor() a un solo argomento, come fa il resto del codebase.
  void draw(M5Canvas& c) override {
    Theme::applyFont(c);
    c.setTextSize(Theme::TXT_BODY);
    // Il canvas e' gia' solo l'area del pannello (sidebar/barra di stato
    // tolte dal chiamante, vedi FT8Tab5.ino): MAI Theme::screenW()/screenH()
    // qui dentro. panelW_/panelH_ sono cache per onTouch(), che non riceve
    // un canvas e deve usare le stesse dimensioni viste dall'ultimo draw().
    const int w = c.width();
    const int h = c.height();
    panelW_ = w;
    panelH_ = h;

    c.fillSprite(Theme::COL_BG);

    // --- intestazione (stile condiviso UI::header, come Loop/Rotore) ---
    const int M = 16;
    char subtitle[32];
    snprintf(subtitle, sizeof(subtitle), "%s  %s", myCall_, myGrid_);
    int y = UI::header(c, {M, M, w - 2 * M, 0}, "FT8", subtitle);

    // --- riga di stato (pill, come il resto della suite da v1.37) -------
    int pillX = M;
    if (ft8eng::isTransmitting()) {
      UI::pill(c, pillX, y, "TX in corso", UI::Pill::ERR);
    } else {
      UI::pill(c, pillX, y, ft8audio::isRunning() ? "RX attivo" : "RX fermo",
               ft8audio::isRunning() ? UI::Pill::OK : UI::Pill::NEUTRAL);
      pillX += c.textWidth(ft8audio::isRunning() ? "RX attivo" : "RX fermo") + 28 + 10;
      if (cfg_.radioType != 0) {
        // QMX/RedCorner: mai RX (vedi onEnter()); il TX invece dipende da
        // usesUsbAudioTx() (02/12/2026, vedi qmx.h blocco "Audio USB (TX)") -
        // vero solo se l'interfaccia audio USB isocrona OUT e' stata trovata
        // su QUESTO dispositivo (il RedCorner/uSDX+ potrebbe non averla).
        RadioLink *r = *radioPtr_;
        bool txOk = r != nullptr && r->usesUsbAudioTx();
        UI::pill(c, pillX, y,
                 txOk ? "Solo TX su questa radio - DA VERIFICARE"
                      : "Non disponibile su questa radio - DA VERIFICARE",
                 UI::Pill::WARN);
      }
    }
    y += 32 + 14;  // altezza pill + margine prima della card sottostante

    // --- riga tasti RX/TX + selettore modalita' (nuova, 02/12/2026) ------
    layoutToggles(y);
    UI::pill(c, rxPill_.x, rxPill_.y, ft8audio::isRunning() ? "RX" : "RX off",
             ft8audio::isRunning() ? UI::Pill::OK : UI::Pill::NEUTRAL);
    UI::pill(c, txPill_.x, txPill_.y, ft8eng::isTxEnabled() ? "TX ARMATO" : "TX disarmato",
             ft8eng::isTxEnabled() ? UI::Pill::ERR : UI::Pill::NEUTRAL);
    static const char* kModeLabel[3] = {"Manuale", "Auto CQ", "Auto Risposta"};
    for (int i = 0; i < 3; ++i) {
      bool cur = ((int) ft8eng::getMode() == i);
      UI::pill(c, modePill_[i].x, modePill_[i].y, kModeLabel[i], cur ? UI::Pill::OK : UI::Pill::NEUTRAL);
    }
    y = rxPill_.y + rxPill_.h + 10;  // 02/12/2026: rxPill_.h ora e' Theme::TOUCH_MIN (vedi layoutToggles()), non piu' 32 fisso

    // --- riga frequenza/modo radio (nuova, 02/12/2026) -------------------
    // Mostra quanto letto dalla radio (RadioLink::frequencyHz()/modeName(),
    // vedi radio_icom705_link.h) ed e' anche il tasto che apre il menu a
    // tendina per cambiarla (bande standard FT8 + voce "Libera").
    {
      layoutFreqRow(y);
      RadioLink *r = *radioPtr_;
      double fHz = (r != nullptr) ? r->frequencyHz() : 0.0;
      String modeS = (r != nullptr) ? r->modeName() : String("");
      char lbl[56];
      if (fHz > 1000.0) {
        long hzInt = (long) (fHz + 0.5);
        snprintf(lbl, sizeof(lbl), "%ld.%03ld.%03ld Hz  %s  %s", hzInt / 1000000,
                 (hzInt / 1000) % 1000, hzInt % 1000,
                 modeS.length() ? modeS.c_str() : "?", showFreqMenu_ ? "^" : "v");
      } else {
        snprintf(lbl, sizeof(lbl), "Frequenza non letta  %s", showFreqMenu_ ? "^" : "v");
      }
      UI::pill(c, freqPill_.x, freqPill_.y, lbl, UI::Pill::NEUTRAL);
      y = freqPill_.y + freqPill_.h + 10;
    }

    // --- riga di stato QSO (ruolo/corrispondente/tentativi/log) ----------
    {
      c.setTextSize(Theme::TXT_SMALL);
      c.setTextColor(Theme::COL_TEXT_DIM);
      char line[96];
      if (ft8eng::s_qso.role == ft8eng::ROLE_NONE || ft8eng::s_qso.dxCall[0] == '\0') {
        snprintf(line, sizeof(line), "Nessun QSO in corso - QSO loggati: %d", ft8eng::s_qsoLogCount);
      } else {
        char msg[40];
        ft8eng::currentMessageText(msg, sizeof(msg));
        if (ft8eng::s_qso.state == ft8eng::QSO_TX_CQ) {
          snprintf(line, sizeof(line), "Chiamo CQ (nessuna risposta ancora) - prossimo invio: %s", msg);
        } else {
          snprintf(line, sizeof(line), "%s con %s - tentativi %d/%d - prossimo invio: %s",
                   ft8eng::s_qso.role == ft8eng::ROLE_CQER ? "QSO (io CQ)" : "QSO (rispondo)",
                   ft8eng::s_qso.dxCall, ft8eng::s_qso.retries, ft8eng::kMaxRetries, msg);
        }
      }
      c.drawString(line, M, y);
      y += 24;
    }

    // --- lista messaggi decodificati, dentro una card come il resto della
    //     suite (Loop/Rotore/Waterfall): bordo sottile + titolo in alto. ---
    footerY_ = h - footerH_;
    card_ = {M, y, w - 2 * M, footerY_ - y - M};
    int listTop = UI::card(c, card_, "Decodifiche");
    const int rowH = Theme::TOUCH_MIN / 2;  // 32 px: compromesso fra densita'
                                             // (molti messaggi per slot, tipico
                                             // di una banda FT8 affollata) e
                                             // leggibilita' - la SELEZIONE di
                                             // una riga (per rispondere a un
                                             // CQ) resta comunque precisa col
                                             // dito perche' ogni riga e' larga
                                             // quanto la card.
    listTop_ = listTop;
    const int maxRows = (card_.y + card_.h - listTop) / rowH;

    ft8eng::DecodedMessage msgs[ft8eng::kMaxKeptMessages];
    int n = ft8eng::getRecentMessages(msgs, ft8eng::kMaxKeptMessages);
    rowsShown_ = (n < maxRows) ? n : maxRows;
    rowsFirst_ = n - rowsShown_;  // mostriamo sempre gli ultimi rowsShown_ (i piu' recenti in fondo)

    for (int i = 0; i < rowsShown_; ++i) {
      const ft8eng::DecodedMessage& m = msgs[rowsFirst_ + i];
      int ry = listTop + i * rowH;
      bool sel = (selected_ == rowsFirst_ + i);
      if (sel) c.fillRoundRect(card_.x + 6, ry, card_.w - 12, rowH, 6, Theme::COL_ACCENT_DIM);
      c.setTextColor(sel ? Theme::COL_ACCENT : Theme::COL_TEXT);
      char line[64];
      snprintf(line, sizeof(line), "%4.0fHz %+3ddB  %s", m.freqHz, m.score, m.text);
      Theme::drawFit(c, line, card_.x + 16, ry + rowH / 2 - 9, card_.w - 32);
    }

    // --- pulsanti footer (UI::button, come il resto della suite) --------
    // Attivi solo in Manuale (le due modalita' Auto decidono da sole, vedi
    // ft8_engine.h::autoTick()) - vedi onButton(). Il pulsante 1 non si
    // chiama piu' "Rapporto": a seconda dello stato del QSO invia la risposta
    // con locatore, il rapporto, o la conferma R+rapporto (sequenza completa
    // a 6 messaggi, vedi ft8_engine.h), non solo il rapporto come prima.
    layoutButtons();
    bool manual = (ft8eng::getMode() == ft8eng::MODE_MANUAL);
    UI::button(c, btn_[0], "CQ", manual ? UI::Btn::PRIMARY : UI::Btn::SECONDARY);
    UI::button(c, btn_[1], "Invia", UI::Btn::SECONDARY);
    UI::button(c, btn_[2], "RR73", UI::Btn::SECONDARY);
    UI::button(c, btn_[3], "73", UI::Btn::SECONDARY);

    // --- menu a tendina frequenza (nuovo, 02/12/2026) - disegnato per
    //     ultimo, sopra a tutto il resto, come un popup --------------------
    if (showFreqMenu_) {
      RadioLink *r = *radioPtr_;
      double fHz = (r != nullptr) ? r->frequencyHz() : 0.0;
      UI::Rect menuRect = freqMenuCardRect();
      UI::card(c, menuRect, "Frequenza FT8");
      for (int i = 0; i < kFt8BandCount; ++i) {
        char lbl[24];
        snprintf(lbl, sizeof(lbl), "%s  %.3f", kFt8Bands[i].label, kFt8Bands[i].hz / 1e6);
        double d = fHz - kFt8Bands[i].hz;
        bool cur = (d > -50.0 && d < 50.0);  // evidenzia la banda attualmente impostata
        UI::button(c, freqMenuRow_[i], lbl, cur ? UI::Btn::PRIMARY : UI::Btn::SECONDARY);
      }
      char liberaLbl[40];
      if (editingFreq_) snprintf(liberaLbl, sizeof(liberaLbl), "%s_ MHz (Invio per confermare)", freqBuf_.c_str());
      else snprintf(liberaLbl, sizeof(liberaLbl), "Libera (tastiera)...");
      UI::button(c, freqMenuRow_[kFt8BandCount], liberaLbl, editingFreq_ ? UI::Btn::PRIMARY : UI::Btn::SECONDARY);
    }

    dirty_ = false;
  }

  void onTouch(int x, int y) override {
    // Riga/menu frequenza (vedi layoutFreqRow(), chiamata da draw() con la
    // stessa topY salvata in freqRowY_) - priorita' su tutto il resto
    // quando il menu e' aperto, perche' e' disegnato sopra (vedi draw()):
    // un tocco "sotto" di lui (footer, lista, toggles) non deve raggiungere
    // quei controlli finche' il menu resta visibile.
    layoutFreqRow(freqRowY_);
    if (UI::hit(x, y, freqPill_)) {
      if (showFreqMenu_ && editingFreq_) cancelFreqEdit();
      showFreqMenu_ = !showFreqMenu_;
      dirty_ = true;
      return;
    }
    if (showFreqMenu_) {
      for (int i = 0; i < kFt8BandCount; ++i) {
        if (UI::hit(x, y, freqMenuRow_[i])) {
          if (editingFreq_) cancelFreqEdit();
          applyFrequency(kFt8Bands[i].hz);
          showFreqMenu_ = false;
          return;
        }
      }
      if (UI::hit(x, y, freqMenuRow_[kFt8BandCount])) {
        if (!editingFreq_) startFreqEdit();
        return;
      }
      if (!UI::hit(x, y, freqMenuCardRect())) {
        // Tocco fuori dal riquadro del menu: lo chiude (ed esce dalla
        // modifica "libera" se era in corso) senza applicare nulla.
        if (editingFreq_) cancelFreqEdit();
        showFreqMenu_ = false;
        dirty_ = true;
      }
      return;  // qualsiasi tocco mentre il menu e' aperto si ferma qui
    }

    if (y >= footerY_) {
      layoutButtons();  // onTouch non riceve un canvas: ricalcola gli stessi Rect di draw()
      for (int i = 0; i < 4; ++i) {
        if (UI::hit(x, y, btn_[i])) { onButton(i); return; }
      }
      return;
    }

    // Riga RX / TX / modalita' (vedi layoutToggles(), chiamata da draw() con
    // la stessa topY salvata in togglesY_).
    layoutToggles(togglesY_);
    if (UI::hit(x, y, rxPill_)) {
      if (ft8audio::isRunning()) ft8audio::stop(); else if (cfg_.radioType == 0) ft8audio::icomStart();
      dirty_ = true;
      return;
    }
    if (UI::hit(x, y, txPill_)) {
      ft8eng::setTxEnabled(!ft8eng::isTxEnabled());
      dirty_ = true;
      return;
    }
    for (int i = 0; i < 3; ++i) {
      if (UI::hit(x, y, modePill_[i])) {
        ft8eng::setMode((ft8eng::OperMode) i);
        selected_ = -1;
        dirty_ = true;
        return;
      }
    }

    int row = (y - listTop_) / (Theme::TOUCH_MIN / 2);
    if (row >= 0 && row < rowsShown_) {
      selected_ = rowsFirst_ + row;
      dirty_ = true;

      // Selezionare un CQ altrui avvia (manualmente) il contesto di QSO verso
      // quel nominativo, cosi' il pulsante "Invia" sa a chi rivolgersi e cosa
      // mandare (risposta con locatore, poi rapporto, poi conferma - vedi
      // ft8_engine.h). Solo in Manuale: nelle due modalita' Auto la lista e'
      // solo informativa, la selezione non deve interferire con
      // l'automazione (che si aggancia da sola al primo contatto utile).
      if (ft8eng::getMode() != ft8eng::MODE_MANUAL) return;
      ft8eng::DecodedMessage msgs[ft8eng::kMaxKeptMessages];
      int n = ft8eng::getRecentMessages(msgs, ft8eng::kMaxKeptMessages);
      if (selected_ < 0 || selected_ >= n) return;

      char tokens[6][16];
      int nt = ft8eng::tokenizeMsg(msgs[selected_].text, tokens);
      if (nt < 3 || strcmp(tokens[0], "CQ") != 0) return;  // selezionabili solo i CQ altrui
      const char* call = tokens[nt - 2];
      const char* grid = tokens[nt - 1];
      if (ft8eng::classifyToken(grid) != ft8eng::TK_GRID) return;
      if (strcmp(call, myCall_) == 0) return;  // non si risponde a se stessi

      strncpy(ft8eng::s_qso.dxCall, call, sizeof(ft8eng::s_qso.dxCall) - 1);
      ft8eng::s_qso.dxCall[sizeof(ft8eng::s_qso.dxCall) - 1] = '\0';
      strncpy(ft8eng::s_qso.dxGrid, grid, sizeof(ft8eng::s_qso.dxGrid) - 1);
      ft8eng::s_qso.dxGrid[sizeof(ft8eng::s_qso.dxGrid) - 1] = '\0';
      ft8eng::s_qso.role = ft8eng::ROLE_ANSWERER;
      ft8eng::enterState(ft8eng::QSO_TX_REPLY);
    }
  }

  void onKey(const KeyEvent& ev) override {
    // 02/12/2026: usata finora SOLO per la frequenza "libera" (vedi
    // startFreqEdit()/commitFreqEdit(), stesso schema tastiera di
    // panel_settings.h::onKey()) - fuori da quella modalita' resta un no-op,
    // come prima.
    // *** DA VERIFICARE ***: mapping tastiera A164 non testato su hardware.
    if (!editingFreq_) return;
    switch (ev.action) {
      case KeyAction::Enter: commitFreqEdit(); break;
      case KeyAction::Esc: cancelFreqEdit(); break;
      case KeyAction::Backspace:
        if (freqBuf_.length() > 0) freqBuf_.remove(freqBuf_.length() - 1);
        break;
      case KeyAction::Char:
        // Solo cifre e UN punto decimale: freqBuf_ e' sempre in MHz (vedi
        // startFreqEdit()/commitFreqEdit()), niente altro ha senso qui.
        if ((ev.ch >= '0' && ev.ch <= '9') ||
            (ev.ch == '.' && freqBuf_.indexOf('.') < 0)) {
          freqBuf_ += ev.ch;
        }
        break;
      default: break;
    }
  }

  // 02/12/2026: rimosso il needsRedraw() override che stava qui (vedi
  // panel_base.h: Panel non ha piu' questo virtual, per restare coerenti con
  // OLR Suite Tab5 - il fw "vero" in cui FT8Tab5 va integrato - che throttla
  // i pannelli pesanti per indice (isHeavyPanel() in FT8Tab5.ino), non via un
  // metodo generico interrogato dal pannello stesso. dirty_ resta per uso
  // interno (vedi draw(), sotto) ma non e' piu' esposto all'esterno.

 private:
  // Pulsanti footer alti quanto Theme::TOUCH_MIN (64 px) + margine per il
  // bordo/etichetta, cosi' restano comodi da toccare con un dito anche in
  // mobilita' (POTA) - stessa soglia minima usata altrove nel progetto
  // (Theme::TOUCH_MIN, vedi theme.h).
  static const int footerH_ = Theme::TOUCH_MIN + 16;

  OlrConfig &cfg_;
  RadioLink **radioPtr_;  // puntatore ALLA variabile g_activeRadio del .ino: la radio puo' cambiare a runtime (Settaggi)
  char myCall_[16];
  char myGrid_[8];
  int selected_;
  bool ready_;
  bool dirty_ = true;

  int rowsShown_ = 0;
  int rowsFirst_ = 0;
  int footerY_ = 0;
  int listTop_ = 0;        // prima riga utile della lista, sotto il titolo della card
  UI::Rect card_;          // area della card "Decodifiche" (UI::card(), vedi draw())
  UI::Rect btn_[4];        // CQ / Invia / RR73 / 73 - calcolati da layoutButtons()
  UI::Rect rxPill_, txPill_, modePill_[3];  // riga tasti RX/TX + modalita' - calcolati da layoutToggles()
  int panelW_ = 0;  // dimensioni dell'ultimo canvas ricevuto da draw() - onTouch()
  int panelH_ = 0;  // non riceve un canvas, quindi non puo' leggerle da solo
  int togglesY_ = 0;  // y della riga RX/TX/modalita' nell'ultimo draw() - onTouch() la riusa (vedi layoutToggles())

  // 02/12/2026: selettore frequenza/modo radio, su richiesta esplicita
  // dell'utente ("lettura della frequenza e modo da radio... possibilita'
  // di impostare la frequenza, elenco a cascata delle frequenze standard
  // ft8 + una libera... quando faccio rx la radio deve impostarsi su quella
  // frequenza andando in modo usb-d"). freqPill_ mostra frequenza/modo
  // attuali (letti da RadioLink::frequencyHz()/modeName()) ed e' il tasto
  // che apre/chiude il menu a tendina; freqMenuRow_[0..kFt8BandCount-1] sono
  // le bande standard, freqMenuRow_[kFt8BandCount] e' la voce "Libera".
  bool showFreqMenu_ = false;
  bool editingFreq_ = false;
  String freqBuf_;
  UI::Rect freqPill_;
  UI::Rect freqMenuRow_[kFt8BandCount + 1];
  int freqRowY_ = 0;  // y della riga frequenza nell'ultimo draw() - onTouch() la riusa (vedi layoutFreqRow())

  // Calcola freqPill_ (riga sotto i toggle RX/TX/modalita') e, se il menu e'
  // aperto, anche i Rect delle sue righe - stesso schema di layoutToggles()
  // (chiamata sia da draw() che da onTouch(), cosi' i due restano d'accordo).
  void layoutFreqRow(int topY) {
    freqRowY_ = topY;
    const int M = 16;
    freqPill_ = {M, topY, 440, Theme::TOUCH_MIN};

    const int gap = 10;
    const int cols = 4;
    const int cellW = 150, cellH = Theme::TOUCH_MIN;
    // kCardTitleH: deve combaciare ESATTAMENTE con lo spazio che UI::card()
    // (ui_widgets.h) riserva al titolo prima di restituire la y del
    // contenuto (14 px di margine + 36 px di riga titolo = 50) - altrimenti
    // la prima riga di bottoni finirebbe disegnata sopra il titolo della
    // card invece che sotto.
    const int kCardTitleH = 14 + 36;
    UI::Rect cardRect = freqMenuCardRect();
    int menuX = cardRect.x + 8;
    int menuY = cardRect.y + kCardTitleH;
    int rows = (kFt8BandCount + cols - 1) / cols;
    for (int i = 0; i < kFt8BandCount; ++i) {
      int col = i % cols, row = i / cols;
      freqMenuRow_[i] = {menuX + col * (cellW + gap), menuY + row * (cellH + gap), cellW, cellH};
    }
    int liberaW = cols * cellW + (cols - 1) * gap;
    freqMenuRow_[kFt8BandCount] = {menuX, menuY + rows * (cellH + gap), liberaW, cellH};
  }

  // Area complessiva della card del menu (per il tocco "fuori" che lo chiude
  // e per UI::card() in draw()) - dipende SOLO da freqPill_ (non dai Rect
  // delle righe, calcolati sopra a partire da questa, per evitare un
  // riferimento circolare fra le due funzioni).
  UI::Rect freqMenuCardRect() const {
    const int gap = 10, cols = 4;
    const int cellW = 150, cellH = Theme::TOUCH_MIN;
    const int kCardTitleH = 14 + 36;
    int rows = (kFt8BandCount + cols - 1) / cols;
    int w = cols * cellW + (cols - 1) * gap + 16;
    int h = kCardTitleH + rows * (cellH + gap) + cellH + 16;
    return {freqPill_.x, freqPill_.y + freqPill_.h + 8, w, h};
  }

  // Applica una frequenza scelta (banda standard o libera): imposta la
  // frequenza sulla radio e la fa passare in modo dati USB-D (vedi
  // RadioLink::setDataModeUsb(), radio_link.h) - l'utente ha chiesto
  // esplicitamente che succeda insieme, non solo il cambio frequenza.
  void applyFrequency(double hz) {
    RadioLink *r = *radioPtr_;
    if (r == nullptr) return;
    r->setFrequencyHz(hz);
    r->setDataModeUsb();
    dirty_ = true;
  }

  // Avvia la modifica della frequenza "libera" (voce in fondo al menu):
  // riusa lo stesso schema tastiera di panel_settings.h (startEdit()/
  // TextInput::setTextEntryMode()) - numerico, in MHz con fino a 3 decimali
  // (es. "14.0745"), piu' leggibile in MHz che in Hz su un campo cosi' corto.
  void startFreqEdit() {
    editingFreq_ = true;
    RadioLink *r = *radioPtr_;
    double fHz = (r != nullptr) ? r->frequencyHz() : 0.0;
    freqBuf_ = (fHz > 1000.0) ? String(fHz / 1000000.0, 4) : String("");
    TextInput::setTextEntryMode(true);
  }

  void commitFreqEdit() {
    editingFreq_ = false;
    TextInput::setTextEntryMode(false);
    double mhz = freqBuf_.toFloat();
    if (mhz > 0.1) applyFrequency(mhz * 1000000.0);  // scartata se non numerica/troppo piccola (toFloat() -> 0)
    showFreqMenu_ = false;
  }

  void cancelFreqEdit() {
    editingFreq_ = false;
    TextInput::setTextEntryMode(false);
  }

  // Calcola i Rect della riga "RX / TX / modalita'" (stesso schema di
  // layoutButtons(): chiamata sia da draw() che da onTouch(), cosi' i due
  // restano d'accordo). Larghezze FISSE (non calcolate dal testo, a
  // differenza di UI::pill() che si auto-dimensiona per il disegno): onTouch()
  // non ha un canvas per misurare il testo, quindi l'area di tocco puo'
  // risultare un po' piu' larga/stretta della pillola disegnata - accettabile,
  // stessa filosofia di "margini di tolleranza generosi" gia' dichiarata in
  // testa al file.
  void layoutToggles(int topY) {
    togglesY_ = topY;
    const int M = 16;
    const int gap = 10;
    // 02/12/2026: era h=32 (meta' di Theme::TOUCH_MIN=64, la soglia minima
    // dichiarata altrove nel progetto per un tocco comodo col dito, vedi
    // footerH_) - troppo basso per premerli con affidabilita' su schermo
    // reale, probabile causa di "non c'e' un tasto... o se c'e' non si
    // riesce a premere" segnalato dall'utente (insieme al bug vero e proprio
    // di icomStart()/running, vedi ft8_audio_source.h). Area di tocco ora
    // allineata a TOUCH_MIN come il resto della suite.
    const int h = Theme::TOUCH_MIN;
    int x = M;
    rxPill_ = {x, topY, 110, h};
    x += 110 + gap;
    txPill_ = {x, topY, 190, h};
    x += 190 + gap;
    const int modeW = 190;
    for (int i = 0; i < 3; ++i) {
      modePill_[i] = {x, topY, modeW, h};
      x += modeW + gap;
    }
  }

  void refreshIdentity() {
    const char* callsignCStr = (cfg_.callsign.length() > 0) ? cfg_.callsign.c_str() : "NOCALL";
    strncpy(myCall_, callsignCStr, sizeof(myCall_) - 1);
    myCall_[sizeof(myCall_) - 1] = '\0';
    const char* locatorCStr = (cfg_.locator.length() > 0) ? cfg_.locator.c_str() : "JN00";
    strncpy(myGrid_, locatorCStr, sizeof(myGrid_) - 1);
    myGrid_[sizeof(myGrid_) - 1] = '\0';
  }

  // Calcola i 4 Rect dei pulsanti footer (stile UI::button, come il resto
  // della suite) a partire da panelW_/footerY_: chiamata sia da draw() prima
  // di disegnare sia da onTouch() prima del hit-test, cosi' i due restano
  // sempre d'accordo (stesso schema di WaterfallPanel::layout() in
  // ui_widgets.h/panel_waterfall.h).
  void layoutButtons() {
    const int M = 16;
    const int gap = 8;
    int totalW = panelW_ - 2 * M - 3 * gap;
    int w = totalW / 4;
    int y = footerY_ + 8;
    int h = footerH_ - 16;
    for (int i = 0; i < 4; ++i) {
      btn_[i] = {M + i * (w + gap), y, w, h};
    }
  }

  // (La vecchia extractDxCall() euristica e' stata sostituita dal
  // tokenizzatore/classificatore condiviso di ft8_engine.h - vedi onTouch()
  // sopra - cosi' manuale e automatico riconoscono i messaggi allo stesso
  // modo invece di avere due logiche di parsing separate e potenzialmente
  // disallineate.)

  void onButton(int idx) {
    if (!ready_ || ft8eng::isTransmitting()) return;
    if (ft8eng::getMode() != ft8eng::MODE_MANUAL) return;  // in Auto CQ/Auto Risposta decide solo autoTick()
    if (!ft8eng::isTxEnabled()) return;  // "tasto TX" disarmato: nessun invio, nemmeno manuale

    char text[40];
    bool closing = false;  // RR73/73 manuali chiudono e loggano subito, come fa autoTick()
    switch (idx) {
      case 0:  // CQ - avvia un nuovo QSO come chiamante (ruolo CQer)
        ft8eng::s_qso.role = ft8eng::ROLE_CQER;
        ft8eng::oddSlotTx_ = (((int64_t) (millis() / 1000)) % 2) != 0;  // scelta slot arbitraria al momento del CQ
        ft8eng::enterState(ft8eng::QSO_TX_CQ);
        ft8eng::formatCq(text, sizeof(text));
        break;
      case 1:  // Invio contestuale: risposta con locatore / rapporto / conferma,
               // a seconda di dove siamo nella sequenza (vedi currentMessageText())
        if (!ft8eng::currentMessageText(text, sizeof(text))) return;  // nulla da inviare (IDLE/DONE)
        break;
      case 2:  // RR73 - chiude il QSO lato CQer (override manuale: basta avere un dxCall)
        if (ft8eng::s_qso.dxCall[0] == '\0') return;
        ft8eng::formatRR73(text, sizeof(text));
        closing = true;
        break;
      case 3:  // 73 - chiude il QSO lato Answerer (override manuale)
        if (ft8eng::s_qso.dxCall[0] == '\0') return;
        ft8eng::format73(text, sizeof(text));
        closing = true;
        break;
      default:
        return;
    }

    if (ft8eng::send(text) && closing) {
      ft8eng::qsoLogThis();
      ft8eng::s_qso.role = ft8eng::ROLE_NONE;
      ft8eng::s_qso.state = ft8eng::QSO_DONE;
    }
    dirty_ = true;
  }
};
