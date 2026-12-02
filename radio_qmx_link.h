// radio_qmx_link.h - COPIA da OLR Suite Tab5 per il fork FT8Tab5
// (01/12/2026), con una sola aggiunta: setPtt() piu' sotto (CAT TX;/RX;,
// confermato dal manuale CAT QRP Labs ma MAI provato su hardware reale in
// questo progetto - vedi commento sul posto per i dettagli e i limiti
// noti). Tutto il resto e' identico all'originale.
//
// adatta il motore qmx (qmx.h, PORTATO dalla OLR Suite
// Cardputer in v0.90) all'interfaccia comune RadioLink, cosi' Cluster
// ("Vai in QRG") puo' parlare con la QRP Labs QMX o col RedCorner/uSDX+
// esattamente come parla con l'IC-705 (radio_icom705_link.h), senza
// saperlo.
//
// qmx:: e' un modulo "globale" (un solo collegamento alla volta): questa
// classe va istanziata una sola volta in OLR_Suite_Tab5.ino, come
// Icom705Link. radioType in config.h decide quale delle due e' quella
// "attiva" in un dato momento (vedi activeRadioLink() nel .ino) - non
// sono usate insieme.
//
// A differenza dell'IC-705, il protocollo CAT stile Kenwood della QMX non
// ha equivalenti dei comandi CI-V per split RX/TX, VFO selezionato/non
// selezionato o toni subaudio usati dal Doppler dei satelliti
// (sat_doppler.h) - infatti anche sulla Cardputer il Doppler funziona
// solo con radio Icom (comandi CI-V nativi, vedi dopplerStep()/engState
// nell'.ino originale). Qui non viene quindi riprodotto: coi
// pannelli Satelliti/CW Assist con QMX/RedCorner attivi restano semplicemente
// "radio non collegata" per quelle funzioni, mentre Cluster/Log (frequenza
// semplice) funzionano tramite RadioLink come con l'IC-705.
//
// v1.16 (21/11/2026): fotografia/ripristino alla connessione/
// disconnessione, come Icom705Link (vedi icomsnap:: in
// radio_icom705_link.h) ma MOLTO piu' semplice: il CAT stile Kenwood di
// QMX/RedCorner, dietro la stessa interfaccia RadioLink comune, espone
// solo la frequenza (nessun equivalente VFO-pair/modo/filtro/toni/split
// - stessa limitazione gia' notata qui sopra per il Doppler). Si
// fotografa quindi solo la frequenza alla connessione (sincrono,
// qmx::getFreq(), nessuna coda/persistenza SD necessaria: e' un singolo
// valore, gia' pronto non appena la radio e' ready()) e si ripristina
// alla richiesta di disconnessione, prima di chiudere davvero.
//
// v1.26 (21/11/2026): panadapter via I/Q USB (comando CAT "Q9 1;") - vedi
// blocco "I/Q USB" in qmx.h. Indipendente dalla fotografia/ripristino qui
// sopra: nessuna interazione tra le due funzionalità.
#pragma once
#include "radio_link.h"
#include "qmx.h"

class QmxLink : public RadioLink {
public:
  bool begin() override {
    if (qmx::busy()) return true; // già in corso/collegato
    qmx::Config c = {};
    qmx::start(c); // non bloccante: avvia il task USB, join lo stato con isConnected()/busy()
    return true;
  }

  // disconnect() resta per uso interno/emergenza, senza ripristino. I
  // pannelli (Settings) devono chiamare requestDisconnect() - v1.16.
  void disconnect() { qmx::stop(); snapValid_ = false; }

  // Qui il ripristino e' sincrono (una sola setFreq()), quindi non c'e'
  // bisogno di un pump()/stato differito come per l'IC-705: si puo'
  // chiudere la connessione nello stesso momento.
  void requestDisconnect() {
    if (snapValid_ && qmx::ready()) qmx::setFreq(snapFreq_);
    qmx::stop();
    snapValid_ = false;
  }
  bool disconnecting() const { return false; } // mai in attesa: vedi sopra
  bool restoringSnapshot() const { return false; }

  bool busy() const { return qmx::busy(); }
  int lastError() const { return qmx::g_err; }
  int lastErrorCode() const override { return lastError(); } // per il pallino CAT (v1.17)
  const char *stateText() const { return qmx::stateText(qmx::g_state); }
  const char *errorText() const { return qmx::errText(qmx::g_err); }
  const char *transportName() const override { return "USB"; }

  // FT8Tab5 (01/12/2026): PTT via CAT stile Kenwood TS-480 (sottoinsieme
  // implementato dalla QMX - manuale CAT QRP Labs: "Command RX; immediately
  // puts the radio into receive mode. It is equivalent to TQ0;", stesso
  // schema TX;/RX; ereditato dal TS-480/TS-440). Usa qmx::sendCat(), gia'
  // usata da setFreq()/setIqMode() qui sopra. *** DA VERIFICARE sulla QMX
  // vera: funziona SOLO in Digi/CAT mode (non in CW, dove il PTT segue la
  // chiave) - se la QMX e' in un modo diverso da Digi/USB/LSB, TX; potrebbe
  // essere ignorato o comportarsi diversamente; verificare anche se serve
  // prima un comando di selezione del modo. Sul RedCorner/uSDX+ (stesso CAT
  // Kenwood, vedi commento in testa a qmx.h) questo comando NON e' mai
  // stato provato - potrebbe non essere implementato nel loro firmware. ***
  bool setPtt(bool tx) override {
    if (!qmx::ready()) return false;
    qmx::sendCat(tx ? "TX;" : "RX;");
    return true;
  }

  // FT8Tab5 (02/12/2026): audio TX via USB (vedi blocco "Audio USB (TX)" in
  // qmx.h e radio_link.h::usesUsbAudioTx()) - vero solo se l'interfaccia
  // audio USB e' stata trovata su QUESTO dispositivo (il RedCorner/uSDX+ non
  // necessariamente ce l'ha, a differenza della QMX vera - stessa cautela
  // gia' usata per iqAvailable() piu' sotto).
  bool usesUsbAudioTx() const override { return qmx::audioTxAvailable(); }

  // Le quattro funzioni del percorso USB generico (radio_link.h) - qui si
  // limitano ad avvolgere qmx::, stessa API gia' usata da ft8_tx_audio.h
  // prima di questo refactoring (02/12/2026, introdotto per riusare lo
  // stesso percorso anche per il 705 via USB - vedi radio_icom705_link.h).
  bool usbAudioTxStart() override { qmx::setAudioTx(true); return true; }
  int  usbAudioTxPush(const int16_t* pcm, int n) override { return qmx::queueAudioPcm(pcm, n); }
  int  usbAudioTxQueued() const override { return qmx::audioTxQueuedSamples(); }
  void usbAudioTxStop() override { qmx::setAudioTx(false); }

  // Il parsing CAT avviene nel task USB dedicato (qmx.h), non serve
  // svuotare nessuna coda qui - a differenza di Icom705Link::update(),
  // che legge i frame CI-V dalla coda icom705::recvCiv(). Qui si rileva
  // solo la transizione di connessione per la fotografia della frequenza.
  void update() override {
    bool nowConn = qmx::ready();
    if (nowConn && !wasConnected_) {
      wasConnected_ = true;
      snapValid_ = false;
    } else if (!nowConn) {
      wasConnected_ = false;
      snapValid_ = false;
    }
    if (nowConn && !snapValid_) {
      uint32_t f = qmx::getFreq();
      if (f > 0) { snapFreq_ = f; snapValid_ = true; }
    }
  }

  bool isConnected() const override { return qmx::ready(); }

  // Niente WiFi coinvolto: sempre false, a differenza dell'IC-705 in
  // modo AP (vedi Icom705Link::usesOwnWifiNetwork()).
  bool usesOwnWifiNetwork() const override { return false; }
  bool recentActivity() const override { return qmx::recentActivity(); }

  double frequencyHz() const override { return (double) qmx::getFreq(); }

  bool setFrequencyHz(double hz) override {
    if (!qmx::ready()) return false;
    qmx::setFreq((uint32_t) (hz + 0.5));
    return true;
  }

  // Panadapter I/Q (novità v1.26) - vedi blocco "I/Q USB" in qmx.h per il
  // motore (comando CAT "Q9 1;" + streaming isocrono UAC + FFT nostra, dato
  // che la QMX - a differenza del 705 - non calcola lo spettro da sola).
  // Indipendente dalla fotografia/ripristino v1.16 qui sopra: setIqMode()
  // non tocca frequenza/snapshot, solo lo streaming I/Q.
  bool setIqMode(bool on) {
    if (!qmx::ready()) return false;
    qmx::setIqMode(on);
    return true;
  }
  bool iqAvailable() const    { return qmx::iqAvailable(); }
  bool iqEnabled() const      { return qmx::iqEnabled(); }
  bool iqConfirmed() const    { return qmx::iqConfirmed(); }
  uint32_t iqSeq() const      { return qmx::iqSeq(); }
  int iqData(uint8_t *out, int maxLen) const { return qmx::iqData(out, maxLen); }
  double iqSampleRateHz() const { return qmx::iqSampleRateHz(); }

private:
  bool wasConnected_ = false;
  bool snapValid_ = false;
  uint32_t snapFreq_ = 0;
};
