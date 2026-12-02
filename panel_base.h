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

  // 02/12/2026: aggiunto su segnalazione dell'utente dopo il primo avvio su
  // hardware reale ("quando clicco su ft8 o impostazioni ho refresh continui
  // della schermata centrale... lo rende inusabile") - FT8Tab5.ino chiamava
  // draw() del pannello attivo ad OGNI giro di loop() (circa ogni 20ms, ~50
  // volte al secondo), incondizionatamente: FT8Panel aveva gia' un dirty_
  // interno ma non veniva mai consultato da nessuno. Default true (nessun
  // cambiamento di comportamento per i pannelli che non hanno un vero stato
  // "sporco/pulito", es. SettingsPanel) - FT8Tab5.ino li ridisegna comunque,
  // ma solo al ritmo limitato di kPanelRedrawIntervalMs invece che ad ogni
  // giro (vedi drawPanelInto()), cosi' anche loro smettono di "sfarfallare".
  virtual bool needsRedraw() const { return true; }
};
