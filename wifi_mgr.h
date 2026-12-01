// wifi_mgr.h - stesso schema di dati della OLR Suite Cardputer (piu' reti
// note, connessione automatica a quella piu' forte tra le visibili,
// fallback alle altre se la migliore non risponde) ma riscritto in modo
// NON bloccante per il Tab5 (novità v0.82): la Cardputer ritenta da molti
// punti del codice con una macchina a stati pensata per il suo loop()
// cooperativo (BG_IDLE/BG_SCAN/BG_CONN/BG_NTP/BG_FETCH, intrecciata con
// NTP e lo spot-fetch del Cluster); qui la stessa garanzia - tutte le reti
// note vengono provate, non solo la migliore, e il tentativo si ripete da
// solo quando serve - e' ottenuta con una macchina a stati minima
// (IDLE/SCANNING/CONNECTING), senza l'intreccio NTP/spot specifico della
// Cardputer (il Tab5 ha gia' la sua sincronizzazione NTP separata in
// OLR_Suite_Tab5.ino).
//
// Sul Tab5 il WiFi passa dal modulo ESP32-C6 (via ESP-Hosted): la API lato
// sketch resta la stessa (WiFi.h), solo un po' piu' di latenza nella
// scansione rispetto a un ESP32-S3 con radio integrata.
#pragma once
#include "config.h"

namespace WifiMgr {
  // radioBusy: true se la radio sta usando il WiFi per conto proprio
  // (modo AP del 705 - vedi Icom705Link::usesOwnWifiNetwork() in
  // radio_icom705_link.h). Va calcolato dal chiamante (nello stesso file
  // dove vive l'oggetto radioLink, es. OLR_Suite_Tab5.ino) e non qui:
  // lo stato della radio e' in variabili "static" di radio_icom705.h, non
  // "inline" - un .cpp separato come wifi_mgr.cpp ne vedrebbe una copia
  // indipendente e sempre falsa, non quella vera aggiornata dal .ino.

  // Tentativo BLOCCANTE (solo per il boot in setup()): prova tutti i
  // candidati noti e visibili, in ordine di segnale, non solo il migliore
  // - ciascuno con il suo timeout - finche' uno funziona o si esauriscono.
  bool connectBestKnown(const OlrConfig &cfg, bool radioBusy, uint32_t perCandidateTimeoutMs = 6000);

  // Chiede una riconnessione in BACKGROUND (non bloccante): se gia'
  // connesso, se un tentativo e' gia' in corso, o se il WiFi e' impegnato
  // altrove (radioBusy, o ESP-NOW di Loop/Rotore/Satelliti a schermo) non
  // fa nulla. Da chiamare da chi ha bisogno del WiFi e lo trova staccato
  // (apertura Cluster, pannello Radio in modo "Rete di casa") o
  // periodicamente da loop() in OLR_Suite_Tab5.ino.
  void requestReconnect(const OlrConfig &cfg, bool radioBusy);

  // Da chiamare ad ogni giro di loop(): avanza, senza bloccare, lo stato
  // di scansione/connessione avviato da requestReconnect(). Se non c'e'
  // nessun tentativo in corso non fa nulla (costo trascurabile).
  void poll(const OlrConfig &cfg, bool radioBusy);

  bool isConnected();
  bool isBusy();     // scansione o connessione in corso (requestReconnect)
  String currentSsid();
  int8_t currentRssi();
}
