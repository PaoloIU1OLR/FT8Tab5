// radio_icom705_link.h - COPIA da OLR Suite Tab5 per il fork FT8Tab5
// (01/12/2026), con una sola aggiunta: setPtt() piu' sotto (CI-V 0x1C,
// DA VERIFICARE - vedi commento sul posto). Tutto il resto e' identico
// all'originale.
//
// adatta il motore icom705 (radio_icom705.h, portato
// dalla OLR Suite Cardputer) all'interfaccia comune RadioLink, cosi' i
// pannelli (Cluster, poi Log/Rotore) continuano a parlare solo con
// RadioLink senza sapere se sotto c'e' WiFi o USB.
//
// icom705:: e' un modulo "globale" (un solo collegamento alla volta, come
// sul Cardputer): questa classe e' pensata per essere istanziata una sola
// volta in OLR_Suite_Tab5.ino.
//
// L'indirizzo CI-V del 705 (0xA4 di default) e il nostro indirizzo
// controller (0xE0, "PC/software di terze parti") non fanno parte del
// trasporto icom705:: - li aggiungiamo qui per costruire/leggere i frame
// CI-V completi (FE FE <to> <from> <cmd> ... FD), esattamente come fa
// l'app Cardputer nel proprio .ino.
//
// v1.16 (20/11/2026): fotografia/ripristino completo della radio,
// AGGANCIATI ALLA CONNESSIONE, non al Doppler satellitare - richiesta
// esplicita dell'utente: "il salvataggio e ripristino dovrebbe essere
// automatico alla connessione e disconnessione della radio... a
// prescindere che io usa il Doppler o solo altre funzioni più leggere".
// Alla connessione (update() rileva icom705::ready() appena diventato
// vero) si fa una fotografia completa della radio (VFO selezionato E
// l'altro: frequenza, modo, filtro, toni; split) con una coda CI-V
// asincrona con conferma PORTATA dalla Cardputer (prima vissuta in
// sat_doppler.h, legata solo al Doppler - vedi quel file per la storia).
// Alla richiesta di disconnessione (requestDisconnect(), chiamata da
// Settings invece di disconnect()) si ripristina tutto e SI RILEGGE la
// radio per verificare, poi si chiude davvero la connessione - cosi'
// qualunque cosa sia stata fatta nel frattempo (Cluster, CW Assist,
// Doppler satellitare, Spettro...) non conta: alla disconnessione la
// radio torna al punto di origine. Se un punto di ripristino resta
// "dirty" da una sessione precedente (es. riavvio/crash a meta' sessione),
// la prossima connessione lo trova e non lo sovrascrive (la fotografia di
// quella sessione precedente e' ancora quella giusta da ripristinare) -
// nessuna UI dedicata necessaria, si risolve da solo alla prossima
// disconnessione vera. Vedi icomsnap:: in fondo al file.
#pragma once
#include "radio_link.h"
#include "radio_icom705.h"
#include <SD.h>
#include <math.h>
#include <string.h>
#include <time.h>

class Icom705Link; // avanti (icomsnap:: lo usa prima della sua definizione)

// ---------------------------------------------------------------------
//  icomsnap:: - fotografia/ripristino completo della radio, agganciati
//  al ciclo di vita della connessione (vedi commento in testa al file).
//  Implementazione completa dopo la classe Icom705Link (le funzioni qui
//  sotto sono dichiarate e usate dalla classe, definite piu' in basso -
//  stesso schema di forward-declare usato altrove nel progetto per le
//  dipendenze circolari tra un modulo e la sua "coda" asincrona).
// ---------------------------------------------------------------------
namespace icomsnap {
  inline void onConnected(Icom705Link &radio);      // appena connessi: fotografia (se non ce n'e' gia' una pendente)
  inline void pump(Icom705Link &radio);             // da chiamare ogni update(): avanza la coda CI-V
  inline bool requestRestore(Icom705Link &radio);   // true se ha avviato un ripristino (aspettare prima di disconnettere davvero)
  inline bool idle();                                // true se non c'e' nessuna fotografia/ripristino in corso
  inline bool restoring();                           // true durante il ripristino (per l'UI di Settings)
}

class Icom705Link : public RadioLink {
public:
  // cfg va già riempita con mode/ssid/wpass/ip/user/pass/audio prima di
  // chiamare begin() (vedi Config in radio_icom705.h).
  Icom705Link(uint8_t civAddr = 0xA4, uint8_t myAddr = 0xE0)
    : civAddr_(civAddr), myAddr_(myAddr) {}

  void setConfig(const icom705::Config &cfg) { cfg_ = cfg; }
  void setCivAddr(uint8_t a) { civAddr_ = a; }

  bool begin() override {
    if (icom705::busy()) return true; // già in corso/collegato
    return icom705::start(cfg_);
  }

  // disconnect() resta per uso interno/emergenza: chiude subito, SENZA
  // ripristinare nulla. I pannelli (Settings) devono chiamare
  // requestDisconnect() invece - vedi commento v1.16 in testa al file.
  void disconnect() { icom705::stop(); }

  // Chiede la disconnessione "vera": avvia il ripristino della fotografia
  // (se ce n'e' una) e chiude solo quando e' finito (o dopo un timeout di
  // sicurezza, in caso la radio sia sparita a meta' ripristino). Va
  // chiamata una volta sola; update() finisce il lavoro.
  void requestDisconnect() {
    if (pendingDisconnect_) return;
    if (icomsnap::requestRestore(*this)) {
      pendingDisconnect_ = true;
      disconnectReqMs_ = millis();
    } else {
      icom705::stop();
    }
  }
  // true mentre si aspetta la fine del ripristino prima di disconnettere
  // davvero (per l'UI di Settings: mostra "Ripristino in corso...").
  bool disconnecting() const { return pendingDisconnect_; }
  bool restoringSnapshot() const { return icomsnap::restoring(); }

  bool busy() const { return icom705::busy(); }
  int state() const { return icom705::g_state; }
  int lastError() const { return icom705::g_err; }
  const char *stateText() const { return icom705::stateText(icom705::g_state); }
  const char *errorText() const { return icom705::errText(icom705::g_err); }
  const char *transportName() const override {
    return cfg_.mode == icom705::MODE_USB ? "USB" : "WiFi";
  }

  void update() override {
    uint8_t f[icom705::CIV_MAX], len;
    while (icom705::recvCiv(f, len)) {
      // Frame completo: f[0]=FE f[1]=FE f[2]=to f[3]=from f[4]=cmd f[5..]=dati.
      // *** Bug trovato e corretto qui (v1.06): la versione precedente
      // controllava f[2] (l'indirizzo "to", sempre myAddr_=0xE0) invece di
      // f[4] (il comando vero) - frequencyHz() non si aggiornava mai da
      // una risposta/eco 0x03/0x05. Scoperto rileggendo questo file per
      // aggiungere i comandi scope qui sotto, corretto perche' a costo e
      // rischio zero (nessun'altra logica dipende dal valore vecchio). ***
      // v1.90: anche 0x00 = frequenza inviata spontaneamente dalla radio con
      // "CI-V Transceive" ON (default del 705) quando si gira la manopola:
      // prima frequencyHz() restava ferma al valore dell'ultima richiesta
      // esplicita. len >= 10: FE FE to from cmd + 5 byte BCD (prima >= 9,
      // un byte in meno di quelli poi letti da bcdToHz()).
      if (len >= 10 && (f[4] == 0x00 || f[4] == 0x03 || f[4] == 0x05)) { // frequenza (broadcast/risposta/eco)
        freqHz_ = bcdToHz(&f[5]);
        gotAnyFrame_ = true;
      } else if (len >= 7 && (f[4] == 0x04 || f[4] == 0x01)) {
        // v2.1x: modo (risposta a requestMode(), comando 0x04, oppure
        // broadcast spontaneo "CI-V Transceive" comando 0x01 quando si
        // cambia modo a mano sulla radio - stesso meccanismo gia' usato
        // sopra per la frequenza spontanea, comando 0x00) - richiesto
        // esplicitamente dall'utente per il Log ("se e' collegata una
        // radio il modo deve essere letto da li'"). f[5] = codice modo,
        // f[6] = filtro (non serve al Log, si ignora).
        const char *name = civModeToName(f[5]);
        if (name[0]) modeName_ = name;
        gotAnyFrame_ = true;
      } else if (len >= 3) {
        gotAnyFrame_ = true;
      }
      // Fan-out (v1.16): oltre al parsing "semplice" qui sopra, ogni frame
      // va anche a icomsnap:: (coda fotografia/ripristino), che non legge
      // mai direttamente da icom705::recvCiv() - e' una coda distruttiva a
      // un solo consumatore, e questo update() e' quel consumatore. I
      // frame scope (27 00) non arrivano mai qui: vengono intercettati e
      // consumati dentro icom705:: stesso (radio_icom705.h), quindi non
      // c'e' conflitto col loro consumo separato.
      pushFrame(f, len);
    }

    bool nowConn = icom705::ready();
    if (nowConn && !wasConnected_) {
      wasConnected_ = true;
      icomsnap::onConnected(*this);
      requestMode();      // v2.1x: modo attuale subito alla connessione, non solo al primo cambio manuale
      requestFrequency();  // 02/12/2026: FT8Tab5, idem per la frequenza - prima non veniva mai chiesta
                            // esplicitamente alla connessione (solo requestMode() lo era): freqHz_
                            // restava 0/non aggiornata finche' non arrivava un broadcast Transceive
                            // (es. un cambio manuale sulla radio) o un comando setFrequencyHz() nostro
                            // con relativo eco. Segnalato dall'utente: "deve esserci la lettura della
                            // frequenza e modo da radio" una volta collegata.
    } else if (!nowConn) {
      wasConnected_ = false;
      modeName_ = "";  // v2.1x: radio sparita -> il Log torna al selettore manuale (modeName() vuoto)
    }
    icomsnap::pump(*this);

    if (pendingDisconnect_) {
      if (icomsnap::idle() || millis() - disconnectReqMs_ > 4000) {
        pendingDisconnect_ = false;
        icom705::stop();
      }
    }
  }

  bool isConnected() const override { return icom705::ready(); }
  int lastErrorCode() const override { return lastError(); } // per il pallino CAT (v1.17)

  // true se la radio sta usando il WiFi per conto proprio (modo AP del
  // 705: la rete e' la radio stessa, non quella di casa) - usato da
  // WifiMgr (v0.82) per non interferire mentre questa connessione e'
  // attiva o in corso. Va chiamato dalla stessa unita' di compilazione
  // dove vive l'oggetto radioLink (es. OLR_Suite_Tab5.ino): vedi nota in
  // wifi_mgr.h sul perche' WifiMgr non puo' controllarlo da solo.
  bool usesOwnWifiNetwork() const override { return icom705::wifiActive() && icom705::mode() == icom705::MODE_AP; }

  // FT8Tab5 (02/12/2026): audio TX via rete per qualunque modo WiFi (AP o
  // Rete, non solo AP come usesOwnWifiNetwork() sopra - li' il distinguo
  // serve a WifiMgr per sapere se puo' toccare il WiFi, qui serve solo
  // sapere se la sessione audio di rete del 705 c'e' o no, e c'e' in
  // entrambi i modi WiFi). In MODE_USB resta false: li' l'audio passa dal
  // percorso USB sotto, non dalla rete.
  bool usesNetworkAudioTx() const override { return icom705::mode() != icom705::MODE_USB; }

  // FT8Tab5 (02/12/2026): audio TX via USB (vedi blocco "Audio USB (RX+TX)"
  // in radio_icom705.h) - vero solo in MODE_USB E se l'interfaccia audio USB
  // del 705 e' stata trovata (mai provata su hardware vero, vedi commenti
  // dettagliati li'). Le quattro funzioni sotto avvolgono icom705::, stessa
  // API generica gia' usata da QmxLink (radio_qmx_link.h) per la QMX.
  bool usesUsbAudioTx() const override { return icom705::mode() == icom705::MODE_USB && icom705::usbAudioTxAvailable(); }
  bool usbAudioTxStart() override { icom705::setUsbAudioTx(true); return true; }
  int  usbAudioTxPush(const int16_t* pcm, int n) override { return icom705::sendAudioPcmUsb(pcm, n); }
  int  usbAudioTxQueued() const override { return icom705::usbAudioTxQueuedSamples(); }
  void usbAudioTxStop() override { icom705::setUsbAudioTx(false); }
  bool recentActivity() const override { return icom705::recentActivity(); }
  double frequencyHz() const override { return freqHz_; }
  String modeName() const override { return modeName_; }   // v2.1x

  bool setFrequencyHz(double hz) override {
    if (!icom705::ready()) return false;
    uint8_t bcd[5];
    hzToBcd(hz, bcd);
    uint8_t frame[11] = {
      0xFE, 0xFE, civAddr_, myAddr_, 0x05,
      bcd[0], bcd[1], bcd[2], bcd[3], bcd[4], 0xFD
    };
    return icom705::sendCiv(frame, sizeof(frame));
  }

  // FT8Tab5 (02/12/2026): ri-asserisce il modo dati USB-D (CI-V 0x1A 0x06,
  // p1=0x01=DATA ON, p2=fil) PRIMA di ogni PTT, senza toccare il modo base
  // (si evita il comando 0x06 "set mode", che forzerebbe il 705 a passare
  // per USB semplice - visibile sull'icona e, soprattutto, in USB semplice
  // il modulatore usa il MICROFONO e ignora l'audio di rete). E' un no-op
  // se la radio e' gia' USB-D sullo stesso filtro.
  //
  // Aggiunto dopo aver trovato in hamrec/cp705 (progetto analogo, stesso
  // 705 via WiFi per FT8) un bug reale gia' risolto li': se il 705 "deriva"
  // verso USB semplice (es. toccato a mano, o dopo un riavvio), il PTT via
  // CI-V tiene comunque acceso il TX ma il microfono resta la sorgente audio
  // - il nostro ponte di rete/UDP viene ignorato, l'S-meter non si muove e
  // non esce RF. Senza hardware qui non e' mai stato riprodotto, ma la
  // causa (stessa radio, stesso percorso dati via rete) e' identica, quindi
  // si applica la stessa prevenzione prima di ogni singola trasmissione.
  bool setDataModeOn(uint8_t fil = 0x01) {
    if (!icom705::ready()) return false;
    uint8_t frame[9] = {
      0xFE, 0xFE, civAddr_, myAddr_, 0x1A, 0x06, 0x01, fil, 0xFD
    };
    return icom705::sendCiv(frame, sizeof(frame));
  }

  // 02/12/2026: wrapper sull'interfaccia comune RadioLink (vedi radio_link.h)
  // per il selettore di frequenza del pannello FT8 - stesso comando CI-V di
  // setDataModeOn() sopra, nome diverso solo perche' quello e' chiamato
  // internamente prima di ogni PTT e questo da fuori (FT8Panel), via
  // puntatore RadioLink* generico.
  bool setDataModeUsb() override { return setDataModeOn(); }

  // FT8Tab5 (01/12/2026): PTT remoto via CI-V, comando 0x1C sotto-comando
  // 0x00 ("Transceiver status"), dato 0x00=RX/0x01=TX - stesso comando che
  // userebbe WSJT-X via CAT sul 705, cosi' niente VOX e niente bisogno di
  // linee DTR/RTS (il commento in radio_icom705.h, riga ~907, dice gia'
  // "meglio non toccarle"). *** DA VERIFICARE sul 705 vero: il comando
  // 0x1C 00 e' documentato nel manuale di riferimento CI-V per l'intera
  // gamma Icom, incluso il 705, ma qui non e' mai stato provato in TX -
  // tutto cio' che esisteva prima in OLR Suite Tab5/Cardputer era solo
  // ricezione (CAT di sola lettura, CW Assist, Log, Cluster). Verificare
  // anche che "USB SEND"/"USB (B) Function" sul 705 non debbano essere
  // settate in un modo particolare quando il PTT arriva da CI-V e non da
  // VOX (vedi note nel manuale IC-705, SET > Connectors). ***
  bool setPtt(bool tx) override {
    if (!icom705::ready()) return false;
    if (tx) setDataModeOn();  // vedi commento sopra: prima del TX, non dopo
    uint8_t frame[8] = {
      0xFE, 0xFE, civAddr_, myAddr_, 0x1C, 0x00,
      (uint8_t) (tx ? 0x01 : 0x00), 0xFD
    };
    return icom705::sendCiv(frame, sizeof(frame));
  }

  // Richiede alla radio la frequenza attuale (comando CI-V 0x03); la
  // risposta arriva nel prossimo update() e aggiorna frequencyHz().
  bool requestFrequency() {
    if (!icom705::ready()) return false;
    uint8_t frame[6] = {0xFE, 0xFE, civAddr_, myAddr_, 0x03, 0xFD};
    return icom705::sendCiv(frame, sizeof(frame));
  }

  // v2.1x: richiede alla radio il modo attuale (comando CI-V 0x04); la
  // risposta arriva nel prossimo update() e aggiorna modeName(). Chiamata
  // subito alla connessione (vedi update()); non serve altrove perche' da
  // li' in poi il 705 avvisa da solo (CI-V Transceive, comando 0x01) ad ogni
  // cambio modo fatto a mano sulla radio.
  bool requestMode() {
    if (!icom705::ready()) return false;
    uint8_t frame[6] = {0xFE, 0xFE, civAddr_, myAddr_, 0x04, 0xFD};
    return icom705::sendCiv(frame, sizeof(frame));
  }

  // v2.1x: codice modo CI-V (usato sia nelle risposte 0x04 sia nei broadcast
  // 0x01) -> nome mostrato nel Log. 0x02=AM e 0x07=CW-R dedotti dalla
  // documentazione CI-V Icom (stessa numerazione di tutta la serie IC-7xxx/
  // IC-705); stringa vuota per un codice non riconosciuto (RTTY/altri modi
  // dati non tra le 5 scelte richieste dall'utente per il Log restano quindi
  // "non letti", il selettore manuale resta comunque disponibile).
  static const char *civModeToName(uint8_t m) {
    switch (m) {
      case 0x00: return "LSB";
      case 0x01: return "USB";
      case 0x02: return "AM";
      case 0x03: return "CW";
      case 0x05: return "FM";
      default: return "";
    }
  }

  // ---- Comandi aggiunti in v0.70 per il tracking Doppler dei satelliti
  // (sat_doppler.h): split RX/TX su due VFO separati, scambio A/B (serve
  // solo per impostare i toni sul VFO non selezionato - il 705 non ha un
  // sotto-comando apposito per quello), toni subaudio. setFrequencyHz()
  // sopra resta per l'uso "semplice" (Cluster: "Vai in QRG", un solo VFO).

  // Scrive la frequenza sul VFO selezionato (selected=true, in ricezione)
  // o sull'altro (selected=false, in trasmissione se lo split e' acceso),
  // SENZA cambiare quale VFO e' "in ascolto" - comando CI-V 0x25.
  bool setFrequencyHzVfo(bool selected, double hz) {
    if (!icom705::ready()) return false;
    uint8_t bcd[5]; hzToBcd(hz, bcd);
    uint8_t frame[12] = {
      0xFE, 0xFE, civAddr_, myAddr_, 0x25, (uint8_t)(selected ? 0x00 : 0x01),
      bcd[0], bcd[1], bcd[2], bcd[3], bcd[4], 0xFD
    };
    return icom705::sendCiv(frame, sizeof(frame));
  }
  // mode/data/fil come nei comandi CI-V 0x01/0x26 del 705 (es. mode 0x05 =
  // FM, 0x03 = CW, 0x00 = LSB, 0x01 = USB; data=0 normale; fil=1..3).
  bool setModeVfo(bool selected, uint8_t mode, uint8_t data, uint8_t fil) {
    if (!icom705::ready()) return false;
    uint8_t frame[10] = {0xFE, 0xFE, civAddr_, myAddr_, 0x26,
                          (uint8_t)(selected ? 0x00 : 0x01), mode, data, fil, 0xFD};
    return icom705::sendCiv(frame, sizeof(frame));
  }
  // v: 0x00 simplex, 0x01 split acceso, 0x10 "niente DUP-/DUP+" (comando
  // CI-V 0x0F) - stessa sequenza della Cardputer per spegnere il
  // repeater-shift prima di impostare lo split per il satellite.
  bool setSplitMode(uint8_t v) {
    if (!icom705::ready()) return false;
    uint8_t frame[7] = {0xFE, 0xFE, civAddr_, myAddr_, 0x0F, v, 0xFD};
    return icom705::sendCiv(frame, sizeof(frame));
  }
  // Scambia VFO A/B (CI-V 0x07 0xB0).
  bool swapVfoAB() {
    if (!icom705::ready()) return false;
    uint8_t frame[7] = {0xFE, 0xFE, civAddr_, myAddr_, 0x07, 0xB0, 0xFD};
    return icom705::sendCiv(frame, sizeof(frame));
  }
  // Tono subaudio (repeater tone, tsql=false) o tone squelch (tsql=true)
  // acceso/spento - CI-V 0x16, sotto-comando 0x42/0x43.
  bool setToneOnOff(bool tsql, bool on) {
    if (!icom705::ready()) return false;
    uint8_t frame[8] = {0xFE, 0xFE, civAddr_, myAddr_, 0x16,
                         (uint8_t)(tsql ? 0x43 : 0x42), (uint8_t)(on ? 1 : 0), 0xFD};
    return icom705::sendCiv(frame, sizeof(frame));
  }
  // Frequenza del tono, in decimi di Hz (670 = 67.0 Hz) - CI-V 0x1B.
  bool setToneFreq(bool tsql, uint16_t toneDeciHz) {
    if (!icom705::ready()) return false;
    uint8_t bcd[2]; toneToBcd(toneDeciHz, bcd);
    uint8_t frame[9] = {0xFE, 0xFE, civAddr_, myAddr_, 0x1B,
                         (uint8_t)(tsql ? 0x01 : 0x00), bcd[0], bcd[1], 0xFD};
    return icom705::sendCiv(frame, sizeof(frame));
  }

  // ---- Scope/waterfall (CI-V 27 xx), novita' v1.06 - vedi radio_icom705.h
  // (blocco "SCOPE / WATERFALL" in handleScopeFrame()) per il parsing, le
  // fonti citate (CI-V Reference Guide IC-705) e i limiti/ipotesi non
  // confermati (*** DA VERIFICARE ***). setScopeOn() accende SIA lo scope
  // (27 10) SIA l'uscita dati (27 11): senza entrambi la radio non manda
  // "27 00" per niente, secondo il manuale.
  bool setScopeOn(bool on) {
    if (!icom705::ready()) return false;
    uint8_t f1[8] = {0xFE, 0xFE, civAddr_, myAddr_, 0x27, 0x10, (uint8_t)(on ? 1 : 0), 0xFD};
    bool ok1 = icom705::sendCiv(f1, sizeof(f1));
    uint8_t f2[8] = {0xFE, 0xFE, civAddr_, myAddr_, 0x27, 0x11, (uint8_t)(on ? 1 : 0), 0xFD};
    bool ok2 = icom705::sendCiv(f2, sizeof(f2));
    return ok1 && ok2;
  }
  // Numero di sequenza: cambia ad ogni sweep completo ricevuto, per capire
  // se c'e' qualcosa di nuovo da ridisegnare senza doverlo controllare byte
  // per byte.
  uint32_t scopeSeq() const { return icom705::scopeSeq(); }
  // Copia i byte della forma d'onda correnti in out (fino a maxLen); torna
  // quanti byte ha effettivamente copiato.
  int scopeData(uint8_t *out, int maxLen) const { return icom705::scopeData(out, maxLen); }
  uint8_t scopeMode() const { return icom705::scopeMode(); }           // 0 Center/1 Fixed/2 Scroll-C/3 Scroll-F
  double scopeCenterOrLoHz() const { return icom705::scopeF1Hz(); }   // Center: centro; altrimenti: bordo inf.
  double scopeSpanOrHiHz() const { return icom705::scopeF2Hz(); }     // Center: span;   altrimenti: bordo sup.
  bool scopeOutOfRange() const { return icom705::scopeOutOfRange(); }

  // ---- Usati solo da icomsnap:: (v1.16) per costruire comandi CI-V
  // generici (letture 0x25/0x26/0x0F/0x16 sui due VFO) e per leggere i
  // frame dalla coda di fan-out invece che da icom705::recvCiv() (che
  // resta di uso esclusivo di update(), sopra).
  bool sendRawCiv(uint8_t cmd, const uint8_t *data, int n) {
    if (!icom705::ready()) return false;
    uint8_t frame[6 + 16];
    int i = 0;
    frame[i++] = 0xFE; frame[i++] = 0xFE; frame[i++] = civAddr_; frame[i++] = myAddr_;
    frame[i++] = cmd;
    for (int k = 0; k < n; k++) frame[i++] = data[k];
    frame[i++] = 0xFD;
    return icom705::sendCiv(frame, i);
  }
  bool nextFrame(uint8_t *out, uint8_t &len) {
    if (frameRingH_ == frameRingT_) return false;
    const RawFrame &rf = frameRing_[frameRingT_];
    len = rf.len;
    memcpy(out, rf.data, rf.len);
    frameRingT_ = (frameRingT_ + 1) % kFrameRingN_;
    return true;
  }

private:
  icom705::Config cfg_ = {};
  uint8_t civAddr_, myAddr_;
  bool gotAnyFrame_ = false;
  double freqHz_ = 0;
  String modeName_;   // v2.1x: vedi modeName()/civModeToName()

  // ---- Stato connessione/disconnessione differita e coda fan-out, v1.16.
  bool wasConnected_ = false;
  bool pendingDisconnect_ = false;
  unsigned long disconnectReqMs_ = 0;

  static const int kFrameRingN_ = 16;
  struct RawFrame { uint8_t len; uint8_t data[icom705::CIV_MAX]; };
  RawFrame frameRing_[kFrameRingN_] = {};
  int frameRingH_ = 0, frameRingT_ = 0;

  void pushFrame(const uint8_t *f, uint8_t len) {
    if (len > icom705::CIV_MAX) len = icom705::CIV_MAX;
    RawFrame &rf = frameRing_[frameRingH_];
    rf.len = len;
    memcpy(rf.data, f, len);
    int nh = (frameRingH_ + 1) % kFrameRingN_;
    if (nh == frameRingT_) frameRingT_ = (frameRingT_ + 1) % kFrameRingN_; // overflow: scarta il piu' vecchio
    frameRingH_ = nh;
  }

  static void hzToBcd(double hz, uint8_t *bcd) {
    uint32_t v = (uint32_t) (hz + 0.5);
    for (int i = 0; i < 5; i++) {
      bcd[i] = (uint8_t) (((v % 100) / 10) << 4 | (v % 10));
      v /= 100;
    }
  }

  static double bcdToHz(const uint8_t *bcd) {
    uint32_t v = 0, mul = 1;
    for (int i = 0; i < 5; i++) {
      uint32_t d = (uint32_t) ((bcd[i] >> 4) * 10 + (bcd[i] & 0x0F));
      v += d * mul;
      mul *= 100;
    }
    return (double) v;
  }

  // 4 cifre BCD su 2 byte, cifra piu' significativa nel nibble alto del
  // primo byte (es. 670 decimi di Hz = 67.0 Hz -> 0x06, 0x70).
  static void toneToBcd(uint16_t deciHz, uint8_t *bcd) {
    uint32_t v = deciHz;
    bcd[0] = (uint8_t)(((v / 1000) % 10) << 4 | ((v / 100) % 10));
    bcd[1] = (uint8_t)(((v / 10) % 10) << 4 | (v % 10));
  }
};

// =======================================================================
//  icomsnap:: - implementazione completa (v1.16).
//
//  Fotografia (alla connessione): una sequenza di LETTURE CI-V (0x25/0x26
//  sui due VFO, 0x0F split, 0x16/0x1B toni), una alla volta, con timeout e
//  3 tentativi ciascuna; se un campo non risponde si lascia il default e
//  si va avanti (fotografia "best effort" ma sempre completa in tempo
//  limitato, mai bloccante). A fine sequenza si salva su SD
//  (/705SAT/radio_restore.txt, stesso formato chiave=valore della
//  Cardputer) e si segna "dirty" (da ripristinare).
//
//  Ripristino (alla disconnessione): una sequenza di SCRITTURE CI-V,
//  fire-and-forget con un piccolo intervallo tra l'una e l'altra (lo
//  stesso stile "a comandi diretti" usato ovunque nel progetto, es.
//  satdop::engageStart() in sat_doppler.h) - niente conferma letta: il
//  timeout di sicurezza di 4s in Icom705Link::update() copre il caso in
//  cui la radio non risponda piu'. A fine sequenza si segna "not dirty".
//
//  Se la radio si disconnette/crasha A META' di una fotografia, i dati
//  parziali si scartano (si resta "not dirty": niente da ripristinare,
//  la vecchia fotografia su SD - se c'era - resta quella valida). Se
//  invece si crasha dopo una fotografia completa ma PRIMA del ripristino,
//  la prossima connessione (onConnected(), vedi sotto) trova la
//  fotografia ancora "dirty" su SD e NON ne fa una nuova: quella vecchia
//  e' ancora il punto di origine giusto, e la disconnessione successiva
//  la ripristinera' normalmente.
// =======================================================================
namespace icomsnap {

#define ICOMSNAP_RESTORE_FILE "/705SAT/radio_restore.txt"

struct RadioSnap {
  bool valid = false;   // fotografia completata almeno una volta
  bool dirty = false;   // non ancora ripristinata (persiste su SD)
  double freqSel = 0, freqOth = 0;
  uint8_t modeSel = 0, dataSel = 0, filSel = 0;
  uint8_t modeOth = 0, dataOth = 0, filOth = 0;
  uint8_t split = 0;
  bool toneOn = false, tsqlOn = false;
  uint16_t toneFreq = 0, tsqlFreq = 0;
};
inline RadioSnap &snap() { static RadioSnap v; return v; }
inline bool &loadedOnce() { static bool v = false; return v; }

enum State : uint8_t { ST_NONE = 0, ST_SNAPSHOT = 1, ST_RESTORE = 2 };
inline uint8_t &state() { static uint8_t v = ST_NONE; return v; }
inline uint8_t &step() { static uint8_t v = 0; return v; }
inline unsigned long &stepMs() { static unsigned long v = 0; return v; }
inline uint8_t &retries() { static uint8_t v = 0; return v; }

static const unsigned long kReadTimeoutMs = 300;
static const uint8_t kMaxRetries = 3;
static const unsigned long kWriteStepMs = 80;

// ---- BCD, copie locali minime (i metodi equivalenti di Icom705Link sono
// privati) - stessa convenzione a 5 byte/frequenza, 2 byte/tono usata nel
// resto del file.
inline double bcdToHzL(const uint8_t *b) {
  uint32_t v = 0, mul = 1;
  for (int i = 0; i < 5; i++) { v += (uint32_t)((b[i] >> 4) * 10 + (b[i] & 0x0F)) * mul; mul *= 100; }
  return (double) v;
}
inline uint16_t toneBcdToDeciHzL(const uint8_t *b) {
  return (uint16_t)(((b[0] >> 4) * 1000) + ((b[0] & 0x0F) * 100) + ((b[1] >> 4) * 10) + (b[1] & 0x0F));
}

// ---- Passi della fotografia: ogni passo manda UNA richiesta di lettura
// e aspetta la risposta giusta (o il timeout) prima di passare al prossimo.
enum SnapStep : uint8_t {
  SS_SPLIT = 0, SS_FREQ_SEL, SS_FREQ_OTH, SS_MODE_SEL, SS_MODE_OTH,
  SS_TONE_ON, SS_TSQL_ON, SS_TONE_FREQ, SS_TSQL_FREQ, SS_DONE
};

inline void sendSnapRequest(Icom705Link &radio, uint8_t s) {
  switch (s) {
    case SS_SPLIT:     radio.sendRawCiv(0x0F, nullptr, 0); break;
    case SS_FREQ_SEL:  { uint8_t d = 0x00; radio.sendRawCiv(0x25, &d, 1); break; }
    case SS_FREQ_OTH:  { uint8_t d = 0x01; radio.sendRawCiv(0x25, &d, 1); break; }
    case SS_MODE_SEL:  { uint8_t d = 0x00; radio.sendRawCiv(0x26, &d, 1); break; }
    case SS_MODE_OTH:  { uint8_t d = 0x01; radio.sendRawCiv(0x26, &d, 1); break; }
    case SS_TONE_ON:   { uint8_t d = 0x42; radio.sendRawCiv(0x16, &d, 1); break; }
    case SS_TSQL_ON:   { uint8_t d = 0x43; radio.sendRawCiv(0x16, &d, 1); break; }
    case SS_TONE_FREQ: { uint8_t d = 0x00; radio.sendRawCiv(0x1B, &d, 1); break; }
    case SS_TSQL_FREQ: { uint8_t d = 0x01; radio.sendRawCiv(0x1B, &d, 1); break; }
    default: break;
  }
}

// Controlla se f e' la risposta al passo s; se si', salva il valore in
// snapTmp e torna true.
inline bool matchSnapReply(RadioSnap &tmp, uint8_t s, const uint8_t *f, uint8_t len) {
  switch (s) {
    case SS_SPLIT:     if (len >= 7 && f[4] == 0x0F) { tmp.split = f[5]; return true; } break;
    case SS_FREQ_SEL:  if (len >= 11 && f[4] == 0x25 && f[5] == 0x00) { tmp.freqSel = bcdToHzL(&f[6]); return true; } break;
    case SS_FREQ_OTH:  if (len >= 11 && f[4] == 0x25 && f[5] == 0x01) { tmp.freqOth = bcdToHzL(&f[6]); return true; } break;
    case SS_MODE_SEL:  if (len >= 10 && f[4] == 0x26 && f[5] == 0x00) { tmp.modeSel = f[6]; tmp.dataSel = f[7]; tmp.filSel = f[8]; return true; } break;
    case SS_MODE_OTH:  if (len >= 10 && f[4] == 0x26 && f[5] == 0x01) { tmp.modeOth = f[6]; tmp.dataOth = f[7]; tmp.filOth = f[8]; return true; } break;
    case SS_TONE_ON:   if (len >= 8 && f[4] == 0x16 && f[5] == 0x42) { tmp.toneOn = f[6] != 0; return true; } break;
    case SS_TSQL_ON:   if (len >= 8 && f[4] == 0x16 && f[5] == 0x43) { tmp.tsqlOn = f[6] != 0; return true; } break;
    case SS_TONE_FREQ: if (len >= 9 && f[4] == 0x1B && f[5] == 0x00) { tmp.toneFreq = toneBcdToDeciHzL(&f[6]); return true; } break;
    case SS_TSQL_FREQ: if (len >= 9 && f[4] == 0x1B && f[5] == 0x01) { tmp.tsqlFreq = toneBcdToDeciHzL(&f[6]); return true; } break;
    default: break;
  }
  return false;
}

// ---- Passi del ripristino: scritture fire-and-forget, un passo ogni
// kWriteStepMs. Vedi commento in testa al namespace per la logica dei
// toni (swap A/B necessario perche' setToneOnOff/setToneFreq non hanno
// un sotto-comando "selected/other" come invece hanno freq/mode).
enum RestoreStep : uint8_t {
  RS_SPLIT_CLEAR = 0, RS_SPLIT_OFF, RS_MODE_SEL, RS_FREQ_SEL, RS_MODE_OTH, RS_FREQ_OTH,
  RS_TONE_SEL1, RS_TONEFREQ_SEL, RS_TSQL_SEL, RS_TSQLFREQ_SEL,
  RS_SWAP1,
  RS_TONE_OTH, RS_TONEFREQ_OTH, RS_TSQL_OTH, RS_TSQLFREQ_OTH,
  RS_SWAP2, RS_SPLIT_RESTORE, RS_DONE
};

inline void sendRestoreStep(Icom705Link &radio, uint8_t s, const RadioSnap &sn) {
  switch (s) {
    case RS_SPLIT_CLEAR:   radio.setSplitMode(0x10); break;
    case RS_SPLIT_OFF:     radio.setSplitMode(0x00); break;
    case RS_MODE_SEL:      radio.setModeVfo(true, sn.modeSel, sn.dataSel, sn.filSel); break;
    case RS_FREQ_SEL:      radio.setFrequencyHzVfo(true, sn.freqSel); break;
    case RS_MODE_OTH:      radio.setModeVfo(false, sn.modeOth, sn.dataOth, sn.filOth); break;
    case RS_FREQ_OTH:      radio.setFrequencyHzVfo(false, sn.freqOth); break;
    case RS_TONE_SEL1:     radio.setToneOnOff(false, sn.toneOn); break;
    case RS_TONEFREQ_SEL:  radio.setToneFreq(false, sn.toneFreq); break;
    case RS_TSQL_SEL:      radio.setToneOnOff(true, sn.tsqlOn); break;
    case RS_TSQLFREQ_SEL:  radio.setToneFreq(true, sn.tsqlFreq); break;
    case RS_SWAP1:          radio.swapVfoAB(); break;
    case RS_TONE_OTH:       radio.setToneOnOff(false, sn.toneOn); break;
    case RS_TONEFREQ_OTH:   radio.setToneFreq(false, sn.toneFreq); break;
    case RS_TSQL_OTH:       radio.setToneOnOff(true, sn.tsqlOn); break;
    case RS_TSQLFREQ_OTH:   radio.setToneFreq(true, sn.tsqlFreq); break;
    case RS_SWAP2:          radio.swapVfoAB(); break;
    case RS_SPLIT_RESTORE:  radio.setSplitMode(sn.split); break;
    default: break;
  }
}

// ---- Persistenza SD (stesso formato chiave=valore della Cardputer).
inline void saveSnap() {
  const RadioSnap &s = snap();
  File f = SD.open(ICOMSNAP_RESTORE_FILE, FILE_WRITE);
  if (!f) { SD.mkdir("/705SAT"); f = SD.open(ICOMSNAP_RESTORE_FILE, FILE_WRITE); }
  if (!f) return;
  f.printf("dirty=%d\n", s.dirty ? 1 : 0);
  f.printf("freqSel=%.0f\nfreqOth=%.0f\n", s.freqSel, s.freqOth);
  f.printf("modeSel=%u\ndataSel=%u\nfilSel=%u\n", s.modeSel, s.dataSel, s.filSel);
  f.printf("modeOth=%u\ndataOth=%u\nfilOth=%u\n", s.modeOth, s.dataOth, s.filOth);
  f.printf("split=%u\n", s.split);
  f.printf("toneOn=%d\ntsqlOn=%d\n", s.toneOn ? 1 : 0, s.tsqlOn ? 1 : 0);
  f.printf("toneFreq=%u\ntsqlFreq=%u\n", s.toneFreq, s.tsqlFreq);
  f.close();
}
inline void loadSnap() {
  RadioSnap &s = snap();
  File f = SD.open(ICOMSNAP_RESTORE_FILE, FILE_READ);
  if (!f) return;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    int eq = line.indexOf('=');
    if (eq < 0) continue;
    String k = line.substring(0, eq), v = line.substring(eq + 1);
    if (k == "dirty") s.dirty = v.toInt() != 0;
    else if (k == "freqSel") s.freqSel = v.toDouble();
    else if (k == "freqOth") s.freqOth = v.toDouble();
    else if (k == "modeSel") s.modeSel = (uint8_t) v.toInt();
    else if (k == "dataSel") s.dataSel = (uint8_t) v.toInt();
    else if (k == "filSel") s.filSel = (uint8_t) v.toInt();
    else if (k == "modeOth") s.modeOth = (uint8_t) v.toInt();
    else if (k == "dataOth") s.dataOth = (uint8_t) v.toInt();
    else if (k == "filOth") s.filOth = (uint8_t) v.toInt();
    else if (k == "split") s.split = (uint8_t) v.toInt();
    else if (k == "toneOn") s.toneOn = v.toInt() != 0;
    else if (k == "tsqlOn") s.tsqlOn = v.toInt() != 0;
    else if (k == "toneFreq") s.toneFreq = (uint16_t) v.toInt();
    else if (k == "tsqlFreq") s.tsqlFreq = (uint16_t) v.toInt();
  }
  f.close();
  s.valid = true;
}

inline RadioSnap &snapTmp() { static RadioSnap v; return v; }

inline void snapStart(Icom705Link &radio) {
  state() = ST_SNAPSHOT;
  step() = SS_SPLIT;
  retries() = 0;
  snapTmp() = RadioSnap();
  sendSnapRequest(radio, step());
  stepMs() = millis();
}

inline void restoreStart(Icom705Link &radio) {
  state() = ST_RESTORE;
  step() = RS_SPLIT_CLEAR;
  sendRestoreStep(radio, step(), snap());
  stepMs() = millis();
}

inline void pumpSnapshot(Icom705Link &radio) {
  if (!radio.isConnected()) { state() = ST_NONE; return; } // radio persa: scarta la fotografia parziale
  uint8_t f[icom705::CIV_MAX], len;
  while (radio.nextFrame(f, len)) {
    if (matchSnapReply(snapTmp(), step(), f, len)) {
      step()++;
      retries() = 0;
      if (step() >= SS_DONE) {
        snap() = snapTmp();
        snap().valid = true;
        snap().dirty = true;
        saveSnap();
        state() = ST_NONE;
        return;
      }
      sendSnapRequest(radio, step());
      stepMs() = millis();
      break; // riparte dal prossimo giro di pump() con lo stato aggiornato
    }
  }
  if (state() == ST_SNAPSHOT && millis() - stepMs() > kReadTimeoutMs) {
    retries()++;
    if (retries() >= kMaxRetries) {
      // campo non risponde: si lascia il default e si va avanti comunque
      step()++;
      retries() = 0;
      if (step() >= SS_DONE) {
        snap() = snapTmp();
        snap().valid = true;
        snap().dirty = true;
        saveSnap();
        state() = ST_NONE;
        return;
      }
    }
    sendSnapRequest(radio, step());
    stepMs() = millis();
  }
}

inline void pumpRestore(Icom705Link &radio) {
  if (millis() - stepMs() < kWriteStepMs) return;
  step()++;
  if (step() >= RS_DONE) {
    snap().dirty = false;
    saveSnap();
    state() = ST_NONE;
    return;
  }
  sendRestoreStep(radio, step(), snap());
  stepMs() = millis();
}

// ---- API pubblica (dichiarata prima della classe Icom705Link).
inline void onConnected(Icom705Link &radio) {
  if (!loadedOnce()) { loadSnap(); loadedOnce() = true; }
  if (snap().dirty) return; // vecchia fotografia non ancora ripristinata: e' ancora lei il punto di origine
  snapStart(radio);
}

inline bool requestRestore(Icom705Link &radio) {
  if (state() == ST_SNAPSHOT) state() = ST_NONE; // fotografia in corso, interrotta: dati parziali scartati
  if (!snap().valid || !snap().dirty) return false;
  restoreStart(radio);
  return true;
}

inline void pump(Icom705Link &radio) {
  if (state() == ST_SNAPSHOT) pumpSnapshot(radio);
  else if (state() == ST_RESTORE) pumpRestore(radio);
}

inline bool idle() { return state() == ST_NONE; }
inline bool restoring() { return state() == ST_RESTORE; }

} // namespace icomsnap
