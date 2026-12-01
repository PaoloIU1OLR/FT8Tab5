// =============================================================================
// FT8Tab5 (fork di OLR Suite Tab5, 01/12/2026)
// espnow_loop_rotor.h - STUB minimo, NON il file vero di OLR Suite Tab5.
//
// wifi_mgr.cpp (copiato invariato da OLR Suite Tab5) include questo header e
// usa loopnow::screenActive() / rotornow::screenActive() per evitare di far
// ripartire lo scanning/riconnessione WiFi mentre i pannelli Loop Magnetica
// o Rotore Satellite (ESP-NOW) sono a schermo. FT8Tab5 non ha quei due
// pannelli (ne' li avra', essendo uno sketch a se stante dedicato a FT8), ma
// senza questo file wifi_mgr.cpp non compila.
//
// Firme IDENTICHE a quelle vere in espnow_loop_rotor.h (bool&, non bool, per
// compatibilita' di tipo con l'eventuale assegnazione screenActive() = v
// fatta altrove in quel file - qui non serve, ma la firma deve combaciare):
// restituiscono sempre false, cioe' "nessun pannello Loop/Rotore a schermo"
// - esattamente vero in questo progetto.
//
// Se in futuro FT8Tab5 venisse fuso dentro OLR_Suite_Tab5_RTOS.ino (come
// pannello aggiuntivo), questo file va semplicemente tolto: il vero
// espnow_loop_rotor.h del progetto principale prende il suo posto senza
// bisogno di toccare wifi_mgr.cpp.
// =============================================================================

#pragma once

namespace loopnow {
  inline bool &screenActive() { static bool v = false; return v; }
}

namespace rotornow {
  inline bool &screenActive() { static bool v = false; return v; }
}
