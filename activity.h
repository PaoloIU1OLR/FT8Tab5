// activity.h - "c'e' stato un vero scambio dati di recente?" condiviso tra
// ESP-NOW (Loop/Rotore) e Cluster (telnet), per l'iconina a freccette della
// barra di stato (v0.83). Tutto "inline": a differenza di radio_icom705.h
// (variabili "static", una copia per ogni file .cpp che lo includa), qui lo
// stato e' davvero condiviso tra tutte le unita' di compilazione che
// includono questo header - vedi la nota sul perche' in wifi_mgr.h/config.h.
#pragma once
#include <Arduino.h>

namespace netActivity {
  inline unsigned long &espnowMs() { static unsigned long v = 0; return v; }
  inline unsigned long &clusterMs() { static unsigned long v = 0; return v; }

  inline void markEspNow()  { espnowMs() = millis(); }
  inline void markCluster() { clusterMs() = millis(); }

  // Vero se ESP-NOW (Loop/Rotore) o Cluster hanno scambiato qualcosa negli
  // ultimi windowMs. Il CI-V della radio ha il suo equivalente in
  // RadioLink::recentActivity() (va combinato da chi disegna la barra,
  // perche' vive nella stessa unita' di compilazione di radioLink).
  inline bool recent(unsigned long windowMs = 600) {
    unsigned long now = millis();
    return (now - espnowMs() < windowMs) || (now - clusterMs() < windowMs);
  }
}
