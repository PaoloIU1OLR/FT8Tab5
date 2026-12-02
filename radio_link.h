// radio_link.h - interfaccia comune per il collegamento con la radio
// (IC-705, CI-V), indipendente dal trasporto: WiFi (protocollo di rete
// Icom, porte 50001/50002/50003) o USB (CI-V diretto via porta seriale
// CDC "IC-705 Serial Port A (CI-V)", come documentato nel manuale IC-705).
//
// I moduli (Cluster, Log, Satelliti/Rotore...) parlano SOLO con questa
// interfaccia, mai con l'implementazione concreta: cosi' "manda questa
// frequenza alla radio" funziona allo stesso modo sia che il 705 sia
// collegato via WiFi sia via USB, e il modulo non deve saperlo.
//
// FT8Tab5 (fork di OLR Suite Tab5, 01/12/2026): copia di questo file con
// UNA sola aggiunta, setPtt() qui sotto - serve per tenere premuto il PTT
// durante la trasmissione di un periodo FT8 (~12,6 s), cosa che nessun
// pannello di OLR Suite Tab5 aveva ancora bisogno di fare (e' tutto in
// ricezione: Log, Cluster, CW Assist, Satelliti). Tutto il resto
// dell'interfaccia e' invariato, per poter ricopiare aggiornamenti futuri
// di OLR Suite Tab5 senza conflitti.
#pragma once
#include <Arduino.h>

class RadioLink {
public:
  virtual ~RadioLink() {}

  // Da chiamare una volta (apre socket/porta). Ritorna false se il
  // trasporto non e' disponibile (es. nessun host configurato).
  virtual bool begin() = 0;

  // Da chiamare nel loop(): non deve bloccare per più di qualche ms.
  virtual void update() = 0;

  virtual bool isConnected() const = 0;

  // true se questo trasporto sta usando il WiFi per conto proprio (es.
  // modo AP del 705: la rete e' la radio stessa, non quella di casa) -
  // usato da WifiMgr (v0.82) per non interferirci mentre e' attivo.
  // Default false: solo Icom705Link in modo AP lo mette a true.
  virtual bool usesOwnWifiNetwork() const { return false; }

  // true se c'e' stato un vero scambio dati (TX/RX) di recente - per
  // l'iconina "scambio dati" della barra di stato (v0.83). Default false.
  virtual bool recentActivity() const { return false; }

  // Codice dell'ultimo errore di collegamento (0 = nessuno) - per il
  // pallino "CAT" della barra di stato (v1.17): verde se isConnected(),
  // rosso se non connessa ma con un errore recente (lastErrorCode()!=0),
  // grigio altrimenti (inattiva o tentativo in corso). Default 0:
  // Icom705Link/QmxLink lo riempiono davvero (vedi lastError() in
  // ciascuna classe).
  virtual int lastErrorCode() const { return 0; }

  // Frequenza in Hz. setFrequencyHz invia il comando CI-V 0x05.
  virtual bool setFrequencyHz(double hz) = 0;
  virtual double frequencyHz() const = 0;

  virtual const char *transportName() const = 0; // "WiFi" / "USB" / "Nessuno"

  // v2.1x: modo attuale letto dalla radio (es. "USB", "LSB", "CW", "AM",
  // "FM"), richiesto esplicitamente dall'utente per il Log ("se e' collegata
  // una radio il modo deve essere letto da li'"). Stringa vuota = radio non
  // collegata o modo non leggibile con questo collegamento (default qui,
  // comportamento invariato per chi non lo implementa) - solo IC-705 lo
  // implementa per ora via CI-V, vedi radio_icom705_link.h.
  virtual String modeName() const { return ""; }

  // FT8Tab5: chiede alla radio di passare in trasmissione (true) o tornare
  // in ricezione (false). Deve essere non bloccante e richiamabile piu'
  // volte di seguito con lo stesso valore senza effetti collaterali (il
  // sequencer FT8 la chiama a ogni ciclo finche' dura la trasmissione).
  // Ritorna false se il comando non e' disponibile o non e' stato inviato
  // con successo - il chiamante (ft8_engine.h) deve trattarlo come "niente
  // PTT disponibile" e NON generare comunque audio verso la radio, per non
  // rischiare di trasmettere con un PTT esterno dimenticato attivo senza
  // controllo. Default: non supportato (nessuna radio lo forniva prima di
  // FT8Tab5).
  virtual bool setPtt(bool tx) { (void) tx; return false; }

  // FT8Tab5 (02/12/2026): true se l'audio TX per questa radio va mandato via
  // rete (icom705::sendAudioPcm(), vedi ft8_tx_audio.h). Richiesto
  // esplicitamente dall'utente: "se connesso via USB tutto via USB, se
  // connesso via WiFi AP gestito tramite WiFi" - per ora solo Icom705Link in
  // WiFi (AP o Rete) lo mette a true (vedi radio_icom705_link.h). Default
  // false: nessun'altra radio lo supporta via rete.
  virtual bool usesNetworkAudioTx() const { return false; }

  // FT8Tab5 (02/12/2026): true se l'audio TX per questa radio va mandato via
  // USB - l'altra meta' della stessa richiesta dell'utente sopra. Oggi
  // QmxLink (trovata l'interfaccia audio USB, vedi radio_qmx_link.h) e
  // Icom705Link in modo USB (trovata l'interfaccia audio USB del 705, vedi
  // radio_icom705_link.h). Default false.
  virtual bool usesUsbAudioTx() const { return false; }

  // FT8Tab5 (02/12/2026): le quattro funzioni sotto sono il percorso USB
  // generico per l'audio TX - ft8_tx_audio.h le chiama SOLO quando
  // usesUsbAudioTx() sopra e' vero, senza sapere quale radio concreta ha
  // dietro (QMX o 705 via USB usano moduli USB host completamente diversi,
  // qmx.h e radio_icom705.h). Ogni sottoclasse avvolge il proprio modulo:
  // QmxLink -> qmx::setAudioTx()/queueAudioPcm()/audioTxQueuedSamples(),
  // Icom705Link -> icom705::setUsbAudioTx()/sendAudioPcmUsb()/
  // usbAudioTxQueuedSamples(). Default: nessuna di queste fa nulla
  // (usbAudioTxStart() ritorna false), coerente con usesUsbAudioTx()
  // default false - ft8_tx_audio.h non le chiama nemmeno in quel caso, ma
  // il default resta innocuo.
  virtual bool usbAudioTxStart() { return false; }
  virtual int  usbAudioTxPush(const int16_t* /*pcm*/, int /*n*/) { return 0; }
  virtual int  usbAudioTxQueued() const { return 0; }
  virtual void usbAudioTxStop() {}

  // FT8Tab5 (02/12/2026): richiesto dal selettore di frequenza del pannello
  // FT8 - quando si sceglie una frequenza (standard o libera) la radio deve
  // passare in modo dati USB-D, non solo cambiare frequenza (altrimenti su
  // alcune radio/bande il TX uscirebbe in fonia invece che nel modo dati
  // atteso da FT8). Default: non supportato (QmxLink non lo implementa -
  // niente modo dati da impostare via CAT per quella radio, vedi qmx.h).
  virtual bool setDataModeUsb() { return false; }
};
