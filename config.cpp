#include "config.h"
#include <SD.h>
#include <stdio.h>
#include <string.h>

// File condiviso con la OLR Suite Cardputer / 705-Sat: stesso nome e stesse
// chiavi comuni (CALL, LOC, RMODE/RSSID/RWPASS/RIP/RUSER/RPASS/RCIV,
// CLHOST/CLPORT, BRIGHT, SLEEP, WIFIn_SSID/PASS), cosi' la stessa SD puo'
// passare da un dispositivo all'altro senza reimpostare nulla in comune.
// ROTATION_MODE e' una chiave solo del Tab5 (il Cardputer non ha rotazione
// touch): viene conservata come riga "sconosciuta" dal Cardputer e letta
// normalmente qui.
static const char *CONFIG_PATH_PRIMARY  = "/suite_config.txt";
static const char *CONFIG_PATH_FALLBACK = "/OLR_TAB5/config.txt"; // versioni Tab5 precedenti a v0.40

// Stesso formato MAC della Cardputer ("AA:BB:CC:DD:EE:FF"), per chiavi
// LOOPMAC/ROTORMAC leggibili/scrivibili da entrambi i firmware.
static String macToStr(const uint8_t *m) {
  char b[20];
  snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(b);
}
static bool strToMac(const char *s, uint8_t *m) {
  int v[6];
  if (sscanf(s, "%x:%x:%x:%x:%x:%x", v, v + 1, v + 2, v + 3, v + 4, v + 5) != 6) return false;
  for (int i = 0; i < 6; i++) m[i] = (uint8_t) v[i];
  return true;
}

static void applyKV(OlrConfig &cfg, const String &key, const String &val) {
  if (key == "CALL") cfg.callsign = val;
  else if (key == "LOC") cfg.locator = val;
  else if (key == "MYPOTA") cfg.myPota = val;   // v2.1x
  else if (key == "LOGACT") cfg.logActivation = val.toInt() != 0;   // v2.1x
  else if (key == "QRZUSER") cfg.qrzUser = val;   // v2.1x
  else if (key == "QRZPASS") cfg.qrzPass = val;   // v2.1x
  else if (key == "WIFI1_SSID") cfg.wifi[0].ssid = val;
  else if (key == "WIFI1_PASS") cfg.wifi[0].pass = val;
  else if (key == "WIFI2_SSID") cfg.wifi[1].ssid = val;
  else if (key == "WIFI2_PASS") cfg.wifi[1].pass = val;
  else if (key == "WIFI3_SSID") cfg.wifi[2].ssid = val;
  else if (key == "WIFI3_PASS") cfg.wifi[2].pass = val;
  else if (key == "WIFI4_SSID") cfg.wifi[3].ssid = val;
  else if (key == "WIFI4_PASS") cfg.wifi[3].pass = val;
  else if (key == "RTYPE") cfg.radioType = (uint8_t) constrain(val.toInt(), 0, 2);
  else if (key == "RMODE") cfg.radioMode = (uint8_t) constrain(val.toInt(), 0, 2);
  else if (key == "RSSID") cfg.radioSsid = val;
  else if (key == "RWPASS") cfg.radioWpass = val;
  else if (key == "RIP") cfg.radioIp = val;
  else if (key == "RUSER") cfg.radioUser = val;
  else if (key == "RPASS") cfg.radioPass = val;
  else if (key == "RCIV") { long a = strtol(val.c_str(), nullptr, 16); if (a > 0 && a < 0xE0) cfg.radioCivAddr = (uint8_t) a; }
  else if (key == "BRIGHT") cfg.brightness = (uint8_t) constrain(val.toInt(), 10, 255);
  else if (key == "SLEEP") cfg.standbySeconds = (uint16_t) max(0L, val.toInt());
  else if (key == "ROTATION_MODE") cfg.rotationMode = (uint8_t) constrain(val.toInt(), 0, 2);
  else if (key == "UTCOFFMIN") cfg.utcOffsetMin = (int16_t) constrain(val.toInt(), -12 * 60, 14 * 60);
  else if (key == "QTHALT") cfg.stationAltM = (int16_t) constrain(val.toInt(), -500, 9000);
  else if (key == "CONTEST") cfg.logContest = val.toInt() != 0;
  else if (key == "CONTESTSER") cfg.contestSerial = (int) constrain(val.toInt(), 1, 999);
  else if (key == "CLHOST") cfg.clusterHost = val;
  else if (key == "CLPORT") cfg.clusterPort = (uint16_t) constrain(val.toInt(), 1, 65535);
  else if (key == "LOGBACKURL") cfg.logBackupUrl = val;
  else if (key == "LOOPMAC") { uint8_t m[6]; if (strToMac(val.c_str(), m)) { memcpy(cfg.loopMac, m, 6); cfg.loopPaired = true; } }
  else if (key == "ROTORMAC") { uint8_t m[6]; if (strToMac(val.c_str(), m)) { memcpy(cfg.rotorMac, m, 6); cfg.rotorPaired = true; } }
  else if (key == "ROTORTRIM") cfg.rotorTrimDeciDeg = (int16_t) val.toInt();
  else if (key == "ROTORELTRIM") cfg.rotorElTrimDeciDeg = (int16_t) val.toInt();
  else if (key == "ROTORAZREV") cfg.rotorAzReverse = val.toInt() != 0;
  else if (key == "CWMODE") cfg.cwMode = (uint8_t) constrain(val.toInt(), 0, 3);
  else if (key == "CWKOCH") cfg.cwKochLevel = (int) constrain(val.toInt(), 2, 41);
  else if (key == "CWWPM") cfg.cwCharWpm = (int) constrain(val.toInt(), 5, 40);
  else if (key == "CWEFFWPM") cfg.cwEffWpm = (int) constrain(val.toInt(), 5, 40);
  else if (key == "CWVOL") cfg.cwVolume = (int) constrain(val.toInt(), 20, 255);
  else if (key == "CWCATS") cfg.cwCatMask = (uint8_t) constrain(val.toInt(), 0, 15);
  else if (key == "CWCUSTOMON") cfg.cwCustomOn = val.toInt() != 0;
  else if (key == "CWCUSTOM") cfg.cwCustomChars = val;
  else if (key == "CWDUR") cfg.cwDurationSec = (int) constrain(val.toInt(), 30, 600);
  else if (key == "CWAUTOSPD") cfg.cwAutoSpeed = val.toInt() != 0;
  else if (key == "CWKEYMODE") cfg.cwKeyMode = (uint8_t) constrain(val.toInt(), 0, 2);
  else if (key == "CWKEYSWAP") cfg.cwKeySwap = val.toInt() != 0;
  else if (key == "CLBANDF") cfg.clusterBandFilter = (int) max(0L, val.toInt());
  else if (key == "CLMODEF") cfg.clusterModeFilter = (int) max(0L, val.toInt());
  else if (key == "CLPOTAF") cfg.clusterPotaSotaOnly = val.toInt() != 0;
  else if (key == "SATFAVONLY") cfg.satFavOnly = val.toInt() != 0;
  else if (key == "LOOPSTEP") cfg.loopStepIdx = (int) constrain(val.toInt(), 0, 4);
  else if (key == "SIDEBARCOLL") cfg.sidebarCollapsed = val.toInt() != 0;
  else if (key == "SPLITPANEL") cfg.splitPanelOn = val.toInt() != 0;
  else {
    // chiave non riconosciuta da questo firmware (es. specifica della
    // Cardputer/705-Sat, o di un modulo Tab5 non ancora arrivato qui):
    // la conserviamo pari pari per non perdere dati dell'altro firmware.
    cfg.unknownLines.push_back(key + "=" + val);
  }
}

static bool loadFrom(const char *path, OlrConfig &cfg) {
  if (!SD.exists(path)) return false;
  File f = SD.open(path, FILE_READ);
  if (!f) return false;

  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line.startsWith("#")) continue;
    int eq = line.indexOf('=');
    if (eq < 0) { cfg.unknownLines.push_back(line); continue; }
    String key = line.substring(0, eq);
    String val = line.substring(eq + 1);
    key.trim();
    val.trim();
    applyKV(cfg, key, val);
  }
  f.close();
  cfg.loadedOk = true;
  return true;
}

bool configLoad(OlrConfig &cfg) {
  cfg = OlrConfig(); // reset
  if (loadFrom(CONFIG_PATH_PRIMARY, cfg)) return true;
  if (loadFrom(CONFIG_PATH_FALLBACK, cfg)) return true;
  // Nessun file: prima installazione. Nominativo/locator vuoti come da
  // convenzione OLR Suite (va dato vuoto a chi riceve il firmware).
  return false;
}

bool configSave(const OlrConfig &cfg) {
  // Non tocchiamo le chiavi che appartengono solo alla Cardputer/705-Sat
  // (CONTEST, KOCH, TXWPM, ecc.): se il file esiste già, le rileggiamo e le
  // riscriviamo intatte insieme alle righe sconosciute accumulate.
  String keep = "";
  for (auto &line : cfg.unknownLines) { keep += line; keep += '\n'; }

  const char *tmp = "/suite_config.tmp";
  SD.remove(tmp);
  File f = SD.open(tmp, FILE_WRITE);
  if (!f) return false;

  f.printf("CALL=%s\n", cfg.callsign.c_str());
  f.printf("LOC=%s\n", cfg.locator.c_str());
  f.printf("MYPOTA=%s\n", cfg.myPota.c_str());   // v2.1x
  f.printf("LOGACT=%d\n", cfg.logActivation ? 1 : 0);   // v2.1x
  f.printf("QRZUSER=%s\n", cfg.qrzUser.c_str());   // v2.1x
  f.printf("QRZPASS=%s\n", cfg.qrzPass.c_str());   // v2.1x
  for (int i = 0; i < OlrConfig::MAX_WIFI_SLOTS; i++) {
    f.printf("WIFI%d_SSID=%s\n", i + 1, cfg.wifi[i].ssid.c_str());
    f.printf("WIFI%d_PASS=%s\n", i + 1, cfg.wifi[i].pass.c_str());
  }
  f.printf("RTYPE=%u\n", cfg.radioType);
  f.printf("RMODE=%u\n", cfg.radioMode);
  f.printf("RSSID=%s\n", cfg.radioSsid.c_str());
  f.printf("RWPASS=%s\n", cfg.radioWpass.c_str());
  f.printf("RIP=%s\n", cfg.radioIp.c_str());
  f.printf("RUSER=%s\n", cfg.radioUser.c_str());
  f.printf("RPASS=%s\n", cfg.radioPass.c_str());
  f.printf("RCIV=%02X\n", cfg.radioCivAddr);
  f.printf("BRIGHT=%u\n", cfg.brightness);
  f.printf("SLEEP=%u\n", cfg.standbySeconds);
  f.printf("ROTATION_MODE=%u\n", cfg.rotationMode);
  f.printf("UTCOFFMIN=%d\n", cfg.utcOffsetMin);
  f.printf("QTHALT=%d\n", cfg.stationAltM);
  f.printf("CONTEST=%d\n", cfg.logContest ? 1 : 0);
  f.printf("CONTESTSER=%d\n", cfg.contestSerial);
  f.printf("CLHOST=%s\n", cfg.clusterHost.c_str());
  f.printf("CLPORT=%u\n", cfg.clusterPort);
  f.printf("LOGBACKURL=%s\n", cfg.logBackupUrl.c_str());
  if (cfg.loopPaired) f.printf("LOOPMAC=%s\n", macToStr(cfg.loopMac).c_str());
  if (cfg.rotorPaired) f.printf("ROTORMAC=%s\n", macToStr(cfg.rotorMac).c_str());
  f.printf("ROTORTRIM=%d\n", cfg.rotorTrimDeciDeg);
  f.printf("ROTORELTRIM=%d\n", cfg.rotorElTrimDeciDeg);
  f.printf("ROTORAZREV=%d\n", cfg.rotorAzReverse ? 1 : 0);

  // v2.04: impostazioni dei pannelli (vedi commento in config.h)
  f.printf("CWMODE=%u\n", cfg.cwMode);
  f.printf("CWKOCH=%d\n", cfg.cwKochLevel);
  f.printf("CWWPM=%d\n", cfg.cwCharWpm);
  f.printf("CWEFFWPM=%d\n", cfg.cwEffWpm);
  f.printf("CWVOL=%d\n", cfg.cwVolume);
  f.printf("CWCATS=%u\n", cfg.cwCatMask);
  f.printf("CWCUSTOMON=%d\n", cfg.cwCustomOn ? 1 : 0);
  f.printf("CWCUSTOM=%s\n", cfg.cwCustomChars.c_str());
  f.printf("CWDUR=%d\n", cfg.cwDurationSec);
  f.printf("CWAUTOSPD=%d\n", cfg.cwAutoSpeed ? 1 : 0);
  f.printf("CWKEYMODE=%u\n", cfg.cwKeyMode);
  f.printf("CWKEYSWAP=%d\n", cfg.cwKeySwap ? 1 : 0);
  f.printf("CLBANDF=%d\n", cfg.clusterBandFilter);
  f.printf("CLMODEF=%d\n", cfg.clusterModeFilter);
  f.printf("CLPOTAF=%d\n", cfg.clusterPotaSotaOnly ? 1 : 0);
  f.printf("SATFAVONLY=%d\n", cfg.satFavOnly ? 1 : 0);
  f.printf("LOOPSTEP=%d\n", cfg.loopStepIdx);
  f.printf("SIDEBARCOLL=%d\n", cfg.sidebarCollapsed ? 1 : 0);
  f.printf("SPLITPANEL=%d\n", cfg.splitPanelOn ? 1 : 0);

  // Righe non riconosciute (chiavi di altri firmware/moduli): riscritte
  // intatte, cosi' la SD resta compatibile anche con l'altro dispositivo.
  f.print(keep);

  f.close();
  SD.remove(CONFIG_PATH_PRIMARY);
  SD.rename(tmp, CONFIG_PATH_PRIMARY);
  return true;
}
