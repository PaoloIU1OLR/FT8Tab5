// virtual_keyboard.h - tastiera QWERTY touch a schermo, usata quando la
// tastiera fisica A164 non e' collegata. Si apre/chiude da sola tramite
// text_input.h quando un campo di testo entra/esce da modalita' editing:
// nessun modulo dovrebbe usarla direttamente.
//
// Layout semplice in basso allo schermo: lettere, cifre, Maiusc (singolo
// tasto, si disattiva dopo un carattere, come su uno smartphone), Backspace,
// Spazio, Invio, Esc. Niente frecce: nei form attuali non servono (si naviga
// toccando i campi).
#pragma once
#include <M5GFX.h>
#include <vector>
#include "keyboard.h"

class VirtualKeyboard {
public:
  void show() { visible_ = true; shift_ = false; }
  void hide() { visible_ = false; }
  bool isVisible() const { return visible_; }

  // Altezza occupata in basso quando visibile (0 se nascosta) - da
  // sottrarre all'area disponibile per pannelli/dashboard se si vuole
  // evitare sovrapposizioni, oppure ignorare e lasciarla sovrapposta
  // (overlay) com'e' il comportamento attuale.
  int height() const { return visible_ ? kHeight_ : 0; }

  bool hasEvent() { return !queue_.empty(); }

  KeyEvent nextEvent() {
    KeyEvent e;
    if (!queue_.empty()) {
      e = queue_.front();
      queue_.erase(queue_.begin());
    }
    return e;
  }

  // Da chiamare dal gestore touch PRIMA di ogni altro hit-test quando
  // visible_ è true: se il tocco cade nell'area tastiera lo consuma e
  // ritorna true (chi chiama non deve propagarlo altrove).
  bool onTouch(int x, int y, int screenW, int screenH) {
    if (!visible_) return false;
    int top = screenH - kHeight_;
    if (y < top) return false;

    int ly = y - top;
    int row = ly / kRowH_;
    if (row < 0 || row >= (int) rows_.size()) return true;

    const auto &r = rows_[row];
    int keyW = screenW / (int) r.size();
    int col = x / keyW;
    if (col < 0 || col >= (int) r.size()) return true;

    pressKey(r[col]);
    return true;
  }

  void draw(M5Canvas &canvas, int screenW, int screenH) {
    if (!visible_) return;
    int top = screenH - kHeight_;
    canvas.fillRect(0, top, screenW, kHeight_, 0x181D22);
    canvas.drawFastHLine(0, top, screenW, 0x1E4A66);

    for (size_t row = 0; row < rows_.size(); row++) {
      const auto &r = rows_[row];
      int keyW = screenW / (int) r.size();
      for (size_t col = 0; col < r.size(); col++) {
        int kx = (int) col * keyW;
        int ky = top + (int) row * kRowH_;
        bool active = r[col].isShift && shift_;
        canvas.fillRoundRect(kx + 3, ky + 3, keyW - 6, kRowH_ - 6, 6,
                              active ? 0x1E4A66 : 0x101418);
        canvas.drawRoundRect(kx + 3, ky + 3, keyW - 6, kRowH_ - 6, 6, 0x3FB6FF);
        canvas.setTextColor(0xE8EEF2);
        canvas.setTextSize(1.1f);
        canvas.drawCenterString(keyLabel(r[col]), kx + keyW / 2, ky + (kRowH_ / 2) - 10);
      }
    }
  }

private:
  struct VKey {
    const char *label = nullptr; // per tasti speciali (Invio, Esc, ecc.)
    char lower = 0;
    char upper = 0;
    KeyAction action = KeyAction::None; // None = carattere normale (lower/upper)
    bool isShift = false;
  };

  static VKey ch(char lo, char up) { VKey k; k.lower = lo; k.upper = up; return k; }
  static VKey special(const char *lbl, KeyAction act) {
    VKey k; k.label = lbl; k.action = act; return k;
  }
  static VKey shiftKey() { VKey k; k.label = "Maiusc"; k.isShift = true; return k; }

  // v1.93: numeri spostati in cima (richiesta esplicita dell'utente, come su
  // una tastiera fisica normale) - prima erano una riga a parte sotto le
  // lettere; QWERTY/ASDF/ZXCV scalano semplicemente di una riga, nessun
  // altro tasto toccato.
  std::vector<std::vector<VKey>> rows_ = {
    { ch('1','1'), ch('2','2'), ch('3','3'), ch('4','4'), ch('5','5'),
      ch('6','6'), ch('7','7'), ch('8','8'), ch('9','9'), ch('0','0') },
    { ch('q','Q'), ch('w','W'), ch('e','E'), ch('r','R'), ch('t','T'),
      ch('y','Y'), ch('u','U'), ch('i','I'), ch('o','O'), ch('p','P') },
    { ch('a','A'), ch('s','S'), ch('d','D'), ch('f','F'), ch('g','G'),
      ch('h','H'), ch('j','J'), ch('k','K'), ch('l','L') },
    { shiftKey(), ch('z','Z'), ch('x','X'), ch('c','C'), ch('v','V'),
      ch('b','B'), ch('n','N'), ch('m','M'), special("<--", KeyAction::Backspace) },
    // v1.90: simboli che mancavano del tutto - "/" per i nominativi portatili
    // (IU1OLR/P), "-" per i parchi POTA (IT-1234), "." per frequenze/URL,
    // "." "," "/" "?" anche perche' fanno parte del set Koch del CW Trainer
    // (dal livello 13 in poi non si poteva piu' rispondere senza A164),
    // ":" per gli URL del backup log. Con Maiusc: "_" "@" "=" "!" "'" "+".
    { ch('/','/'), ch('-','_'), ch('.','@'), ch(',','='), ch('?','!'),
      ch(':',':'), ch('\'','\''), ch('+','+') },
    { special("Esc", KeyAction::Esc), ch(' ',' '), special("Invio", KeyAction::Enter) },
  };

  bool visible_ = false;
  bool shift_ = false;
  std::vector<KeyEvent> queue_;
  static constexpr int kHeight_ = 360;   // v1.90: 6 righe da 60 px (aggiunta la riga dei simboli)
  static constexpr int kRowH_ = 60;

  void pressKey(const VKey &k) {
    if (k.isShift) { shift_ = !shift_; return; }
    KeyEvent e;
    if (k.action != KeyAction::None) {
      e.action = k.action;
    } else {
      e.action = KeyAction::Char;
      e.ch = shift_ ? k.upper : k.lower;
      shift_ = false; // come su uno smartphone: maiuscola "a scatto singolo"
    }
    queue_.push_back(e);
  }

  String keyLabel(const VKey &k) const {
    if (k.label) return String(k.label);
    if (k.lower == ' ') return "Spazio";
    char c = shift_ ? k.upper : k.lower;
    return String(c);
  }
};

extern VirtualKeyboard VKeyboard;
