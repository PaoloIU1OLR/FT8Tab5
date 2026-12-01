// panel_settings.h - nominativo, locatore, rotazione schermo, reti WiFi (4
// slot, come sul Cardputer), Cluster, collegamento radio (IC-705 via
// WiFi/USB, o da v0.90 QRP Labs QMX/RedCorner via USB - config.radioType),
// luminosita'. Serve anche da esempio di editing testo con TextInput
// (tastiera A164 o virtuale touch, vedi text_input.h).
//
// v1.90 - RISCRITTO A PAGINE ("Generale" / "WiFi" / "Radio").
// Fino alla v1.80 tutte le righe stavano in un'unica colonna da y=100 con
// passo 56 px: 12 righe generali arrivavano gia' a y=772, oltre i 664 px
// del pannello (720 - barra di stato), e l'intera sezione Radio - tipo
// radio, modo di collegamento, credenziali e soprattutto la riga
// "[ COLLEGA ]" - finiva fuori schermo, irraggiungibile: dal Tab5 non si
// sarebbe potuta collegare nessuna radio. In piu' le password delle 4 reti
// WiFi non avevano un campo (solo lo SSID), quindi una rete nuova non era
// configurabile dal Tab5 stesso, e la luminosita' (config.brightness,
// chiave BRIGHT) non era regolabile. Ora:
//   - tre schede in alto, ognuna con al massimo 9 righe (stanno sempre);
//   - pagina WiFi con SSID + password per ogni slot (password mascherata);
//   - luminosita' a passi (tocco = passo successivo, applicata subito);
//   - righe costruite in un elenco unico usato SIA per disegnare SIA per il
//     tocco, cosi' non possono piu' disallinearsi (prima: indici di riga
//     fissi in rowFieldId() + coordinate y memorizzate a parte per la
//     sezione radio).
// Stesse chiavi SD e stessa logica di collegamento radio di prima.
#pragma once
#include "../panel_base.h"
#include "../theme.h"
#include "../config.h"
#include "../text_input.h"
#include "../radio_icom705_link.h"
#include "../radio_qmx_link.h"
#include "../wifi_mgr.h"
#include <WiFi.h>   // v1.92: scansione reti nella pagina WiFi (WiFi.scanNetworks())

class SettingsPanel : public Panel {
public:
  // radioIcom/radioQmx: entrambi gli oggetti radio concreti (uno per
  // tipo), SEMPRE gli stessi due del .ino - radioType (v0.90) decide solo
  // quale dei due questo pannello collega/scollega/mostra come attivo.
  SettingsPanel(OlrConfig &cfg, Icom705Link *radioIcom, QmxLink *radioQmx)
    : cfg_(cfg), radio_(radioIcom), radioQmx_(radioQmx) {}

  const char *name() const override { return "Settaggi"; }

  void onEnter() override { editingField_ = -1; wifiScanning_ = false; }
  void onExit() override {
    if (editingField_ >= 0) commitEdit();
    configSave(cfg_);
  }

  void draw(M5Canvas &canvas) override {
    canvas.fillScreen(Theme::COL_PANEL_BG);
    lastW_ = canvas.width();
    canvas.setTextColor(Theme::COL_ACCENT2);
    canvas.setTextSize(Theme::TXT_TITLE);
    canvas.drawString("Settaggi", 24, 20);

    // --- schede ---
    static const char *tabNames[3] = {"Generale", "WiFi", "Radio"};
    for (int i = 0; i < 3; i++) {
      int tx = tabX(i);
      bool sel = (page_ == i);
      canvas.fillRoundRect(tx, TAB_Y, tabW(), TAB_H, 8, sel ? Theme::COL_ACCENT_DIM : Theme::COL_PANEL2);
      canvas.setTextColor(sel ? Theme::COL_ACCENT : Theme::COL_TEXT_DIM);
      canvas.setTextSize(Theme::TXT_BODY);
      canvas.drawCenterString(tabNames[i], tx + tabW() / 2, TAB_Y + 10);
    }

    buildRows();
    int valX = valueX();
    for (int r = 0; r < rowCount_; r++) {
      const Row &row = rows_[r];
      int y = ROWS_Y + r * ROW_H;
      bool editing = (row.kind == Row::EDIT && editingField_ == row.id);
      if (editing) canvas.fillRoundRect(16, y - 6, canvas.width() - 32, ROW_H - 4, 6, Theme::COL_ACCENT_DIM);
      canvas.setTextSize(Theme::TXT_BODY);
      canvas.setTextColor(Theme::COL_TEXT_DIM);
      Theme::drawFit(canvas, row.label, 32, y, valX - 44);
      String shown = editing ? (buf_ + "_") : row.value;   // in modifica anche le password si vedono in chiaro (si digitano sul touch)
      if (shown.length() == 0) shown = "(vuoto)";
      canvas.setTextColor(editing ? Theme::COL_ACCENT : row.color);
      Theme::drawFit(canvas, shown, valX, y, canvas.width() - valX - 24);
    }

    canvas.setTextColor(Theme::COL_TEXT_DIM);
    canvas.setTextSize(Theme::TXT_SMALL);
    int helpY = ROWS_Y + rowCount_ * ROW_H + 6;
    if (helpY < canvas.height() - 24)
      Theme::drawFit(canvas, "Tocca una riga per modificarla. Invio = conferma, Esc = annulla.", 32, helpY, canvas.width() - 56);
  }

  void onTouch(int x, int y) override {
    if (editingField_ >= 0) { commitEdit(); return; }
    for (int i = 0; i < 3; i++) {
      if (x >= tabX(i) && x < tabX(i) + tabW() && y >= TAB_Y && y < TAB_Y + TAB_H) { page_ = i; return; }
    }
    if (y < ROWS_Y - 10) return;
    buildRows();
    int r = (y - (ROWS_Y - 10)) / ROW_H;
    if (r < 0 || r >= rowCount_) return;
    const Row &row = rows_[r];
    switch (row.kind) {
      case Row::EDIT:
        // v1.92: ricorda quale slot WiFi si sta toccando, cosi' "Cerca reti"
        // sa dove mettere la rete scelta anche se non si e' ancora aperta
        // una ricerca prima di editare manualmente.
        if (row.id >= F_WIFI_SSID && row.id < F_WIFI_SSID + OlrConfig::MAX_WIFI_SLOTS)
          wifiScanSlot_ = row.id - F_WIFI_SSID;
        else if (row.id >= F_WIFI_PASS && row.id < F_WIFI_PASS + OlrConfig::MAX_WIFI_SLOTS)
          wifiScanSlot_ = row.id - F_WIFI_PASS;
        startEdit(row.id);
        break;
      case Row::ACTION: doAction(row.id); break;
      default: break;
    }
  }

  void onKey(const KeyEvent &ev) override {
    if (editingField_ < 0) return;
    switch (ev.action) {
      case KeyAction::Enter: commitEdit(); break;
      case KeyAction::Esc: cancelEdit(); break;
      case KeyAction::Backspace:
        if (buf_.length() > 0) buf_.remove(buf_.length() - 1);
        break;
      case KeyAction::Char:
        buf_ += ev.ch;
        break;
      default: break;
    }
  }

private:
  OlrConfig &cfg_;
  Icom705Link *radio_;
  QmxLink *radioQmx_;
  int page_ = 0;           // 0 Generale, 1 WiFi, 2 Radio
  int editingField_ = -1;
  String buf_;
  int lastW_ = 1060;

  // v1.92: ricerca reti WiFi visibili, per non dover digitare l'SSID a
  // mano. wifiScanSlot_ e' lo slot (0..3) a cui si applica la rete scelta:
  // segue l'ultimo campo WiFi (SSID o password) toccato, cosi' basta
  // toccare lo slot che si vuole configurare e poi "Cerca reti" - default
  // al primo slot se non se ne e' ancora toccato nessuno.
  bool wifiScanning_ = false;
  int wifiScanSlot_ = 0;
  static constexpr int MAX_SCAN = 8;
  String scanSsid_[MAX_SCAN];
  int32_t scanRssi_[MAX_SCAN];
  int scanCount_ = 0;

  static constexpr int TAB_Y = 70, TAB_H = 44;
  // v2.1x: 42 -> 39 px per riga - fa posto alla nuova riga "Spegni display
  // dopo" nella pagina Generale (13 righe adesso, invece di 12), restando
  // dentro ai 664 px del pannello (720 - barra di stato): 140 + 13*39 = 647,
  // + la riga d'aiuto sotto = 653, ancora dentro.
  static constexpr int ROWS_Y = 140, ROW_H = 39;

  int tabW() const { int w = (lastW_ - 48 - 2 * 12) / 3; return w > 220 ? 220 : w; }
  int tabX(int i) const { return 24 + i * (tabW() + 12); }
  int valueX() const { int v = lastW_ * 45 / 100; return v > 440 ? 440 : v; }

  // Una riga della pagina corrente: EDIT = campo di testo (id = fieldId),
  // ACTION = tocco che cicla/esegue (id = actionId), INFO = solo lettura.
  struct Row {
    enum Kind { EDIT, ACTION, INFO } kind = INFO;
    int id = -1;
    String label;
    String value;
    uint32_t color = Theme::COL_TEXT;
    bool secret = false;
  };
  static constexpr int MAX_ROWS = 13;
  Row rows_[MAX_ROWS];
  int rowCount_ = 0;

  // id dei campi di testo (stessa numerazione storica dove esisteva gia')
  enum FieldId {
    F_CALL = 0, F_LOC = 1, F_MYPOTA = 2,   // v2.1x
    F_WIFI_SSID = 10,   // 10..13
    F_WIFI_PASS = 40,   // 40..43 (nuovo v1.90)
    F_CLHOST = 20, F_CLPORT = 21, F_ALT = 22, F_BACKUP = 25,
    F_RSSID = 31, F_RWPASS = 32, F_RIP = 33, F_RUSER = 34, F_RPASS = 35,
    F_QRZUSER = 26, F_QRZPASS = 27,   // v2.1x
  };
  enum ActionId { A_ROTATION = 100, A_UTCOFF, A_BRIGHT, A_DSLEEP, A_RTYPE, A_RMODE, A_RCONNECT,
                  A_WIFI_SCAN = 200, A_WIFI_SCAN_CANCEL = 201, A_WIFI_PICK_BASE = 210 /* .. +MAX_SCAN-1 */ };

  void addEdit(int id, const String &label, const String &value, bool secret = false) {
    if (rowCount_ >= MAX_ROWS) return;
    Row &r = rows_[rowCount_++];
    r = Row(); r.kind = Row::EDIT; r.id = id; r.label = label; r.secret = secret;
    r.value = secret ? (value.length() ? String("********") : String("")) : value;
  }
  void addAction(int id, const String &label, const String &value, uint32_t color = Theme::COL_TEXT) {
    if (rowCount_ >= MAX_ROWS) return;
    Row &r = rows_[rowCount_++];
    r = Row(); r.kind = Row::ACTION; r.id = id; r.label = label; r.value = value; r.color = color;
  }

  void buildRows() {
    rowCount_ = 0;
    if (page_ == 0) {
      addEdit(F_CALL, "Nominativo", cfg_.callsign);
      addEdit(F_LOC, "Locatore", cfg_.locator);
      addEdit(F_MYPOTA, "Parco POTA (mia attivazione)", cfg_.myPota);   // v2.1x
      static const char *rot[3] = {"Automatica (sensore)", "Orizzontale (bloccata)", "Verticale (bloccata)"};
      addAction(A_ROTATION, "Rotazione schermo", rot[cfg_.rotationMode % 3]);
      int off = cfg_.utcOffsetMin;
      char b[24];
      snprintf(b, sizeof(b), "UTC%s%d:%02d", off >= 0 ? "+" : "-", abs(off) / 60, abs(off) % 60);
      addAction(A_UTCOFF, "Fuso orario locale", b);
      addAction(A_BRIGHT, "Luminosita'", String((int) cfg_.brightness * 100 / 255) + "%");
      // v2.1x: risparmio batteria - richiesta esplicita dell'utente ("possiamo
      // spegnere il display dopo un tot di inattivita' e riaccenderlo toccando
      // lo schermo o un tasto della tastiera?"). Riusa cfg_.standbySeconds, un
      // campo gia' presente (chiave SD SLEEP, portato dalla Cardputer) ma mai
      // collegato a nulla su questo progetto Tab5 - vedi dsleepLabel()/.ino
      // per l'uso vero (spegnimento/riaccensione display).
      addAction(A_DSLEEP, "Spegni display dopo", dsleepLabel(cfg_.standbySeconds));
      addEdit(F_ALT, "Quota stazione (m)", String(cfg_.stationAltM));
      addEdit(F_CLHOST, "Cluster host", cfg_.clusterHost);
      addEdit(F_CLPORT, "Cluster porta", String(cfg_.clusterPort));
      addEdit(F_BACKUP, "Backup log (URL, vuoto=OFF)", cfg_.logBackupUrl);
      // v2.1x: credenziali QRZ.com (XML Lookup API) - richiesto esplicitamente
      // dall'utente per scaricare nome/altri dati dal Log col bottone "Cerca
      // su QRZ" (vedi qrz_lookup.h, panel_log.h). Richiede un abbonamento
      // "XML Data" su QRZ.com, altrimenti la ricerca torna un errore di
      // autorizzazione (visibile nel Log, non qui).
      addEdit(F_QRZUSER, "QRZ.com utente", cfg_.qrzUser);
      addEdit(F_QRZPASS, "QRZ.com password", cfg_.qrzPass, true);
    } else if (page_ == 1) {
      if (wifiScanning_) {
        addAction(A_WIFI_SCAN_CANCEL, "< Annulla ricerca", "torna all'elenco slot");
        if (scanCount_ == 0) {
          addAction(-1, "(nessuna rete trovata)", "");
        } else {
          for (int i = 0; i < scanCount_; i++)
            addAction(A_WIFI_PICK_BASE + i, scanSsid_[i], String(scanRssi_[i]) + " dBm -> WiFi " + String(wifiScanSlot_ + 1));
        }
      } else {
        addAction(A_WIFI_SCAN, "Cerca reti disponibili", "-> compila WiFi " + String(wifiScanSlot_ + 1));
        for (int i = 0; i < OlrConfig::MAX_WIFI_SLOTS; i++) {
          addEdit(F_WIFI_SSID + i, "WiFi " + String(i + 1) + " - nome (SSID)", cfg_.wifi[i].ssid);
          addEdit(F_WIFI_PASS + i, "WiFi " + String(i + 1) + " - password", cfg_.wifi[i].pass, true);
        }
      }
    } else {
      static const char *types[3] = {"IC-705", "QRP Labs QMX", "RedCorner (uSDX+)"};
      addAction(A_RTYPE, "Tipo radio", types[cfg_.radioType % 3]);
      if (cfg_.radioType == 0) {   // solo l'IC-705 ha WiFi/Remote - QMX/RedCorner sono solo USB
        static const char *modes[3] = {"WiFi: rete del 705 (AP)", "WiFi: rete di casa/hotspot", "Cavo USB"};
        addAction(A_RMODE, "Collegamento 705", modes[cfg_.radioMode % 3]);
        if (cfg_.radioMode != 2) {   // 2 = USB: rete/IP non servono
          addEdit(F_RSSID, "Rete del 705 (SSID)", cfg_.radioSsid);
          addEdit(F_RWPASS, "Password rete", cfg_.radioWpass, true);
          if (cfg_.radioMode == 1) addEdit(F_RIP, "IP radio", cfg_.radioIp);   // rete di casa/hotspot: serve l'IP
        }
        addEdit(F_RUSER, "Utente radio (Remote)", cfg_.radioUser);
        addEdit(F_RPASS, "Password radio", cfg_.radioPass, true);
      }
      uint32_t col;
      String txt = connectText(col);
      addAction(A_RCONNECT, "Radio", txt, col);
    }
  }

  String *fieldRef(int fieldId) {
    if (fieldId == F_CALL) return &cfg_.callsign;
    if (fieldId == F_LOC) return &cfg_.locator;
    if (fieldId == F_MYPOTA) return &cfg_.myPota;   // v2.1x
    if (fieldId >= F_WIFI_SSID && fieldId < F_WIFI_SSID + OlrConfig::MAX_WIFI_SLOTS) return &cfg_.wifi[fieldId - F_WIFI_SSID].ssid;
    if (fieldId >= F_WIFI_PASS && fieldId < F_WIFI_PASS + OlrConfig::MAX_WIFI_SLOTS) return &cfg_.wifi[fieldId - F_WIFI_PASS].pass;
    if (fieldId == F_CLHOST) return &cfg_.clusterHost;
    if (fieldId == F_BACKUP) return &cfg_.logBackupUrl;
    if (fieldId == F_QRZUSER) return &cfg_.qrzUser;   // v2.1x
    if (fieldId == F_QRZPASS) return &cfg_.qrzPass;   // v2.1x
    if (fieldId == F_RSSID) return &cfg_.radioSsid;
    if (fieldId == F_RWPASS) return &cfg_.radioWpass;
    if (fieldId == F_RIP) return &cfg_.radioIp;
    if (fieldId == F_RUSER) return &cfg_.radioUser;
    if (fieldId == F_RPASS) return &cfg_.radioPass;
    return nullptr; // F_CLPORT e F_ALT sono numerici, gestiti a parte
  }

  void startEdit(int fieldId) {
    editingField_ = fieldId;
    if (fieldId == F_CLPORT) buf_ = String(cfg_.clusterPort);
    else if (fieldId == F_ALT) buf_ = String(cfg_.stationAltM);
    else {
      String *ref = fieldRef(fieldId);
      if (!ref) { editingField_ = -1; return; }
      buf_ = *ref;
    }
    TextInput::setTextEntryMode(true);
  }

  void commitEdit() {
    if (editingField_ < 0) return;
    if (editingField_ == F_CLPORT) {
      cfg_.clusterPort = (uint16_t) constrain(buf_.toInt(), 1, 65535);
    } else if (editingField_ == F_ALT) {
      cfg_.stationAltM = (int16_t) constrain(buf_.toInt(), -500, 9000);
    } else {
      String *ref = fieldRef(editingField_);
      if (ref) {
        if (editingField_ == F_CALL || editingField_ == F_LOC || editingField_ == F_MYPOTA) { buf_.trim(); buf_.toUpperCase(); }
        *ref = buf_;
      }
    }
    editingField_ = -1;
    TextInput::setTextEntryMode(false);
    configSave(cfg_);
  }

  void cancelEdit() {
    editingField_ = -1;
    TextInput::setTextEntryMode(false);
  }

  void doAction(int id) {
    if (id >= A_WIFI_PICK_BASE && id < A_WIFI_PICK_BASE + MAX_SCAN) {
      int i = id - A_WIFI_PICK_BASE;
      if (i < scanCount_) {
        cfg_.wifi[wifiScanSlot_].ssid = scanSsid_[i];
        configSave(cfg_);
      }
      wifiScanning_ = false;
      return;
    }
    switch (id) {
      case A_WIFI_SCAN: startWifiScan(); break;
      case A_WIFI_SCAN_CANCEL: wifiScanning_ = false; break;
      case A_ROTATION:
        cfg_.rotationMode = (cfg_.rotationMode + 1) % 3;
        configSave(cfg_);
        break;
      case A_UTCOFF:
        cfg_.utcOffsetMin += 30;
        if (cfg_.utcOffsetMin > 14 * 60) cfg_.utcOffsetMin = -12 * 60; // range UTC-12..UTC+14
        configSave(cfg_);
        break;
      case A_BRIGHT: {
        // passi 20/40/60/80/100% -> poi di nuovo 20% (mai a zero: schermo nero)
        static const uint8_t steps[5] = {51, 102, 153, 204, 255};
        int next = 0;   // se gia' al massimo (o oltre l'ultimo passo) si riparte dal 20%
        for (int i = 0; i < 5; i++) { if (steps[i] > cfg_.brightness + 5) { next = i; break; } }
        cfg_.brightness = steps[next];
        M5.Display.setBrightness(cfg_.brightness);
        configSave(cfg_);
        break;
      }
      case A_DSLEEP: {
        // v2.1x: Mai -> 30s -> 1min -> 2min -> 5min -> 10min -> Mai...
        static const uint16_t steps[6] = {0, 30, 60, 120, 300, 600};
        int next = 0;
        for (int i = 0; i < 6; i++) { if (steps[i] > cfg_.standbySeconds) { next = i; break; } }
        cfg_.standbySeconds = steps[next];
        configSave(cfg_);
        break;
      }
      case A_RTYPE:
        cfg_.radioType = (cfg_.radioType + 1) % 3;
        configSave(cfg_);
        setActiveRadioType(cfg_.radioType);
        break;
      case A_RMODE:
        cfg_.radioMode = (cfg_.radioMode + 1) % 3; // 0=AP,1=Rete,2=USB
        configSave(cfg_);
        break;
      case A_RCONNECT:
        toggleRadioConnect();
        break;
    }
  }

  void toggleRadioConnect() {
    if (cfg_.radioType != 0) {   // QMX o RedCorner: stesso motore Kenwood, nessuna config da preparare
      if (!radioQmx_) return;
      if (radioQmx_->busy() || radioQmx_->isConnected()) { radioQmx_->requestDisconnect(); return; }
      radioQmx_->begin();
      return;
    }
    if (!radio_) return;
    if (radio_->disconnecting()) return;   // ripristino gia' in corso (v1.16): un secondo tocco non serve
    if (radio_->busy() || radio_->isConnected()) { radio_->requestDisconnect(); return; }

    // Modo "Rete di casa/hotspot" (1): il motore si aspetta il WiFi gia'
    // connesso (doConnect() in radio_icom705.h fallisce subito
    // altrimenti) - novita' v0.82: chiediamo prima a WifiMgr di (ri)provarci.
    if (cfg_.radioMode == 1) WifiMgr::requestReconnect(cfg_, radio_->usesOwnWifiNetwork());

    icom705::Config c = {};
    c.mode = cfg_.radioMode;
    cfg_.radioSsid.toCharArray(c.ssid, sizeof(c.ssid));
    cfg_.radioWpass.toCharArray(c.wpass, sizeof(c.wpass));
    cfg_.radioIp.toCharArray(c.ip, sizeof(c.ip));
    cfg_.radioUser.toCharArray(c.user, sizeof(c.user));
    cfg_.radioPass.toCharArray(c.pass, sizeof(c.pass));
    c.audio = (cfg_.radioMode != 2) ? 1 : 0;
    radio_->setCivAddr(cfg_.radioCivAddr);
    radio_->setConfig(c);
    radio_->begin();
  }

  // v1.92: scansione reti WiFi visibili (bloccante - accettabile qui,
  // schermata Settaggi, come gia' fa WifiMgr::connectBestKnown() al boot).
  // Ordina per segnale decrescente e deduplica SSID ripetuti (piu' access
  // point con lo stesso nome, tipico di reti mesh/aziendali): l'utente
  // vede un solo risultato per rete, non uno per ogni AP fisico.
  void startWifiScan() {
    WiFi.mode(WIFI_STA);
    int n = WiFi.scanNetworks();
    scanCount_ = 0;
    if (n > 0) {
      int nn = n > 64 ? 64 : n;
      int order[64];
      for (int i = 0; i < nn; i++) order[i] = i;
      for (int i = 0; i < nn - 1; i++)
        for (int j = 0; j < nn - 1 - i; j++)
          if (WiFi.RSSI(order[j]) < WiFi.RSSI(order[j + 1])) {
            int t = order[j]; order[j] = order[j + 1]; order[j + 1] = t;
          }
      for (int i = 0; i < nn && scanCount_ < MAX_SCAN; i++) {
        String ss = WiFi.SSID(order[i]);
        if (ss.length() == 0) continue;   // rete nascosta, non selezionabile dalla lista
        bool dup = false;
        for (int k = 0; k < scanCount_; k++) if (scanSsid_[k] == ss) { dup = true; break; }
        if (dup) continue;
        scanSsid_[scanCount_] = ss;
        scanRssi_[scanCount_] = WiFi.RSSI(order[i]);
        scanCount_++;
      }
    }
    WiFi.scanDelete();
    wifiScanning_ = true;
  }

  // v2.1x: etichetta della riga "Spegni display dopo" (0 = mai, altrimenti
  // secondi - mostrati come minuti quando sono un multiplo esatto, altrimenti
  // in secondi, cosi' "30" non diventa "0 min").
  static String dsleepLabel(uint16_t sec) {
    if (sec == 0) return "Mai";
    if (sec % 60 == 0) return String(sec / 60) + " min";
    return String(sec) + " s";
  }

  // Testo/colore della riga "Radio" (stessa logica della v1.16/v1.80).
  String connectText(uint32_t &col) {
    bool kenwood = cfg_.radioType != 0;
    bool connected = kenwood ? (radioQmx_ && radioQmx_->isConnected()) : (radio_ && radio_->isConnected());
    bool busy = (kenwood ? (radioQmx_ && radioQmx_->busy()) : (radio_ && radio_->busy())) && !connected;
    bool disconnecting = !kenwood && radio_ && radio_->disconnecting();
    col = disconnecting ? Theme::COL_WARN : (connected ? Theme::COL_OK : (busy ? Theme::COL_WARN : Theme::COL_ACCENT));
    if (disconnecting) return "Ripristino in corso...";
    if (connected) return "COLLEGATA - [ SCOLLEGA ]";
    if (busy) return String(kenwood ? radioQmx_->stateText() : radio_->stateText()) + " - [ ANNULLA ]";
    if (kenwood && radioQmx_ && radioQmx_->lastError() != 0) { col = Theme::COL_ERR; return String(radioQmx_->errorText()) + " - [ RIPROVA ]"; }
    if (!kenwood && radio_ && radio_->lastError() != 0) { col = Theme::COL_ERR; return String(radio_->errorText()) + " - [ RIPROVA ]"; }
    return "[ COLLEGA ]";
  }
};
