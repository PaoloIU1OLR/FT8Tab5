// =============================================================================
// FT8Tab5 (fork di OLR Suite Tab5, 01/12/2026)
// FT8Tab5.ino - sketch autonomo: FT8 per IC-705 (WiFi, RX+TX) e QMX/RedCorner
//               (USB CAT, solo TX) sul M5Stack Tab5.
//
// 01/12/2026, seconda stesura: dopo i primi test su hardware reale (compila
// ed e' partito), l'utente ha segnalato tre problemi e una richiesta precisa:
//   1) funziona solo in verticale, non in orizzontale;
//   2) nessun settaggio/impostazione (nominativo, locatore, WiFi, tipo radio);
//   3) FT8 ha bisogno di ora sincronizzata, nominativo e locatore per
//      funzionare, e di potersi collegare al WiFi con una scansione come nel
//      progetto OLR Suite Tab5;
//   4) "manterrei addirittura un layout prendendolo dal nostro progetto tab5
//      in modo da poterlo integrare li' in futuro".
//
// Il punto (4) ha cambiato l'impostazione di questo file: invece di un main
// minimale scritto da zero, questo e' ora un sottoinsieme fedele della vera
// "shell" di OLR_Suite_Tab5_RTOS.ino (Dashboard con sidebar, barra di stato,
// sistema Panel, rotazione schermo, WiFi manager, sync NTP) con SOLO due
// voci di menu: "FT8" e "Settaggi" (SettingsPanel, riusato cosi' com'e' dal
// progetto originale: nominativo, locatore, rotazione, 4 reti WiFi con
// scansione, tipo radio). Questo risolve 1/2/3 insieme e rende il merge
// futuro dentro OLR_Suite_Tab5_RTOS.ino un'operazione quasi meccanica (stessi
// file, stesso schema), invece di dover riscrivere tutto da capo.
//
// Rispetto al vero OLR_Suite_Tab5_RTOS.ino sono stati deliberatamente
// SEMPLIFICATI (per tenere sotto controllo l'ampiezza di questa riscrittura,
// non per un limite tecnico):
//   - niente task FreeRTOS dedicato alla lettura touch (qui si legge
//     M5.Touch direttamente in loop(), come fa la maggior parte degli
//     sketch M5Stack) - con due soli pannelli il loop() resta leggero;
//   - niente spegnimento automatico dello schermo dopo inattivita'.
// Tutto il resto (Dashboard, StatusBar, rotazione automatica/bloccata via
// IMU, WiFi manager, sync NTP+RTC, SettingsPanel) e' lo stesso codice,
// copiato invariato da OLR Suite Tab5.
//
// *** DA VERIFICARE SU HARDWARE REALE ***: questa riscrittura e' stata
// controllata solo a livello sintattico (nessun Tab5 fisico disponibile qui
// per ricompilarla), a differenza della PRIMA stesura di FT8Tab5 che l'utente
// ha gia' compilato e avviato - i problemi 1/2/3 sopra erano emersi proprio
// da quel primo giro su hardware vero. Vanno quindi riverificati sul campo:
// rotazione (il valore "2" per orizzontale bloccata viene dalla OLR Suite
// Tab5 vera, gia' confermato dall'utente LI', ma non ancora su questo sketch
// separato), scansione/connessione WiFi, sync NTP, editing dei campi in
// Settaggi con la tastiera A164/virtuale.
// =============================================================================

#include <M5Unified.h>
#include <SD.h>
#include <esp_sntp.h>
#include <math.h>

#include "theme.h"
#include "config.h"
#include "keyboard.h"
#include "text_input.h"
#include "wifi_mgr.h"
#include "dashboard.h"
#include "status_bar.h"
#include "radio_link.h"
#include "radio_icom705.h"
#include "radio_icom705_link.h"
#include "qmx.h"
#include "radio_qmx_link.h"
#include "panel_base.h"
#include "ft8_engine.h"

// Dichiarata qui, definita piu' sotto (dopo radioLink/qmxRadioLink): la usa
// panel_settings.h, incluso subito dopo - stesso schema di
// OLR_Suite_Tab5_RTOS.ino.
void setActiveRadioType(uint8_t radioType);

#include "panels/panel_settings.h"
#include "panel_ft8.h"

static M5Canvas canvas(&M5.Display);
static Dashboard dashboard;
static OlrConfig config;

// Stesso schema del progetto originale: un oggetto radio concreto per tipo,
// g_activeRadio punta a quello attivo (config.radioType) ed e' aggiornato da
// setActiveRadioType() - chiamata al boot e ogni volta che l'utente cambia
// tipo radio in Settaggi. FT8Panel riceve &g_activeRadio (non il puntatore
// diretto), cosi' vede sempre la radio corrente anche se cambia a runtime.
static Icom705Link radioLink;
static QmxLink qmxRadioLink;
static RadioLink *g_activeRadio = &radioLink;

void setActiveRadioType(uint8_t radioType) {
  g_activeRadio = (radioType == 0) ? (RadioLink *) &radioLink : (RadioLink *) &qmxRadioLink;
}

constexpr int PANEL_FT8 = 0;
constexpr int PANEL_SETTINGS = 1;

SettingsPanel settingsPanel(config, &radioLink, &qmxRadioLink);
FT8Panel ft8Panel(config, &g_activeRadio);

Panel *panels[] = { &ft8Panel, &settingsPanel };
const SidebarItem sidebarItems[] = {
  {"FT8", PANEL_FT8},
  {"Settaggi", PANEL_SETTINGS},
};
constexpr int sidebarCount = 2;

// -1 = slot vuoto. Due slot per il "Doppio pannello" della Dashboard (es.
// FT8 + Settaggi affiancati) - funzionalita' della Dashboard riusata cosi'
// com'e', non e' stato scritto nulla apposta per questo sketch.
static int activePanel[2] = {-1, -1};
static int focusedSlot = 0;
static uint8_t lastRotation = 255;  // forza applyRotation() al primo giro

void applyRotation(uint8_t rot) {
  // Stesso shift (rot+3)%4 di OLR_Suite_Tab5_RTOS.ino: compensa la
  // rinumerazione delle rotazioni introdotta da M5GFX 0.3.0 (vedi commento
  // nell'originale) - "rot" qui resta il valore logico di sempre.
  M5.Display.setRotation((rot + 3) % 4);
  canvas.deleteSprite();
  canvas.createSprite(M5.Display.width(), M5.Display.height());
  Theme::applyFont(canvas);
  lastRotation = rot;
}

// Stesso identico algoritmo di OLR_Suite_Tab5_RTOS.ino::computeRotation(),
// "Orizzontale bloccata" = 2 confermato dall'utente sulla OLR Suite Tab5
// vera (dopo un primo bug con "0", vedi il commento esteso li').
uint8_t computeRotation(uint8_t current) {
  if (config.rotationMode == 1) return 2;  // Orizzontale bloccata
  if (config.rotationMode == 2) return 1;  // Verticale bloccata
  if (!M5.Imu.isEnabled()) return current;
  M5.Imu.update();
  auto d = M5.Imu.getImuData();
  float ax = d.accel.x, ay = d.accel.y;
  const float kThreshold = 0.5f;
  if (fabs(ax) < kThreshold && fabs(ay) < kThreshold) return current;
  if (fabs(ax) > fabs(ay)) return (ax > 0) ? 0 : 2;
  return (ay > 0) ? 1 : 3;
}

uint8_t stableRotation(uint8_t candidate, uint8_t current) {
  static uint8_t pending = 255;
  static int pendingCount = 0;
  if (candidate == current) { pendingCount = 0; return current; }
  if (candidate == pending) {
    pendingCount++;
  } else {
    pending = candidate;
    pendingCount = 1;
  }
  return (pendingCount >= 5) ? candidate : current;
}

// Sync NTP non bloccante, stesso schema di OLR_Suite_Tab5_RTOS.ino: parte
// appena il WiFi risulta collegato (in qualunque momento, non solo al boot),
// e ad ogni sincronizzazione riuscita salva l'ora UTC nell'RTC del Tab5
// (se presente) cosi' resta buona anche senza rete al prossimo avvio.
static volatile bool g_ntpSynced = false;
static void onNtpSync(struct timeval *) { g_ntpSynced = true; }

static void clockTick() {
  static bool ntpStarted = false;
  if (!ntpStarted && WifiMgr::isConnected()) {
    sntp_set_time_sync_notification_cb(onNtpSync);
    configTime(0, 0, "pool.ntp.org", "time.google.com");  // UTC puro
    ntpStarted = true;
  }
  if (g_ntpSynced) {
    g_ntpSynced = false;
    time_t now = time(nullptr);
    if (now > StatusBar::NTP_SANE_EPOCH && M5.Rtc.isEnabled()) {
      struct tm t;
      gmtime_r(&now, &t);
      M5.Rtc.setDateTime(&t);
    }
  }
}

void drawTopBar() {
  StatusBar::draw(canvas, config, *g_activeRadio);
}

// Gestisce il tap su una voce della sidebar - stesso algoritmo di
// OLR_Suite_Tab5_RTOS.ino::selectPanel().
void selectPanel(int idx) {
  if (!dashboard.splitMode()) {
    if (activePanel[0] == idx) {
      panels[idx]->onExit();
      activePanel[0] = -1;
    } else {
      if (activePanel[0] >= 0) panels[activePanel[0]]->onExit();
      activePanel[0] = idx;
      panels[idx]->onEnter();
      focusedSlot = 0;
    }
    activePanel[1] = -1;
    return;
  }

  if (activePanel[0] == idx) {
    panels[idx]->onExit();
    activePanel[0] = activePanel[1];
    activePanel[1] = -1;
    focusedSlot = 0;
    return;
  }
  if (activePanel[1] == idx) {
    panels[idx]->onExit();
    activePanel[1] = -1;
    focusedSlot = 0;
    return;
  }
  if (activePanel[0] < 0) {
    activePanel[0] = idx;
    panels[idx]->onEnter();
    focusedSlot = 0;
    return;
  }
  if (activePanel[1] < 0) {
    activePanel[1] = idx;
    panels[idx]->onEnter();
    focusedSlot = 1;
    return;
  }
  panels[activePanel[1]]->onExit();
  activePanel[1] = idx;
  panels[idx]->onEnter();
  focusedSlot = 1;
}

static M5Canvas g_panelCanvasA(&M5.Display);
static M5Canvas g_panelCanvasB(&M5.Display);
static int g_lastPanelIdxA = -1;
static unsigned long g_lastDrawMsA = 0;
static int g_lastPanelIdxB = -1;
static unsigned long g_lastDrawMsB = 0;

// 02/12/2026, SECONDA correzione dello stesso giorno: il primo tentativo
// (il semplice throttle sotto, kPanelRedrawIntervalMs) NON era la causa vera
// del "refresh continuo" - l'utente ha ricompilato e segnalato che Settaggi
// resta illeggibile e FT8 "carica una pagina poi refresh e diventa nero".
// La causa vera: dashboard.draw() fa canvas.fillScreen(Theme::COL_BG) ad
// OGNI giro (cancella l'INTERO schermo, area pannello compresa) e poi
// ridisegna sopra SOLO la sidebar - mentre il pannello scriveva la sua area
// con un pushSprite() SEPARATO, DIRETTO sul display fisico. Le due push
// (canvas->display e pc->display) corrono sullo stesso pezzo di schermo
// senza nessuna sincronizzazione: ad ogni giro canvas.pushSprite(0,0) ripassa
// sopra l'area del pannello con lo sfondo appena cancellato, cancellando
// quello che pc.pushSprite() ci aveva appena scritto un istante prima - da
// qui lo sfarfallio (quando succedeva ad ogni giro, ~50 volte al secondo) e,
// con il throttle della prima correzione, il nero prolungato (il pannello si
// ridisegna raramente, ma canvas lo cancella comunque ad ogni giro).
//
// Fix vero: il pannello non scrive piu' DIRETTAMENTE sul display, ma dentro
// lo stesso `canvas` condiviso (pc.pushSprite(&canvas, x, y), composizione
// sprite-su-sprite anziche' sprite-su-display) - cosi' c'e' UN SOLO push
// reale verso il display per giro (canvas.pushSprite(0,0), gia' presente
// a fine loop()), sempre coerente: sidebar, pannello e barra di stato sono
// tutti nello stesso buffer nell'ordine giusto prima di quell'unico push.
// La composizione va rifatta OGNI giro; il throttle che segue riguarda solo
// il ricalcolo costoso di draw(), non la composizione.
// IMPORTANTE: dashboard.draw() fa canvas.fillScreen() ad OGNI giro, quindi
// "canvas" viene cancellato per intero ad ogni giro comunque - il throttle
// sotto NON puo' riguardare la composizione su "canvas" (pc.pushSprite(&canvas,
// x, y): va rifatta OGNI giro, altrimenti l'area del pannello torna vuota
// esattamente come prima). Riguarda SOLO il ricalcolo costoso di draw() (che
// ridisegna pc da zero) - la composizione su canvas resta leggera (un memcpy
// della sola area del pannello) e si puo' permettere di farla ad ogni giro.
//
// 02/12/2026: controllato il sorgente vero e aggiornato di OLR Suite Tab5
// (C:\Users\user\Documents\Arduino\OLR_Suite_Tab5_RTOS, non il clone piu'
// vecchio controllato prima) - la sua drawPanelInto() usa isHeavyPanel(idx)
// + kHeavyPanelIntervalMs (pannelli pesanti throttlati per indice: la' sono
// Satelliti/Radar), non un virtual needsRedraw()/dirty_ generico su Panel
// (che infatti non esiste nella sua Panel base - vedi panel_base.h). Per
// restare coerenti in vista del merge, FT8Tab5 segue lo stesso schema: qui
// l'unico pannello "pesante" (ridisegno continuo, waterfall/spettro) e' FT8;
// Settaggi e' leggero e si ridisegna sempre senza throttle.
static bool isHeavyPanel(int idx) {
  return idx == PANEL_FT8;
}
static constexpr unsigned long kHeavyPanelIntervalMs = 120;   // ~8 ridisegni/secondo

static void drawPanelInto(M5Canvas &pc, int panelIdx, int w, int h, int x, int y,
                           int &lastPanelIdx, unsigned long &lastDrawMs) {
  bool needResize = (pc.width() != w || pc.height() != h || !pc.getBuffer());
  if (needResize) {
    pc.createSprite(w, h);
    Theme::applyFont(pc);
  }
  bool panelChanged = (panelIdx != lastPanelIdx);
  bool throttle = isHeavyPanel(panelIdx) && !needResize && !panelChanged &&
                  (millis() - lastDrawMs < kHeavyPanelIntervalMs);
  if (!throttle) {
    panels[panelIdx]->draw(pc);
    lastDrawMs = millis();
    lastPanelIdx = panelIdx;
  }
  // SEMPRE, anche se draw() non e' stato rifatto sopra (fix vero del
  // "refresh continuo"/"diventa nero": vedi nota sopra) - "pc" contiene
  // comunque l'ultimo contenuto valido del pannello e va ricomposto dentro
  // "canvas" a ogni giro perche' dashboard.draw() lo ha appena cancellato.
  // Il fw "vero" (OLR Suite Tab5) qui fa invece pc.pushSprite(x, y) DIRETTO
  // sul display: in FT8Tab5 lo stesso schema causava esattamente il bug
  // segnalato (canvas.pushSprite(0,0) a fine loop() ripassa sopra l'area del
  // pannello appena cancellata da fillScreen), quindi qui si compone nel
  // canvas condiviso anziche' scrivere direttamente sul display fisico.
  pc.pushSprite(&canvas, x, y);
}

void handleTouch() {
  if (M5.Touch.getCount() <= 0) return;
  auto t = M5.Touch.getDetail();
  if (!t.wasPressed()) return;

  int sw = Theme::screenW();
  int sh = Theme::screenH();

  // La tastiera virtuale (se visibile) ha priorita' su tutto il resto.
  if (TextInput::onTouch(t.x, t.y, sw, sh)) return;

  StatusBar::Action barAction = StatusBar::onTouch(t.x, t.y, config);
  if (barAction == StatusBar::Action::OPEN_SETTINGS) { selectPanel(PANEL_SETTINGS); return; }

  if (dashboard.hitTestToggle(t.x, t.y)) {
    dashboard.toggleCollapsed();
    config.sidebarCollapsed = dashboard.collapsed();
    configSave(config);
    return;
  }

  int footerHit = dashboard.hitTestFooter(t.x, t.y);
  if (footerHit == 0) {  // Rotazione: Auto -> Orizzontale -> Verticale -> Auto
    config.rotationMode = (config.rotationMode + 1) % 3;
    configSave(config);
    return;
  }
  if (footerHit == 1) {  // Doppio pannello on/off
    dashboard.setSplitMode(!dashboard.splitMode());
    config.splitPanelOn = dashboard.splitMode();
    configSave(config);
    if (!dashboard.splitMode() && activePanel[1] >= 0) {
      panels[activePanel[1]]->onExit();
      activePanel[1] = -1;
    }
    return;
  }

  int hit = dashboard.hitTestSidebar(t.x, t.y, sidebarCount);
  if (hit >= 0) {
    selectPanel(sidebarItems[hit].panelIndex);
    return;
  }

  if (activePanel[0] < 0 && activePanel[1] < 0) return;
  if (t.y < Theme::TOPBAR_H) return;

  int localX = t.x - dashboard.width();
  int localY = t.y - Theme::TOPBAR_H;
  if (dashboard.splitMode() && activePanel[0] >= 0 && activePanel[1] >= 0) {
    int halfW = (sw - dashboard.width()) / 2;
    if (localX < halfW) {
      focusedSlot = 0;
      panels[activePanel[0]]->onTouch(localX, localY);
    } else {
      focusedSlot = 1;
      panels[activePanel[1]]->onTouch(localX - halfW, localY);
    }
  } else if (activePanel[0] >= 0) {
    focusedSlot = 0;
    panels[activePanel[0]]->onTouch(localX, localY);
  } else if (activePanel[1] >= 0) {
    focusedSlot = 1;
    panels[activePanel[1]]->onTouch(localX, localY);
  }

  if (PanelNav::pendingSwitch >= 0) {
    int idx = PanelNav::pendingSwitch;
    PanelNav::pendingSwitch = -1;
    selectPanel(idx);
  }
}

void handleKeyboard() {
  TextInput::update();
  while (TextInput::hasEvent()) {
    KeyEvent ev = TextInput::nextEvent();
    int target = activePanel[focusedSlot];
    if (target >= 0) panels[target]->onKey(ev);
  }
}

void setup() {
  auto cfgM5 = M5.config();
  M5.begin(cfgM5);
  Serial.begin(115200);

  if (!SD.begin()) {
    Serial.println("[FT8Tab5] SD non disponibile, uso config di default");
  }
  configLoad(config);
  M5.Display.setBrightness(config.brightness);
  applyRotation(0);  // orizzontale di default; Settaggi/Automatica la aggiustano dal loop()

  radioLink.setCivAddr(config.radioCivAddr);
  setActiveRadioType(config.radioType);

  dashboard.setCollapsed(config.sidebarCollapsed);
  dashboard.setSplitMode(config.splitPanelOn);

  bool kbdOk = Keyboard5.begin();
  (void) kbdOk;  // se assente, TextInput mostra in automatico la tastiera virtuale touch

  WifiMgr::connectBestKnown(config, false);
  clockTick();
}

void loop() {
  unsigned long loopStartMs = millis();
  M5.update();

  handleTouch();
  handleKeyboard();

  // ft8Panel.service() scarica il ring buffer audio RX e avanza lo stato TX
  // ad ogni giro, indipendentemente da quando il pannello viene ridisegnato
  // (non si puo' permettere al ring buffer audio di riempirsi mentre si e'
  // su Settaggi): internamente non fa nulla se il pannello FT8 non e' mai
  // stato aperto (ready_ == false).
  ft8Panel.service();

  bool radioUsesOwnWifi = g_activeRadio->usesOwnWifiNetwork();
  WifiMgr::poll(config, radioUsesOwnWifi);
  static unsigned long lastWifiRetryMs = 0;
  if (!WifiMgr::isConnected() && millis() - lastWifiRetryMs > 20000) {
    lastWifiRetryMs = millis();
    WifiMgr::requestReconnect(config, radioUsesOwnWifi);
  }

  g_activeRadio->update();

  uint8_t desiredRotation = computeRotation(lastRotation);
  uint8_t toApply = stableRotation(desiredRotation, lastRotation);
  if (toApply != lastRotation) applyRotation(toApply);

  clockTick();

  int sw = Theme::screenW();
  int sh = Theme::screenH();

  int selA = -1, selB = -1;
  for (int i = 0; i < sidebarCount; i++) {
    if (sidebarItems[i].panelIndex == activePanel[0]) selA = i;
    if (sidebarItems[i].panelIndex == activePanel[1]) selB = i;
  }
  dashboard.draw(canvas, sidebarItems, sidebarCount, selA, selB, config.rotationMode);

  int sbw = dashboard.width();
  if (dashboard.splitMode() && activePanel[0] >= 0 && activePanel[1] >= 0) {
    int halfW = (sw - sbw) / 2;
    int panelH = sh - Theme::TOPBAR_H;
    drawPanelInto(g_panelCanvasA, activePanel[0], halfW, panelH, sbw, Theme::TOPBAR_H, g_lastPanelIdxA, g_lastDrawMsA);
    drawPanelInto(g_panelCanvasB, activePanel[1], sw - sbw - halfW, panelH, sbw + halfW, Theme::TOPBAR_H, g_lastPanelIdxB, g_lastDrawMsB);
    canvas.drawFastVLine(sbw + halfW, Theme::TOPBAR_H, panelH, Theme::COL_ACCENT_DIM);
  } else if (activePanel[0] >= 0 || activePanel[1] >= 0) {
    int idx = (activePanel[0] >= 0) ? activePanel[0] : activePanel[1];
    drawPanelInto(g_panelCanvasA, idx, sw - sbw, sh - Theme::TOPBAR_H, sbw, Theme::TOPBAR_H, g_lastPanelIdxA, g_lastDrawMsA);
  }

  drawTopBar();
  TextInput::draw(canvas, sw, sh);
  canvas.pushSprite(0, 0);

  // Delay adattivo (stesso schema di OLR_Suite_Tab5_RTOS.ino): dorme solo il
  // tempo che resta fino al budget di 20ms per questo giro.
  unsigned long loopElapsedMs = millis() - loopStartMs;
  if (loopElapsedMs < 20) delay(20 - loopElapsedMs);
}
