// text_input.h - unifica tastiera fisica A164 (keyboard.h) e tastiera
// virtuale touch (virtual_keyboard.h): i pannelli (Settaggi, Log, ...)
// devono usare SOLO queste funzioni per l'editing testo, non Keyboard5 o
// VKeyboard direttamente, cosi' funzionano in entrambi i casi senza saperlo.
//
// Regola: la tastiera virtuale appare in automatico solo se quella fisica
// NON e' agganciata (Keyboard5.isPresent() == false). Se l'A164 e' attaccata
// si usa sempre quella: niente overlay touch che ruba spazio schermo.
#pragma once
#include "keyboard.h"
#include "virtual_keyboard.h"

namespace TextInput {

  inline void update() {
    Keyboard5.recheck();   // v1.93: ritenta l'aggancio A164 se non ancora presente (vedi keyboard.h)
    Keyboard5.update();
  }

  inline bool hasEvent() {
    return Keyboard5.hasEvent() || VKeyboard.hasEvent();
  }

  inline KeyEvent nextEvent() {
    if (Keyboard5.hasEvent()) return Keyboard5.nextEvent();
    return VKeyboard.nextEvent();
  }

  // Da chiamare quando un campo di testo prende/perde il focus.
  // v1.94: all'apertura di un campo (enabled==true) si ritenta SUBITO
  // l'aggancio dell'A164 (force=true, salta il rate-limit di recheck()),
  // cosi' se l'utente l'ha appena collegata la si trova ed usa subito -
  // altrimenti si apre la tastiera touch come fallback, come prima.
  inline void setTextEntryMode(bool enabled) {
    if (enabled) Keyboard5.recheck(true);
    Keyboard5.setTextEntryMode(enabled);
    if (!Keyboard5.isPresent()) {
      if (enabled) VKeyboard.show();
      else VKeyboard.hide();
    } else {
      VKeyboard.hide();   // v1.94: se nel frattempo e' stata trovata, non lasciare la touch aperta sotto
    }
  }

  // true se il touch e' stato "rubato" dalla tastiera virtuale (va
  // chiamato per primo nel gestore touch, prima di sidebar/pannelli).
  inline bool onTouch(int x, int y, int screenW, int screenH) {
    return VKeyboard.onTouch(x, y, screenW, screenH);
  }

  inline void draw(M5Canvas &canvas, int screenW, int screenH) {
    VKeyboard.draw(canvas, screenW, screenH);
  }

}
