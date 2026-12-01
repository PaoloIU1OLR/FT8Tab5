#include "keyboard.h"
#include <M5Unified.h>
#include <M5UnitUnified.h>
#include <M5UnitUnifiedKEYBOARD.h>
#include <M5HAL.hpp>
#include <M5Utility.h>

// Modalita' HID: la tastiera riporta i keycode USB HID standard (Usage ID),
// documentati universalmente - a differenza delle coordinate riga/colonna
// di modalita' Normal, specifiche del layout fisico dell'A164.
namespace HidUsage {
  constexpr uint8_t ENTER     = 0x28;
  constexpr uint8_t ESC       = 0x29;
  constexpr uint8_t BACKSPACE = 0x2A;
  constexpr uint8_t TAB       = 0x2B;
  constexpr uint8_t RIGHT     = 0x4F;
  constexpr uint8_t LEFT      = 0x50;
  constexpr uint8_t DOWN      = 0x51;
  constexpr uint8_t UP        = 0x52;
  constexpr uint8_t A = 0x04; // A..Z = 0x04..0x1D
  constexpr uint8_t Z = 0x1D;
  constexpr uint8_t K1 = 0x1E; // 1..9,0 = 0x1E..0x27
  constexpr uint8_t K0 = 0x27;
  constexpr uint8_t SPACE = 0x2C;
  // v1.90: punteggiatura (Usage ID HID standard, tastiera US): servono per
  // nominativi portatili ("/"), parchi POTA ("-"), frequenze/URL (".") e il
  // set Koch del CW Trainer (". , / ?"). *** DA VERIFICARE con la A164
  // vera ***: la serigrafia dei tasti potrebbe non corrispondere al layout US.
  constexpr uint8_t MINUS  = 0x2D;   // - _
  constexpr uint8_t EQUAL  = 0x2E;   // = +
  constexpr uint8_t SEMI   = 0x33;   // ; :
  constexpr uint8_t QUOTE  = 0x34;   // ' "
  constexpr uint8_t COMMA  = 0x36;   // , <
  constexpr uint8_t PERIOD = 0x37;   // . >
  constexpr uint8_t SLASH  = 0x38;   // / ?
}

static char hidToChar(uint8_t keycode, uint8_t modifier) {
  bool shift = modifier & 0x22; // left/right shift nel byte modifier standard HID
  if (keycode >= HidUsage::A && keycode <= HidUsage::Z) {
    char c = 'a' + (keycode - HidUsage::A);
    return shift ? toupper(c) : c;
  }
  if (shift && keycode >= HidUsage::K1 && keycode <= HidUsage::K0) {   // v1.90: Maiusc+cifra (US): ! @ # $ % ^ & * ( )
    static const char sh[] = "!@#$%^&*()";
    return sh[keycode - HidUsage::K1];
  }
  if (keycode >= HidUsage::K1 && keycode < HidUsage::K0) {
    return '1' + (keycode - HidUsage::K1);
  }
  if (keycode == HidUsage::K0) return '0';
  if (keycode == HidUsage::SPACE) return ' ';
  switch (keycode) {   // v1.90
    case HidUsage::MINUS:  return shift ? '_' : '-';
    case HidUsage::EQUAL:  return shift ? '+' : '=';
    case HidUsage::SEMI:   return shift ? ':' : ';';
    case HidUsage::QUOTE:  return shift ? '"' : '\'';
    case HidUsage::COMMA:  return shift ? '<' : ',';
    case HidUsage::PERIOD: return shift ? '>' : '.';
    case HidUsage::SLASH:  return shift ? '?' : '/';
    default: break;
  }
  return 0;
}

Tab5Keyboard Keyboard5;

static m5::unit::UnitUnified Units;
static m5::unit::UnitTab5Keyboard unit;

bool Tab5Keyboard::begin() {
  Wire.end();
  Wire.begin(0 /*SDA G0*/, 1 /*SCL G1*/, unit.component_config().clock);
  // v2.1x: segnalato dall'utente come lenta l'immissione da tastiera fisica -
  // Units.update() (chiamato ad ogni giro di loop(), fino a 3 volte, vedi
  // TextInput::update()/pollInputAgain() nel .ino) fa una transazione I2C ad
  // ogni chiamata: se component_config().clock e' rimasto al default
  // "sicuro" (100 kHz, I2C Standard Mode), ogni lettura costa piu' tempo del
  // necessario e si somma al budget di loop(). L'A164, come la generalita'
  // degli Unit M5Stack, supporta I2C Fast Mode (400 kHz): qui lo si forza
  // esplicitamente dopo Wire.begin() invece di fidarsi del default della
  // libreria. *** DA VERIFICARE sull'hardware vero ***: se con questa
  // velocita' la tastiera risultasse instabile (caratteri persi/ripetuti),
  // tornare a Wire.setClock(100000) o rimuovere la riga.
  Wire.setClock(400000);

  // v2.1x: FIX bug del mancato riaggancio se l'A164 e' assente all'accensione
  // (segnalato dall'utente 01/12/2026) - Units.add() va chiamato una volta
  // sola nella vita del programma: gia' alla primissima chiamata marca
  // l'unit come "registrato" (M5UnitUnified.cpp::add(): "u._manager = this"
  // avviene PRIMA e A PRESCINDERE dall'esito, perche' assign(TwoWire&)
  // costruisce solo l'adattatore I2C in RAM, nessuna transazione reale)
  // - ogni chiamata successiva a Units.add() sullo STESSO oggetto "unit"
  // fallisce SEMPRE con "Already added" (isRegistered() ormai vero per
  // sempre), senza nemmeno provare l'I2C. Prima di questo fix, ogni
  // recheck() richiamava begin() che rifaceva Units.add() -> falliva
  // all'istante -> non arrivava MAI a Units.begin() (la vera verifica I2C,
  // quella si' ripetibile a piacere: legge la versione firmware dell'A164
  // come controllo di presenza, vedi UnitTab5Keyboard::begin() nella
  // libreria M5Unit-KEYBOARD) - present_ restava false a vita dal primo
  // tentativo fallito in poi, qualunque cosa si facesse dopo (collegare la
  // tastiera, aprire un campo di testo...). Ora: add() solo al primo giro
  // (added_), poi solo begin() ad ogni tentativo.
  if (!added_) {
    auto cfg = unit.config();
    cfg.mode = m5::unit::tab5_keyboard::Mode::HID;
    unit.config(cfg);

    if (!Units.add(unit, Wire)) {
      present_ = false;
      return false;
    }
    added_ = true;
  }

  if (!Units.begin()) {
    present_ = false;
    return false;
  }

  present_ = true;
  return true;
}

void Tab5Keyboard::recheck(bool force) {
  if (present_) return;
  unsigned long now = millis();
  if (!force && now - lastRetryMs_ < 2000) return;   // non piu' di un tentativo ogni 2s
  lastRetryMs_ = now;
  begin();
}

void Tab5Keyboard::update() {
  if (!present_) return;
  Units.update();
}

bool Tab5Keyboard::hasEvent() {
  if (!present_) return false;
  return !unit.empty();
}

KeyEvent Tab5Keyboard::nextEvent() {
  KeyEvent out;
  if (!present_ || unit.empty()) return out;

  auto evt = unit.oldest();
  unit.discard();

  if (evt.type != m5::unit::tab5_keyboard::EventType::Hid) return out;
  uint8_t kc = evt.hid.keycode;

  switch (kc) {
    case HidUsage::UP:        out.action = KeyAction::Up; return out;
    case HidUsage::DOWN:      out.action = KeyAction::Down; return out;
    case HidUsage::LEFT:      out.action = KeyAction::Left; return out;
    case HidUsage::RIGHT:     out.action = KeyAction::Right; return out;
    case HidUsage::ENTER:     out.action = KeyAction::Enter; return out;
    case HidUsage::BACKSPACE: out.action = KeyAction::Backspace; return out;
    case HidUsage::ESC:       out.action = KeyAction::Esc; return out;
    case HidUsage::TAB:       out.action = KeyAction::Tab; return out;
    default: break;
  }

  if (textMode_) {
    char c = hidToChar(kc, evt.modifier);
    if (c) {
      out.action = KeyAction::Char;
      out.ch = c;
    }
  }
  return out;
}

void Tab5Keyboard::setTextEntryMode(bool enabled) {
  textMode_ = enabled;
}
