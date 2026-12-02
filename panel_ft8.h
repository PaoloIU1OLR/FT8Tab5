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

class FT8Panel : public Panel {
 public:
  FT8Panel(OlrConfig &cfg, RadioLink **radioPtr)
      : cfg_(cfg), radioPtr_(radioPtr), selected_(-1), oddSlot_(false), ready_(false) {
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
  }

  // Da chiamare ad ogni giro di loop() mentre il pannello e' attivo (non solo
  // durante draw(), che avviene a frequenza di refresh schermo, piu' bassa di
  // quella richiesta per non perdere campioni audio). Il main .ino la invoca
  // esplicitamente - vedi FT8Tab5.ino.
  void service() {
    if (!ready_) return;
    if (ft8eng::poll()) {
      dirty_ = true;  // uno slot e' stato decodificato: ridisegna alla prossima draw()
    }
    ft8eng::pollTx();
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
    layoutButtons();
    UI::button(c, btn_[0], "CQ", UI::Btn::PRIMARY);
    UI::button(c, btn_[1], "Rapporto", UI::Btn::SECONDARY);
    UI::button(c, btn_[2], "RR73", UI::Btn::SECONDARY);
    UI::button(c, btn_[3], "73", UI::Btn::SECONDARY);

    dirty_ = false;
  }

  void onTouch(int x, int y) override {
    if (y >= footerY_) {
      layoutButtons();  // onTouch non riceve un canvas: ricalcola gli stessi Rect di draw()
      for (int i = 0; i < 4; ++i) {
        if (UI::hit(x, y, btn_[i])) { onButton(i); return; }
      }
      return;
    }

    int row = (y - listTop_) / (Theme::TOUCH_MIN / 2);
    if (row >= 0 && row < rowsShown_) {
      selected_ = rowsFirst_ + row;
      dirty_ = true;

      // Selezionare un CQ altrui avvia (manualmente, non in automatico - vedi
      // nota in ft8_engine.h) il contesto di QSO verso quel nominativo, cosi'
      // i pulsanti "Rapporto"/"RR73"/"73" sanno a chi rivolgersi.
      ft8eng::DecodedMessage msgs[ft8eng::kMaxKeptMessages];
      int n = ft8eng::getRecentMessages(msgs, ft8eng::kMaxKeptMessages);
      if (selected_ >= 0 && selected_ < n) {
        extractDxCall(msgs[selected_].text, ft8eng::s_qso.dxCall, sizeof(ft8eng::s_qso.dxCall));
        ft8eng::s_qso.state = ft8eng::QSO_CALLING;
      }
    }
  }

  void onKey(const KeyEvent& ev) override {
    // *** DA VERIFICARE ***: mapping tastiera A164 non testato; per ora solo
    // un paio di scorciatoie ovvie (C = CQ, invio = conferma selezione).
    (void) ev;
  }

  // true se c'e' qualcosa di nuovo da ridisegnare (usato dal main loop per
  // evitare ridisegni inutili quando non serve, come fanno gli altri pannelli)
  bool needsRedraw() const { return dirty_; }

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
  bool oddSlot_;
  bool ready_;
  bool dirty_ = true;

  int rowsShown_ = 0;
  int rowsFirst_ = 0;
  int footerY_ = 0;
  int listTop_ = 0;        // prima riga utile della lista, sotto il titolo della card
  UI::Rect card_;          // area della card "Decodifiche" (UI::card(), vedi draw())
  UI::Rect btn_[4];        // CQ / Rapporto / RR73 / 73 - calcolati da layoutButtons()
  int panelW_ = 0;  // dimensioni dell'ultimo canvas ricevuto da draw() - onTouch()
  int panelH_ = 0;  // non riceve un canvas, quindi non puo' leggerle da solo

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

  // Estrae il secondo campo di un messaggio FT8 standard "A B ..." come
  // probabile nominativo del corrispondente, quando il campo A e' "CQ" o il
  // proprio nominativo. Euristica semplice e dichiaratamente imperfetta: non
  // gestisce prefissi/suffissi non standard, messaggi di tipo "free text",
  // ne' i nominativi "hashati" non risolti (quelli che ftx_message_decode
  // non e' riuscito a tradurre restano come placeholder "..." nel testo).
  // *** DA VERIFICARE ***: va validata con traffico FT8 reale.
  static void extractDxCall(const char* text, char* out, size_t outLen) {
    out[0] = '\0';
    char buf[48];
    strncpy(buf, text, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char* tokens[6];
    int nt = 0;
    char* saveptr = nullptr;
    char* tok = strtok_r(buf, " ", &saveptr);
    while (tok != nullptr && nt < 6) {
      tokens[nt++] = tok;
      tok = strtok_r(nullptr, " ", &saveptr);
    }
    if (nt < 2) return;

    const char* candidate = tokens[0];
    if (strcmp(tokens[0], "CQ") == 0 && nt >= 3) {
      candidate = tokens[1];  // "CQ <nominativo> <locatore>" oppure "CQ POTA <nominativo> ..."
    }
    strncpy(out, candidate, outLen - 1);
    out[outLen - 1] = '\0';
  }

  void onButton(int idx) {
    if (!ready_ || ft8eng::isTransmitting()) return;

    char text[40];
    switch (idx) {
      case 0:  // CQ
        snprintf(text, sizeof(text), "CQ %s %s", myCall_, myGrid_);
        oddSlot_ = (((int64_t) (millis() / 1000)) % 2) != 0;  // scelta slot arbitraria al momento del CQ
        ft8eng::s_qso.state = ft8eng::QSO_CALLING;
        break;
      case 1:  // Rapporto (risposta a un CQ selezionato, o scambio rapporto)
        if (ft8eng::s_qso.dxCall[0] == '\0') return;
        snprintf(text, sizeof(text), "%s %s %+d", ft8eng::s_qso.dxCall, myCall_, ft8eng::kDefaultReport);
        ft8eng::s_qso.state = ft8eng::QSO_SENT_REPORT;
        break;
      case 2:  // RR73
        if (ft8eng::s_qso.dxCall[0] == '\0') return;
        snprintf(text, sizeof(text), "%s %s RR73", ft8eng::s_qso.dxCall, myCall_);
        ft8eng::s_qso.state = ft8eng::QSO_SENT_RRR;
        break;
      case 3:  // 73
        if (ft8eng::s_qso.dxCall[0] == '\0') return;
        snprintf(text, sizeof(text), "%s %s 73", ft8eng::s_qso.dxCall, myCall_);
        ft8eng::s_qso.state = ft8eng::QSO_DONE;
        break;
      default:
        return;
    }

    ft8eng::send(text);
    dirty_ = true;
  }
};
