// panel_base.h - interfaccia comune a tutti i moduli (Log, Cluster/POTA-SOTA,
// CW Trainer/Assist, Loop, Satelliti/Rotore, Settaggi). Ogni modulo diventa
// un pannello che puo' girare a schermo intero o, in futuro, in una delle
// "celle" della dashboard multi-pannello.
#pragma once
#include <M5GFX.h>
#include "keyboard.h"

// Navigazione cross-pannello (v1.4x): un pannello puo' chiedere di passare a
// un altro (es. Satelliti -> Log, per il nuovo tasto "Log QSO rapido") senza
// conoscere activePanel[]/selectPanel() del .ino. Variabile `inline` (non
// `static`): va condivisa per davvero tra tutte le translation unit che
// includono questo header, stessa regola documentata altrove nel progetto
// (vedi espnow_loop_rotor.h/activity.h) - una copia per file la renderebbe
// inutile. Il .ino consuma la richiesta in handleTouch(), subito dopo aver
// dispatchato il tocco al pannello attivo.
namespace PanelNav {
  inline int pendingSwitch = -1;
  inline void requestSwitch(int panelIndex) { pendingSwitch = panelIndex; }
}

class Panel {
public:
  virtual ~Panel() {}
  virtual const char *name() const = 0;

  // Chiamato una volta quando il pannello diventa attivo
  virtual void onEnter() {}
  // Chiamato quando si esce (torna alla dashboard o si cambia pannello)
  virtual void onExit() {}

  // Disegna nel canvas passato (area completa sotto la topbar)
  virtual void draw(M5Canvas &canvas) = 0;

  // Tocco in coordinate locali all'area del pannello (già tolta la sidebar)
  virtual void onTouch(int x, int y) {}

  // Tasto proveniente dalla tastiera A164 (modalita' Normal per i comandi,
  // Character quando un campo e' in editing - vedi keyboard.h)
  virtual void onKey(const KeyEvent &ev) {}

  // 02/12/2026: NON aggiunto un needsRedraw()/dirty_ generico qui (c'era,
  // poi tolto di nuovo nella stessa giornata): OLR Suite Tab5 (il firmware
  // "vero" dentro cui FT8Tab5 va integrato, vedi FT8Tab5.ino) non ha questo
  // concetto nella sua Panel - throttla solo i pannelli "pesanti" per indice
  // (isHeavyPanel() in quel .ino, es. Satelliti/Radar) dentro drawPanelInto().
  // Per restare coerenti ed evitare di dover riconciliare due schemi diversi
  // al momento del merge, FT8Tab5.ino segue lo stesso schema (vedi li').
};
