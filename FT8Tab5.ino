// =============================================================================
// FT8Tab5 (fork di OLR Suite Tab5, 01/12/2026)
// FT8Tab5.ino - sketch Arduino minimo e autonomo: FT8 per IC-705 (WiFi, RX+TX)
//               e QMX/RedCorner (USB CAT, solo TX) sul M5Stack Tab5.
//
// Fork di PaoloIU1OLR/OLR-hamsuite-TAB5: riusa radio_link.h, radio_icom705.h,
// radio_icom705_link.h, qmx.h, radio_qmx_link.h, config.h/.cpp, theme.h,
// panel_base.h, keyboard.h COSI' COME SONO (vedi intestazioni dei singoli
// file copiati in questa cartella per il dettaglio di cosa e' stato
// aggiunto/toccato - in sintesi: solo setPtt() in tre file, nient'altro).
// Non e' un pannello aggiuntivo dentro OLR_Suite_Tab5_RTOS.ino: e' uno sketch
// a se stante, piu' piccolo e piu' semplice da verificare, pensato per
// provare FT8 in isolamento prima di valutare un'eventuale integrazione nel
// firmware principale.
//
// *** DA VERIFICARE SU HARDWARE REALE *** (vedi anche le note in cima a
// ft8_engine.h, ft8_audio_source.h, ft8_tx_audio.h): l'intero sketch e'
// stato scritto senza un Tab5 fisico a disposizione, con solo verifica
// sintattica (g++/clang++ sui singoli header, gcc sulla ft8_lib
// vendorizzata in src/). Non e' mai stato compilato con il toolchain
// ESP32-P4 Arduino ne' tantomeno eseguito.
// =============================================================================

#include <M5Unified.h>
#include <SD.h>

#include "theme.h"
#include "config.h"
#include "radio_link.h"
#include "radio_icom705.h"
#include "radio_icom705_link.h"
#include "qmx.h"
#include "radio_qmx_link.h"
#include "panel_base.h"
#include "ft8_engine.h"
#include "panel_ft8.h"

static M5Canvas canvas(&M5.Display);
static OlrConfig config;

static Icom705Link icomLink;
static QmxLink qmxLink;
static RadioLink* activeRadio = nullptr;

static FT8Panel* ft8Panel = nullptr;

// Stesso criterio di scelta radio usato in OLR_Suite_Tab5_RTOS.ino
// (config.radioType: 0 = IC-705, 1 = QMX, 2 = RedCorner - RedCorner condivide
// il codice CAT del QMX, vedi radio_qmx_link.h nel progetto originale).
static void startActiveRadio() {
  if (config.radioType == 0) {
    activeRadio = &icomLink;
    icomLink.begin();
  } else {
    activeRadio = &qmxLink;
    qmxLink.begin();
  }
}

void setup() {
  auto cfgM5 = M5.config();
  M5.begin(cfgM5);
  Serial.begin(115200);

  Theme::applyFont(M5.Display);
  canvas.setPsram(true);
  canvas.createSprite(Theme::screenW(), Theme::screenH());

  if (!SD.begin()) {
    // Non fatale: si procede con i default di OlrConfig (callsign/locator
    // vuoti, radioType=0) - config.h/configLoad gestisce gia' questo caso
    // per gli altri firmware della famiglia OLR, stesso comportamento qui.
    Serial.println("[FT8Tab5] SD non disponibile, uso config di default");
  }
  configLoad(config);

  startActiveRadio();

  ft8Panel = new FT8Panel(activeRadio, &config);
  ft8Panel->onEnter();
}

void loop() {
  M5.update();

  // Stesso pattern di OLR_Suite_Tab5_RTOS.ino: RadioLink::update() e'
  // l'unico punto di pompa, non bloccante, qualunque sia il trasporto
  // sottostante (WiFi per l'IC-705, USB CDC-ACM/CAT seriale per il QMX).
  if (activeRadio != nullptr) {
    activeRadio->update();
  }

  if (ft8Panel != nullptr) {
    ft8Panel->service();  // scarica audio RX / avanza stato TX, ad ogni giro

    if (M5.Touch.getCount() > 0) {
      auto t = M5.Touch.getDetail();
      if (t.wasPressed()) {
        ft8Panel->onTouch(t.x, t.y);
      }
    }

    if (ft8Panel->needsRedraw()) {
      ft8Panel->draw(canvas);
      canvas.pushSprite(0, 0);
    }
  }
}
