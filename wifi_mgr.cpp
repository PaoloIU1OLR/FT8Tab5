#include "wifi_mgr.h"
#include <WiFi.h>
#include <utility>
#include "espnow_loop_rotor.h"
// NON includere radio_icom705.h qui: le sue variabili di stato sono
// "static" (non "inline"), quindi un file .cpp separato come questo ne
// otterrebbe una copia indipendente, sempre ST_IDLE - non vedrebbe mai lo
// stato vero della radio aggiornato nel .ino. Lo stato della radio arriva
// da fuori (parametro radioBusy, calcolato nel .ino dove vive radioLink).

namespace WifiMgr {

// Costruisce, tra le reti visibili (risultato di una scansione già fatta),
// l'elenco degli slot noti presenti in cfg.wifi[], ordinato per segnale
// decrescente (stesso criterio della Cardputer: non solo "il migliore",
// tutti i candidati visibili, cosi' si puo' ritentare se il primo non
// risponde).
static int buildCandidates(int scanCount, const OlrConfig &cfg, int *outSlots, int cap) {
  int cand[OlrConfig::MAX_WIFI_SLOTS];
  int32_t rssi[OlrConfig::MAX_WIFI_SLOTS];
  int cc = 0;
  for (int s = 0; s < OlrConfig::MAX_WIFI_SLOTS; s++) {
    if (cfg.wifi[s].ssid.length() == 0) continue;
    int32_t best = -999;
    bool seen = false;
    for (int i = 0; i < scanCount; i++) {
      if (WiFi.SSID(i) == cfg.wifi[s].ssid && WiFi.RSSI(i) > best) { best = WiFi.RSSI(i); seen = true; }
    }
    if (!seen) continue;
    cand[cc] = s; rssi[cc] = best; cc++;
  }
  // bubble sort (cc <= MAX_WIFI_SLOTS = 4: non serve altro)
  for (int i = 0; i < cc - 1; i++)
    for (int j = 0; j < cc - 1 - i; j++)
      if (rssi[j] < rssi[j + 1]) { std::swap(rssi[j], rssi[j + 1]); std::swap(cand[j], cand[j + 1]); }
  int n = min(cc, cap);
  for (int i = 0; i < n; i++) outSlots[i] = cand[i];
  return n;
}

// Non toccare il WiFi se e' impegnato altrove ADESSO: un pannello Loop/
// Rotore/Satelliti aperto (screenActive(), vero solo mentre quel pannello
// e' a schermo - non "paired()", che resta vero anche a pannello chiuso,
// e non "initedFlag()", che resta vero per sempre dopo la prima
// inizializzazione: usare uno di quei due bloccherebbe il WiFi di casa
// per il resto della sessione, o anche solo all'avvio con un pairing
// salvato su SD, senza che l'ESP-NOW stia davvero scambiando nulla in
// quel momento) - o radio collegata alla propria rete (radioBusy, calcolato
// dal chiamante con Icom705Link::usesOwnWifiNetwork() - vedi radio_icom705_link.h).
static bool wifiFreeForMgr(bool radioBusy) {
  if (loopnow::screenActive() || rotornow::screenActive()) return false;
  if (radioBusy) return false;
  return true;
}

bool connectBestKnown(const OlrConfig &cfg, bool radioBusy, uint32_t perCandidateTimeoutMs) {
  if (!wifiFreeForMgr(radioBusy)) return false;
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks();
  if (n <= 0) return false;

  int slots[OlrConfig::MAX_WIFI_SLOTS];
  int cc = buildCandidates(n, cfg, slots, OlrConfig::MAX_WIFI_SLOTS);
  WiFi.scanDelete();
  if (cc == 0) return false;

  for (int k = 0; k < cc; k++) {
    const WifiSlot &w = cfg.wifi[slots[k]];
    WiFi.begin(w.ssid.c_str(), w.pass.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < perCandidateTimeoutMs) delay(100);
    if (WiFi.status() == WL_CONNECTED) return true;
  }
  return false;
}

// --- Riconnessione in background, non bloccante -----------------------
enum State : uint8_t { ST_IDLE = 0, ST_SCANNING, ST_CONNECTING };
static uint8_t  s_state = ST_IDLE;
static unsigned long s_stepStartMs = 0;
static int     s_cand[OlrConfig::MAX_WIFI_SLOTS];
static int     s_candCount = 0;
static int     s_candIdx = 0;
static const uint32_t SCAN_TIMEOUT_MS = 10000;
static const uint32_t CONNECT_TIMEOUT_MS = 6000;

bool isBusy() { return s_state != ST_IDLE; }

void requestReconnect(const OlrConfig &cfg, bool radioBusy) {
  (void) cfg;
  if (s_state != ST_IDLE) return;              // già in corso
  if (WiFi.status() == WL_CONNECTED) return;    // niente da fare
  if (!wifiFreeForMgr(radioBusy)) return;       // WiFi impegnato altrove
  WiFi.mode(WIFI_STA);
  WiFi.scanNetworks(true);                      // asincrona: non blocca
  s_state = ST_SCANNING;
  s_stepStartMs = millis();
}

static void beginConnect(const OlrConfig &cfg, int idx) {
  const WifiSlot &w = cfg.wifi[s_cand[idx]];
  WiFi.begin(w.ssid.c_str(), w.pass.c_str());
  s_candIdx = idx;
  s_stepStartMs = millis();
  s_state = ST_CONNECTING;
}

void poll(const OlrConfig &cfg, bool radioBusy) {
  if (s_state == ST_IDLE) return;

  // Sicurezza: se nel frattempo qualcosa ha preso il WiFi (es. si e'
  // aperto un pannello Loop/Rotore mentre si stava ritentando), si
  // abbandona subito il tentativo senza interferire.
  if (!wifiFreeForMgr(radioBusy)) { WiFi.scanDelete(); s_state = ST_IDLE; return; }

  if (s_state == ST_SCANNING) {
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) {
      if (millis() - s_stepStartMs > SCAN_TIMEOUT_MS) { WiFi.scanDelete(); s_state = ST_IDLE; }
      return;
    }
    if (n == WIFI_SCAN_FAILED || n <= 0) { WiFi.scanDelete(); s_state = ST_IDLE; return; }
    s_candCount = buildCandidates(n, cfg, s_cand, OlrConfig::MAX_WIFI_SLOTS);
    WiFi.scanDelete();
    if (s_candCount == 0) { s_state = ST_IDLE; return; }
    beginConnect(cfg, 0);
    return;
  }

  if (s_state == ST_CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) { s_state = ST_IDLE; return; }
    if (millis() - s_stepStartMs > CONNECT_TIMEOUT_MS) {
      int next = s_candIdx + 1;
      if (next >= s_candCount) { s_state = ST_IDLE; return; }
      beginConnect(cfg, next);
    }
    return;
  }
}

bool isConnected() { return WiFi.status() == WL_CONNECTED; }
String currentSsid() { return WiFi.SSID(); }
int8_t currentRssi() { return (int8_t) WiFi.RSSI(); }

} // namespace WifiMgr
