// radio_icom705.h - collegamento all'Icom IC-705, PORTATO dalla OLR Suite
// Cardputer v2.8 dell'utente (file icom705.h, già verificato e funzionante
// su hardware reale sia in WiFi modo AP sia - a quanto riferito - in USB).
//
// Questo file e' quasi identico all'originale: la logica (protocollo di
// rete Icom via UDP 50001/50002/50003, e USB Host CDC-ACM per il CI-V via
// cavo) non usa nessuna API specifica M5Stack/Cardputer - e' Arduino-ESP32
// "puro" (WiFi.h, lwip, freertos, usb_host.h), quindi dovrebbe comportarsi
// allo stesso modo sul Tab5 (ESP32-P4). Differenze rispetto all'originale:
//
//  1) tolto tutto cio' che era specifico del Cardputer (niente, in realta':
//     il file originale non usava M5.* da nessuna parte);
//  2) la sezione "DIAGNOSTICA USB" che legge i registri hardware grezzi
//     (USB_DWC.gotgctl_reg / hprt_reg) e' SCRITTA PER IL CONTROLLORE
//     DELL'ESP32-S3 del Cardputer. L'ESP32-P4 del Tab5 ha un controllore
//     USB diverso (High-Speed, confermato funzionante da altri progetti
//     come OrcSDR che usano l'USB Host nativo del P4 per periferiche vere)
//     e la struct dei registri a basso livello potrebbe chiamarsi o essere
//     disposta diversamente. Per non rischiare un errore di compilazione
//     su un dettaglio puramente diagnostico (non serve per parlare con la
//     radio), quella lettura e' disattivata di default sul P4 - vedi
//     ICOM705_HAVE_USB_DWC_REGS piu' sotto. *** DA VERIFICARE quando arriva
//     l'hardware: se serve la diagnostica USB a basso livello, bisogna
//     controllare il nome/contenuto della struct registri per il P4. ***
//  3) tutto il resto (protocollo WiFi, parsing USB CDC-ACM, framing CI-V)
//     e' lasciato IDENTICO all'originale perche' gia' testato dall'utente.
#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <lwip/sockets.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "usb/usb_host.h"

// Diagnostica USB a basso livello (registri hardware): verificata solo su
// ESP32-S3 (Cardputer). Sul Tab5 (ESP32-P4) resta spenta finche' non si
// controlla il nome della struct dei registri sul chip vero.
#ifndef ICOM705_HAVE_USB_DWC_REGS
  #if CONFIG_IDF_TARGET_ESP32S2 || CONFIG_IDF_TARGET_ESP32S3
    #define ICOM705_HAVE_USB_DWC_REGS 1
  #else
    #define ICOM705_HAVE_USB_DWC_REGS 0
  #endif
#endif
#if ICOM705_HAVE_USB_DWC_REGS
  #include "soc/usb_dwc_struct.h"
  #include "esp_intr_alloc.h"
#else
  #include "esp_intr_alloc.h"
#endif

namespace icom705 {

enum Mode { MODE_AP = 0, MODE_NET = 1, MODE_USB = 2 };

enum State {
    ST_IDLE = 0, ST_WIFI, ST_HANDSHAKE, ST_LOGIN, ST_AUTH, ST_OPEN, ST_CIV,
    ST_READY,                 // collegato: il CI-V funziona
    ST_ERROR
};

enum Err {
    E_NONE = 0, E_NO_SSID, E_WIFI, E_NO_IP, E_SOCKET, E_NO_REPLY, E_LOGIN_TO, E_BAD_AUTH,
    E_BUSY, E_AUTH_TO, E_OPEN_TO, E_CIV_HS, E_LOST, E_USB, E_NO_USER,
    E_USB_INSTALL, E_USB_NODEV, E_USB_NOTCDC, E_USB_SETUP
};

struct Config {
    uint8_t mode;
    char ssid[33];            // rete creata dal 705 (modo AP)
    char wpass[64];
    char ip[16];              // indirizzo della radio (vuoto = automatico nel modo AP)
    char user[17];            // Network User1 del 705
    char pass[17];
    uint8_t audio;            // 1 = apre anche l'audio di ricezione (CW Assist); 0 = solo CI-V
};

typedef void (*AudioSink)(const int16_t* pcm48k, int n);

// ---------------------------------------------------------------------------
//  Stato condiviso tra il compito di rete e il programma
// ---------------------------------------------------------------------------
static volatile int  g_state = ST_IDLE;
static volatile int  g_err = E_NONE;
static volatile bool g_stop = false;
static char          g_radioName[17] = "";
static Config        g_cfg;
static TaskHandle_t  g_task = nullptr;
static QueueHandle_t g_txq = nullptr, g_rxq = nullptr;
static const int     CIV_MAX = 64;  // alzato da 40 a 64 (v1.06): margine per i
                                     // singoli pacchetti scope via USB (27 00,
                                     // vedi blocco SCOPE/WATERFALL piu' sotto) -
                                     // i comandi normali restano piccoli (<=12 byte)
static volatile uint32_t g_rxFrames = 0;
static const char*       g_appName = "OLR Suite Tab5";   // nome mostrato dalla radio (max 16)
// audio
static AudioSink         g_audioSink = nullptr;
static volatile bool     g_audReady = false;     // sessione audio pronta
static volatile uint32_t g_audPkts = 0, g_audBytes = 0, g_audLastMs = 0;

// ---------------------------------------------------------------------------
//  Codifica di utente e password (tabella del protocollo Icom)
// ---------------------------------------------------------------------------
static const uint8_t k_passcode[95] = {
    0x47, 0x5d, 0x4c, 0x42, 0x66, 0x20, 0x23, 0x46, 0x4e, 0x57, 0x45, 0x3d, 0x67, 0x76, 0x60, 0x41,
    0x62, 0x39, 0x59, 0x2d, 0x68, 0x7e, 0x7c, 0x65, 0x7d, 0x49, 0x29, 0x72, 0x73, 0x78, 0x21, 0x6e,
    0x5a, 0x5e, 0x4a, 0x3e, 0x71, 0x2c, 0x2a, 0x54, 0x3c, 0x3a, 0x63, 0x4f, 0x43, 0x75, 0x27, 0x79,
    0x5b, 0x35, 0x70, 0x48, 0x6b, 0x56, 0x6f, 0x34, 0x32, 0x6c, 0x30, 0x61, 0x6d, 0x7b, 0x2f, 0x4b,
    0x64, 0x38, 0x2b, 0x2e, 0x50, 0x40, 0x3f, 0x55, 0x33, 0x37, 0x25, 0x77, 0x24, 0x26, 0x74, 0x6a,
    0x28, 0x53, 0x4d, 0x69, 0x22, 0x5c, 0x44, 0x31, 0x36, 0x58, 0x3b, 0x7a, 0x51, 0x5f, 0x52,
};

static void passcode(const char* s, uint8_t out[16]) {
    memset(out, 0, 16);
    size_t n = strlen(s);
    if (n > 16) n = 16;
    for (size_t i = 0; i < n; ++i) {
        int p = (uint8_t)s[i] + (int)i;
        if (p > 126) p = 32 + (p % 127);
        if (p < 32) p = 32;
        out[i] = k_passcode[p - 32];
    }
}

static inline void putBE32(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static inline uint32_t getBE32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline uint16_t getBE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }

// ---------------------------------------------------------------------------
//  Sessione UDP (una per il controllo, una per il CI-V)
// ---------------------------------------------------------------------------
struct Sess { int sock = -1; uint32_t lsid = 0, rsid = 0; uint16_t seq = 1; };
static Sess s_ctrl, s_ser, s_aud;
static uint16_t s_audLocal = 0, s_audRemote = 0;
static uint8_t  s_audBu = 0;                 // 0 niente, 1 attesa "ci sono", 2 attesa "pronto"
static uint32_t s_audBuLast = 0;
static uint8_t  s_authId[6];
static uint16_t s_authSeq = 0, s_serSeq = 0;
static uint8_t  s_guid[16];
static bool     s_haveGuid = false;
static uint32_t s_lastCtrlRx = 0, s_lastSerRx = 0, s_lastTx = 0;

static uint32_t localIpNum() {
    IPAddress ip = WiFi.localIP();
    return ((uint32_t)ip[0] << 24) | ((uint32_t)ip[1] << 16) | ((uint32_t)ip[2] << 8) | ip[3];
}

static bool sessOpen(Sess& s, uint32_t ipNet, uint16_t lport, uint16_t rport) {
    s.sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s.sock < 0) return false;
    int reuse = 1;
    setsockopt(s.sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in local = {};
    local.sin_family = AF_INET;
    local.sin_port = htons(lport);
    local.sin_addr.s_addr = INADDR_ANY;
    if (bind(s.sock, (struct sockaddr*)&local, sizeof(local)) < 0) { close(s.sock); s.sock = -1; return false; }
    struct sockaddr_in dest = {};
    dest.sin_family = AF_INET;
    dest.sin_addr.s_addr = ipNet;
    dest.sin_port = htons(rport);
    if (connect(s.sock, (struct sockaddr*)&dest, sizeof(dest)) < 0) { close(s.sock); s.sock = -1; return false; }
    s.lsid = (localIpNum() << 16) | (uint32_t)lport;      // come nel riferimento (troncamento a 32 bit voluto)
    s.rsid = 0;
    s.seq = 1;
    return true;
}

static void sessClose(Sess& s) { if (s.sock >= 0) { close(s.sock); s.sock = -1; } }

static int recvT(int sock, uint8_t* buf, size_t len, int ms) {
    uint32_t t0 = millis();
    for (;;) {
        int n = recv(sock, buf, len, MSG_DONTWAIT);
        if (n >= 0) return n;
        if (errno != EWOULDBLOCK && errno != EAGAIN) return -1;
        if ((int)(millis() - t0) >= ms) return -1;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void sendRaw(Sess& s, const uint8_t* d, size_t len) { send(s.sock, d, len, 0); }

static void sendTracked(Sess& s, uint8_t* d, size_t len) {
    uint16_t q = s.seq++;
    d[6] = q & 0xFF; d[7] = q >> 8;
    sendRaw(s, d, len);
}

static bool isPkt7(const uint8_t* r, int n) { return n == 21 && memcmp(r + 1, "\x00\x00\x00\x07\x00", 5) == 0; }

static void pkt7Reply(Sess& s, const uint8_t* id4, uint16_t seq) {
    uint8_t d[21] = {0x15, 0, 0, 0, 0x07, 0, (uint8_t)(seq & 0xFF), (uint8_t)(seq >> 8)};
    putBE32(d + 8, s.lsid); putBE32(d + 12, s.rsid);
    d[16] = 0x01;
    memcpy(d + 17, id4, 4);
    sendRaw(s, d, sizeof(d));
}

static void pkt7Ping(Sess& s, uint16_t seq) {
    uint8_t d[21] = {0x15, 0, 0, 0, 0x07, 0, (uint8_t)(seq & 0xFF), (uint8_t)(seq >> 8)};
    putBE32(d + 8, s.lsid); putBE32(d + 12, s.rsid);
    d[16] = 0x00; d[17] = (uint8_t)esp_random(); d[20] = 0x06;
    sendRaw(s, d, sizeof(d));
}

static void pkt0Idle(Sess& s) {
    uint8_t d[16] = {0x10, 0, 0, 0, 0, 0, 0, 0};
    putBE32(d + 8, s.lsid); putBE32(d + 12, s.rsid);
    sendTracked(s, d, sizeof(d));
}

static void pkt0IdleAt(Sess& s, uint16_t seq) {
    uint8_t d[16] = {0x10, 0, 0, 0, 0, 0, (uint8_t)(seq & 0xFF), (uint8_t)(seq >> 8)};
    putBE32(d + 8, s.lsid); putBE32(d + 12, s.rsid);
    sendRaw(s, d, sizeof(d)); sendRaw(s, d, sizeof(d));
}

static void sendDisconnect(Sess& s) {
    if (s.sock < 0) return;
    uint8_t d[16] = {0x10, 0, 0, 0, 0x05, 0, 0, 0};
    putBE32(d + 8, s.lsid); putBE32(d + 12, s.rsid);
    for (int i = 0; i < 3; i++) sendRaw(s, d, sizeof(d));
}

// risponde ai ping della radio anche durante il login (altrimenti la radio abbandona)
static void serviceIncidental(Sess& s, const uint8_t* r, int n) {
    if (!isPkt7(r, n)) return;
    uint16_t seq = r[6] | (r[7] << 8);
    if (r[16] == 0x00) pkt7Reply(s, r + 17, seq);
}

// i "dati della radio" (168 byte) contengono il suo identificativo e il nome del modello
static void grabCaps(const uint8_t* r, int n) {
    if (n != 168) return;
    memcpy(s_guid, r + 0x42, 16);
    s_haveGuid = true;
    char nm[17];
    memcpy(nm, r + 0x52, 16);
    nm[16] = 0;
    for (int i = 0; i < 16; i++) if (nm[i] && (nm[i] < 32 || nm[i] > 126)) nm[i] = 0;
    if (nm[0]) strcpy(g_radioName, nm);
}

// "sei li'?" / "sei pronto?": identico su ogni sessione
static bool handshake(Sess& s) {
    uint8_t p3[16] = {0x10, 0, 0, 0, 0x03, 0, 0, 0};
    putBE32(p3 + 8, s.lsid); putBE32(p3 + 12, s.rsid);
    uint8_t rx[256];
    bool ok = false;
    for (int t = 0; t < 8 && !ok && !g_stop; t++) {
        sendRaw(s, p3, 16); sendRaw(s, p3, 16);
        int n = recvT(s.sock, rx, sizeof(rx), 1000);
        if (n > 0) serviceIncidental(s, rx, n);
        if (n == 16 && memcmp(rx, "\x10\x00\x00\x00\x04\x00\x00\x00", 8) == 0) { s.rsid = getBE32(rx + 8); ok = true; }
    }
    if (!ok) return false;
    uint8_t p6[16] = {0x10, 0, 0, 0, 0x06, 0, 0x01, 0};
    putBE32(p6 + 8, s.lsid); putBE32(p6 + 12, s.rsid);
    for (int t = 0; t < 8 && !g_stop; t++) {
        sendRaw(s, p6, 16); sendRaw(s, p6, 16);
        int n = recvT(s.sock, rx, sizeof(rx), 1000);
        if (n > 0) serviceIncidental(s, rx, n);
        if (n == 16 && memcmp(rx, "\x10\x00\x00\x00\x06\x00\x01\x00", 8) == 0) return true;
    }
    return false;
}

static void buildLogin(uint8_t out[128]) {
    memset(out, 0, 128);
    out[0] = 0x80;
    putBE32(out + 8, s_ctrl.lsid); putBE32(out + 12, s_ctrl.rsid);
    out[19] = 0x70; out[20] = 0x01;
    out[22] = s_authSeq >> 8; out[23] = s_authSeq & 0xFF;
    s_authSeq++;
    out[26] = (uint8_t)esp_random(); out[27] = (uint8_t)esp_random();
    uint8_t u[16], p[16];
    passcode(g_cfg.user, u);
    passcode(g_cfg.pass, p);
    memcpy(out + 64, u, 16);
    memcpy(out + 80, p, 16);
    memcpy(out + 96, g_appName, strnlen(g_appName, 16));   // nome che compare sulla radio
}

static void buildAuth(uint8_t out[64], uint8_t magic) {
    memset(out, 0, 64);
    out[0] = 0x40;
    putBE32(out + 8, s_ctrl.lsid); putBE32(out + 12, s_ctrl.rsid);
    out[19] = 0x30; out[20] = 0x01; out[21] = magic;
    out[22] = s_authSeq >> 8; out[23] = s_authSeq & 0xFF;
    s_authSeq++;
    memcpy(out + 26, s_authId, 6);
    out[36] = 0x07; out[37] = 0x98;
}

static void buildOpen(uint8_t out[144], uint16_t civPort, uint16_t audioPort) {
    memset(out, 0, 144);
    out[0] = 0x90;
    putBE32(out + 8, s_ctrl.lsid); putBE32(out + 12, s_ctrl.rsid);
    out[19] = 0x80; out[20] = 0x01; out[21] = 0x03;
    out[22] = s_authSeq >> 8; out[23] = s_authSeq & 0xFF;
    s_authSeq++;
    memcpy(out + 26, s_authId, 6);
    if (s_haveGuid) memcpy(out + 32, s_guid, 16);       // identificativo della radio (dai suoi dati)
    else {                                              // ripiego: nel modo AP il MAC della radio e' il BSSID
        out[39] = 0x10; out[40] = 0x80;
        uint8_t* b = WiFi.BSSID();
        if (b) memcpy(out + 42, b, 6);
    }
    memcpy(out + 64, g_radioName[0] ? g_radioName : "IC-705", strlen(g_radioName[0] ? g_radioName : "IC-705"));
    uint8_t u[16];
    passcode(g_cfg.user, u);
    memcpy(out + 96, u, 16);
    out[112] = 0x01; out[113] = 0x01; out[114] = 0x04; out[115] = 0x04;
    out[118] = 48000 >> 8; out[119] = 48000 & 0xFF;
    out[122] = 48000 >> 8; out[123] = 48000 & 0xFF;
    out[126] = civPort >> 8; out[127] = civPort & 0xFF;
    out[130] = audioPort >> 8; out[131] = audioPort & 0xFF;
    out[134] = 0x00; out[135] = 0x96;
    out[136] = 0x01;
}

static void serialOpenClose(bool closeIt) {
    uint8_t d[22] = {0x16, 0, 0, 0, 0, 0, 0, 0};
    putBE32(d + 8, s_ser.lsid); putBE32(d + 12, s_ser.rsid);
    d[16] = 0xc0; d[17] = 0x01; d[18] = 0x00;
    d[19] = s_serSeq >> 8; d[20] = s_serSeq & 0xFF;
    d[21] = closeIt ? 0x00 : 0x05;
    s_serSeq++;
    sendTracked(s_ser, d, sizeof(d));
}

static void serialSendCiv(const uint8_t* f, uint8_t len) {
    uint8_t d[21 + CIV_MAX];
    d[0] = 0x15 + len;
    memset(d + 1, 0, 7);
    putBE32(d + 8, s_ser.lsid); putBE32(d + 12, s_ser.rsid);
    d[16] = 0xc1; d[17] = len; d[18] = 0x00;
    d[19] = s_serSeq >> 8; d[20] = s_serSeq & 0xFF;
    s_serSeq++;
    memcpy(d + 21, f, len);
    sendTracked(s_ser, d, 21 + len);
}

static void fail(int e) { g_err = e; g_state = ST_ERROR; }

// ---------------------------------------------------------------------------
//  Collegamento completo (WiFi + login + apertura del CI-V)
// ---------------------------------------------------------------------------
static bool doConnect() {
    // ---- WiFi
    g_state = ST_WIFI;
    if (WiFi.status() != WL_CONNECTED || (g_cfg.mode == MODE_AP && WiFi.SSID() != String(g_cfg.ssid))) {
        if (g_cfg.mode == MODE_NET) { fail(E_WIFI); return false; }      // nel modo rete il WiFi lo apre il programma
        WiFi.disconnect(true);
        vTaskDelay(pdMS_TO_TICKS(100));
        WiFi.mode(WIFI_STA);
        WiFi.begin(g_cfg.ssid, g_cfg.wpass);
        uint32_t t0 = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000 && !g_stop) vTaskDelay(pdMS_TO_TICKS(100));
        if (WiFi.status() != WL_CONNECTED) { fail(E_WIFI); return false; }
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    IPAddress rip;
    if (g_cfg.ip[0]) { if (!rip.fromString(g_cfg.ip)) { fail(E_NO_IP); return false; } }
    else if (g_cfg.mode == MODE_AP) rip = WiFi.gatewayIP();             // nel modo AP la radio e' il "router"
    else { fail(E_NO_IP); return false; }
    uint32_t ipNet = (uint32_t)rip[0] | ((uint32_t)rip[1] << 8) | ((uint32_t)rip[2] << 16) | ((uint32_t)rip[3] << 24);   // ordine di rete

    // ---- sessione di controllo (porta 50001)
    g_state = ST_HANDSHAKE;
    s_haveGuid = false;
    g_radioName[0] = 0;
    s_authSeq = 0; s_serSeq = 0;
    uint16_t ctrlPort = 45000 + (esp_random() % 15000);
    if (!sessOpen(s_ctrl, ipNet, ctrlPort, 50001)) { fail(E_SOCKET); return false; }
    if (!handshake(s_ctrl)) { fail(E_NO_REPLY); return false; }

    // ---- login con utente e password
    g_state = ST_LOGIN;
    uint8_t login[128], rx[256];
    buildLogin(login);
    bool gotLogin = false;
    for (int t = 0; t < 6 && !gotLogin && !g_stop; t++) {
        sendTracked(s_ctrl, login, sizeof(login));
        uint32_t t0 = millis();
        while (!gotLogin && millis() - t0 < 1000) {
            int n = recvT(s_ctrl.sock, rx, sizeof(rx), 200);
            if (n > 0) { serviceIncidental(s_ctrl, rx, n); grabCaps(rx, n); }
            if (n == 96 && memcmp(rx, "\x60\x00\x00\x00\x00\x00", 6) == 0) gotLogin = true;
        }
    }
    if (!gotLogin) { fail(E_LOGIN_TO); return false; }
    if (memcmp(rx + 48, "\xff\xff\xff\xfe", 4) == 0) { fail(E_BAD_AUTH); return false; }
    memcpy(s_authId, rx + 26, 6);

    // ---- token: inviato una sola volta, poi si attende il via libera della radio
    g_state = ST_AUTH;
    uint8_t auth[64];
    buildAuth(auth, 0x02);
    sendTracked(s_ctrl, auth, sizeof(auth));
    bool go = false, busy = false;
    uint32_t t0 = millis();
    while (!go && millis() - t0 < 3000 && !g_stop) {
        int n = recvT(s_ctrl.sock, rx, sizeof(rx), 200);
        if (n <= 0) continue;
        serviceIncidental(s_ctrl, rx, n);
        grabCaps(rx, n);
        if (n == 144 && rx[0] == 0x90 && rx[20] == 0x03 && rx[21] == 0x00) {
            if (getBE32(rx + 96) == 0) go = true; else busy = true;
        }
    }
    if (!go) { fail(busy ? E_BUSY : E_AUTH_TO); return false; }

    // ---- apertura del canale CI-V
    g_state = ST_OPEN;
    uint16_t civPort = 51000 + (esp_random() % 8000);
    uint16_t audioPort = 59000 + (esp_random() % 500);
    uint8_t req[144];
    buildOpen(req, civPort, audioPort);
    sendTracked(s_ctrl, req, sizeof(req));
    uint16_t gotCiv = 0;
    t0 = millis();
    while (!gotCiv && millis() - t0 < 3000 && !g_stop) {
        int n = recvT(s_ctrl.sock, rx, sizeof(rx), 200);
        if (n <= 0) continue;
        serviceIncidental(s_ctrl, rx, n);
        if (n == 80 && rx[0] == 0x50 && !(rx[4] == 0x01 && rx[5] == 0x00) && getBE32(rx + 0x30) == 0 && rx[0x40] != 0x01) {
            s_ctrl.rsid = getBE32(rx + 8);
            s_ctrl.lsid = getBE32(rx + 12);
            memcpy(s_authId, rx + 26, 6);
            gotCiv = getBE16(rx + 0x42);
            s_audRemote = getBE16(rx + 0x46);
        }
    }
    if (!gotCiv) { fail(E_OPEN_TO); return false; }
    s_audLocal = audioPort;

    // ---- sessione CI-V
    g_state = ST_CIV;
    if (!sessOpen(s_ser, ipNet, civPort, gotCiv)) { fail(E_SOCKET); return false; }
    if (!handshake(s_ser)) { fail(E_CIV_HS); return false; }
    serialOpenClose(false);

    // ---- sessione audio (non indispensabile: se la radio tarda si riprova dal ciclo principale)
    g_audReady = false;
    s_audBu = 0;
    if (g_cfg.audio && s_audRemote) {
        if (sessOpen(s_aud, ipNet, s_audLocal, s_audRemote)) {
            uint8_t p3[16] = {0x10, 0, 0, 0, 0x03, 0, 0, 0};
            putBE32(p3 + 8, s_aud.lsid); putBE32(p3 + 12, s_aud.rsid);
            bool there = false;
            for (int t = 0; t < 2 && !there && !g_stop; t++) {
                sendRaw(s_aud, p3, 16); sendRaw(s_aud, p3, 16);
                int n = recvT(s_aud.sock, rx, sizeof(rx), 600);
                if (n > 0) serviceIncidental(s_aud, rx, n);
                if (n == 16 && memcmp(rx, "\x10\x00\x00\x00\x04\x00\x00\x00", 8) == 0) { s_aud.rsid = getBE32(rx + 8); there = true; }
            }
            if (there) {
                uint8_t p6[16] = {0x10, 0, 0, 0, 0x06, 0, 0x01, 0};
                putBE32(p6 + 8, s_aud.lsid); putBE32(p6 + 12, s_aud.rsid);
                for (int t = 0; t < 2 && !g_audReady && !g_stop; t++) {
                    sendRaw(s_aud, p6, 16); sendRaw(s_aud, p6, 16);
                    int n = recvT(s_aud.sock, rx, sizeof(rx), 600);
                    if (n > 0) serviceIncidental(s_aud, rx, n);
                    if (n == 16 && memcmp(rx, "\x10\x00\x00\x00\x06\x00\x01\x00", 8) == 0) g_audReady = true;
                }
                if (!g_audReady) s_audBu = 2;
            } else s_audBu = 1;
            s_audBuLast = 0;
        }
    }
    s_lastCtrlRx = s_lastSerRx = millis();
    g_state = ST_READY;
    return true;
}

static void teardown(bool graceful) {
    if (graceful && s_ctrl.sock >= 0) {
        uint8_t tok[64];
        buildAuth(tok, 0x01);                             // restituisce il token: la radio si libera subito
        sendTracked(s_ctrl, tok, sizeof(tok));
        vTaskDelay(pdMS_TO_TICKS(30));
        if (s_ser.sock >= 0) serialOpenClose(true);
    }
    sendDisconnect(s_aud);
    sendDisconnect(s_ser);
    sendDisconnect(s_ctrl);
    vTaskDelay(pdMS_TO_TICKS(60));
    sessClose(s_aud);
    sessClose(s_ser);
    sessClose(s_ctrl);
    g_audReady = false;
    s_audBu = 0;
}

// pacchetti sulla sessione audio
static void handleAudioRx(const uint8_t* r, int n) {
    if (!g_audReady && s_audBu && n == 16) {               // risposte in ritardo all'avvio dell'audio
        if (s_audBu == 1 && memcmp(r, "\x10\x00\x00\x00\x04\x00\x00\x00", 8) == 0) { s_aud.rsid = getBE32(r + 8); s_audBu = 2; s_audBuLast = 0; return; }
        if (s_audBu == 2 && memcmp(r, "\x10\x00\x00\x00\x06\x00\x01\x00", 8) == 0) { g_audReady = true; s_audBu = 0; return; }
    }
    if (isPkt7(r, n)) { if (r[16] == 0x00) pkt7Reply(s_aud, r + 17, r[6] | (r[7] << 8)); return; }
    if (n >= 16 && memcmp(r, "\x10\x00\x00\x00\x01\x00", 6) == 0) { pkt0IdleAt(s_aud, r[6] | (r[7] << 8)); return; }
    if (n >= 0x20) {
        uint16_t type = (uint16_t)r[4] | ((uint16_t)r[5] << 8);
        if (type == 0x01) return;
        int len = n - 24;
        if (len < 2) return;
        g_audPkts = g_audPkts + 1;
        g_audBytes = g_audBytes + len;
        g_audLastMs = millis();
        if (g_audioSink) {
            static int16_t pcm[800];
            int ns = len / 2;
            if (ns > 800) ns = 800;
            const uint8_t* p = r + 24;
            for (int i = 0; i < ns; i++) pcm[i] = (int16_t)(p[2 * i] | (p[2 * i + 1] << 8));   // little-endian
            g_audioSink(pcm, ns);
        }
    }
}

// ---------------------------------------------------------------------------
// FT8Tab5 (02/12/2026): invio PCM verso la radio via rete (direzione TX,
// simmetrica a handleAudioRx() sopra) - serve per trasmettere FT8 quando il
// 705 e' collegato in WiFi (modo AP o Rete), senza bisogno di un cavo audio
// esterno (vedi ft8_tx_audio.h per chi la chiama).
//
// Formato pacchetto, stessa intestazione a 24 byte gia' vista sopra in
// ricezione, con i campi [16:24] usati solo in uscita (in ricezione non
// servivano) - NON indovinato: documentato dal protocollo del progetto
// open-source wfview (packettypes.h, struct audio_packet, AUDIO_SIZE=0x18)
// e confermato indipendentemente nel sorgente di hamrec/cp705
// (ic705_netctrl.cpp::audio_send_pcm_now, stesso protocollo WLAN Icom):
//   [0:4]   lunghezza totale del pacchetto (LE32, qui bastano i primi 2 byte)
//   [4:6]   tipo (LE16) - 0 per i dati audio veri (handleAudioRx() sopra
//           scarta solo il tipo 1, quindi 0 e' la scelta giusta)
//   [6:8]   seq "esterno" (LE16) - stessa convenzione di sendTracked(),
//           usata da tutte le altre sessioni di questo file
//   [8:12]  lsid (BE32) - s_aud.lsid
//   [12:16] rsid (BE32) - s_aud.rsid
//   [16:18] ident (LE16) - 0x0080 nel caso normale, 0x9781 se il payload e'
//           esattamente 0xa0 byte (caso speciale di wfview - mai atteso dai
//           nostri blocchi GFSK, riportato solo per fedelta' al protocollo)
//   [18:20] sequenza audio "interna" (BE16), contatore separato dal seq
//           esterno sopra, dedicato solo al flusso audio
//   [20:22] non usato (zero)
//   [22:24] lunghezza payload (BE16)
//   [24:]   campioni PCM16 little-endian, mono, 48 kHz (stesso formato gia'
//           usato in ricezione da handleAudioRx())
//
// *** DA VERIFICARE SU HARDWARE REALE *** (nessun 705 disponibile qui):
//  - il formato dei byte [16:24] non e' mai stato provato in uscita da
//    questo progetto, solo riportato da due fonti indipendenti concordanti;
//  - il RITMO di invio: qui e' chiamata da ft8_tx_audio.h a cadenza del
//    loop() principale (~20ms), non da un task dedicato scandito esattamente
//    a 48kHz come fa cp705 apposta per evitare "pompaggio" della portante -
//    FT8 dovrebbe tollerare qualche ms di irregolarita' (simboli da 160ms,
//    molto piu' permissivi di un tono CW continuo), ma va ascoltato il
//    segnale trasmesso per esserne sicuri.
// ---------------------------------------------------------------------------
static uint16_t s_audioTxSeq = 0;

static bool audioTxReady() { return g_audReady && s_aud.sock >= 0; }

static bool sendAudioPcm(const int16_t* pcm, int nSamples) {
    if (!audioTxReady() || nSamples <= 0) return false;
    const int kMaxSamplesPerPkt = 240;  // 480 byte payload: prudente sotto il
                                        // limite di 1024 byte usato da cp705/wfview
    int sent = 0;
    while (sent < nSamples) {
        int n = nSamples - sent;
        if (n > kMaxSamplesPerPkt) n = kMaxSamplesPerPkt;
        int payloadLen = n * 2;
        uint16_t total = (uint16_t) (24 + payloadLen);
        uint8_t d[24 + kMaxSamplesPerPkt * 2];
        memset(d, 0, 24);
        d[0] = (uint8_t) (total & 0xFF);
        d[1] = (uint8_t) ((total >> 8) & 0xFF);
        putBE32(d + 8, s_aud.lsid);
        putBE32(d + 12, s_aud.rsid);
        uint16_t ident = (payloadLen == 0xa0) ? 0x9781 : 0x0080;
        d[16] = (uint8_t) (ident & 0xFF);
        d[17] = (uint8_t) ((ident >> 8) & 0xFF);
        d[18] = (uint8_t) (s_audioTxSeq >> 8);      // BE, campo separato dal seq esterno
        d[19] = (uint8_t) (s_audioTxSeq & 0xFF);
        s_audioTxSeq++;
        d[22] = (uint8_t) (payloadLen >> 8);        // BE
        d[23] = (uint8_t) (payloadLen & 0xFF);
        for (int i = 0; i < n; i++) {                // PCM16 little-endian (stesso verso di handleAudioRx,
                                                      // costruito byte a byte invece di un cast sulla
                                                      // memoria - indipendente dall'endianness dell'host)
            int16_t v = pcm[sent + i];
            d[24 + 2 * i]     = (uint8_t) (v & 0xFF);
            d[24 + 2 * i + 1] = (uint8_t) ((v >> 8) & 0xFF);
        }
        sendTracked(s_aud, d, total);  // assegna anche il seq "esterno" in d[6:8], stessa convenzione delle altre sessioni
        sent += n;
    }
    return true;
}

// ---------------------------------------------------------------------------
//  SCOPE / WATERFALL (comandi CI-V 27 xx) - novita' v1.06
//
//  Fonte: CI-V Reference Guide ufficiale dell'IC-705 (Icom Inc.) - stessa
//  famiglia di comandi documentata, con la stessa struttura generale, anche
//  per IC-7300/IC-9700/IC-7610/IC-905/IC-7850 (letti per confronto, mai
//  copiato codice di terzi: solo i comandi CI-V pubblicati dal produttore,
//  stessa categoria di "fatti di protocollo" gia' usata per la QMX in v0.96):
//    27 00  - Scope waveform data: la radio manda i dati al controller
//             quando "Scope ON/OFF" (27 10) E "Scope data output" (27 11)
//             sono entrambi accesi - vedi setScopeOn() in
//             radio_icom705_link.h.
//    27 15  - Scope span (solo in modo Center); 27 19 - livello di
//             riferimento: non ancora usati qui, lo span mostrato e'
//             quello che la radio sta già usando sul proprio schermo.
//
//  Formato di "27 00" (uguale in tutta la famiglia, campi numerati come nel
//  manuale, qui sugli offset del frame CI-V completo FE FE <to> <from> 27
//  00 <dati...> FD, byte 0-indicizzati: campo1=f[6], campo2=f[7], ecc.):
//   campo1 (f[6]): 00 fisso
//   campo2 (f[7]): numero della divisione CORRENTE (parte, 1..N)
//   campo3 (f[8]): numero massimo di divisioni (01 via WLAN - tutto in un
//                  pacchetto; fino a 11 via USB seriale, a pezzi piu'
//                  piccoli - vedi manuale IC-705, pag. CI-V)
//   campo4 (f[9], SOLO nella prima parte): modo scope - 00 Center/01
//                  Fixed/02 SCROLL-C/03 SCROLL-F
//   campo5 (SOLO nella prima parte): frequenze - centro+span in modo
//                  Center, bordo inferiore/superiore altrimenti
//   campo6 (SOLO nella prima parte): fuori range, 00/01
//   campo7: dati della forma d'onda, un byte a punto, dalla seconda parte
//                  in poi (e anche nella prima se - come sembra accadere
//                  via WLAN con campo3==01 - la radio manda tutto insieme)
//
//  *** DA VERIFICARE AL PRIMO COLLEGAMENTO VERO (nessun hardware
//  disponibile finche' non arriva il Tab5) ***
//   - il numero esatto di byte dei campi frequenza/span: qui si ipotizza
//     5 byte BCD per le frequenze (coerente col resto del CI-V in questo
//     file) e 3 byte BCD per lo span - NON confermato dalla documentazione
//     pubblica consultata. Se lo spettro mostrato ha centro/span
//     palesemente sbagliati, e' questa ipotesi (freqBytes/spanBytes in
//     handleScopeFrame()) il punto da correggere.
//   - il significato esatto del valore di ogni byte della forma d'onda
//     (livello relativo 0-255 grezzo, o qualche altra scala): si assume
//     il primo. Se il disegno dello spettro/waterfall sembra "schiacciato"
//     o invertito, e' questa ipotesi il punto da correggere.
//   - se davvero la prima parte via WLAN include gia' la forma d'onda
//     insieme all'intestazione (gestito come caso particolare sotto) o se
//     la radio manda comunque una seconda parte separata.
// ---------------------------------------------------------------------------
static const int SCOPE_MAX = 820;          // capacita' buffer forma d'onda
                                            // (*** dimensione reale non confermata ***)
static uint8_t  g_scopeBuf[SCOPE_MAX];
static volatile int      g_scopeLen = 0;       // byte validi in g_scopeBuf
static volatile uint32_t g_scopeSeq = 0;       // incrementato ad ogni sweep completo
static volatile uint8_t  g_scopeMode = 0;      // 0 Center/1 Fixed/2 Scroll-C/3 Scroll-F
static volatile double   g_scopeF1Hz = 0;      // Center: frequenza centrale; altrimenti: bordo inf.
static volatile double   g_scopeF2Hz = 0;      // Center: span; altrimenti: bordo sup.
static volatile bool     g_scopeOutOfRange = false;

// ricomposizione multi-pacchetto (rilevante soprattutto via USB, dove la
// radio spezza il sweep in piu' parti - vedi commento sopra)
static uint8_t  s_scopeAsm[SCOPE_MAX];
static int      s_scopeAsmLen = 0;

static double civBcdToHzN(const uint8_t* bcd, int nBytes) {
    uint32_t v = 0, mul = 1;
    for (int i = 0; i < nBytes; i++) {
        uint32_t d = (uint32_t)((bcd[i] >> 4) * 10 + (bcd[i] & 0x0F));
        v += d * mul;
        mul *= 100;
    }
    return (double)v;
}

// f = frame CI-V completo (FE FE to from 27 00 ...FD); len = sua lunghezza.
static void handleScopeFrame(const uint8_t* f, int len) {
    if (len < 9) return;                        // troppo corto per campi 1-3
    uint8_t part = f[7], total = f[8];
    bool firstPart = (part <= 1);                // alcuni modelli numerano da 00, altri da 01
    const uint8_t* p = f + 9;                     // dopo fisso/ordine/totale
    int remain = len - 9 - 1;                     // meno l'FD finale
    if (remain < 0) remain = 0;

    if (firstPart) s_scopeAsmLen = 0;             // nuovo sweep: si riparte da zero

    if (firstPart && remain >= 1) {
        uint8_t mode = p[0];
        const int freqBytes = 5, spanBytes = 3;   // *** ipotesi, vedi nota sopra ***
        int f2Bytes = (mode == 0) ? spanBytes : freqBytes;
        int need = 1 + freqBytes + f2Bytes + 1;   // modo + f1 + f2 + fuori-range
        if (remain >= need) {
            g_scopeMode = mode;
            g_scopeF1Hz = civBcdToHzN(p + 1, freqBytes);
            g_scopeF2Hz = civBcdToHzN(p + 1 + freqBytes, f2Bytes);
            g_scopeOutOfRange = (p[1 + freqBytes + f2Bytes] != 0);
            p += need; remain -= need;
        }
        // Se l'intestazione e' piu' corta/diversa dall'ipotesi, non si
        // tocca g_scopeMode/F1/F2 (restano gli ultimi validi) e si prova
        // comunque a trattare quel che resta come forma d'onda, sotto.
    }

    if (remain > 0) {
        int room = SCOPE_MAX - s_scopeAsmLen;
        int n = (remain < room) ? remain : room;
        if (n > 0) { memcpy(s_scopeAsm + s_scopeAsmLen, p, (size_t)n); s_scopeAsmLen += n; }
    }

    if (part >= total) {                          // ultima parte (o unica, via WLAN)
        memcpy(g_scopeBuf, s_scopeAsm, (size_t)s_scopeAsmLen);
        g_scopeLen = s_scopeAsmLen;
        g_scopeSeq = g_scopeSeq + 1;
        s_scopeAsmLen = 0;
    }
}

static void handleRx(Sess& s, const uint8_t* r, int n, bool serial) {
    if (isPkt7(r, n)) { if (r[16] == 0x00) pkt7Reply(s, r + 17, r[6] | (r[7] << 8)); return; }
    if (n >= 16 && memcmp(r, "\x10\x00\x00\x00\x01\x00", 6) == 0) { pkt0IdleAt(s, r[6] | (r[7] << 8)); return; }
    if (serial && n > 21 && r[16] == 0xc1) {              // dati CI-V dalla radio
        const uint8_t* f = r + 21;
        int len = n - 21;
        // Scope/waterfall (27 00, v1.06): puo' superare CIV_MAX - percorso
        // dedicato invece della coda piccola dei comandi normali (vedi
        // handleScopeFrame() e nota sopra sul perche').
        if (len >= 6 && f[4] == 0x27 && f[5] == 0x00) { handleScopeFrame(f, len); return; }
        if (len > CIV_MAX) len = CIV_MAX;
        uint8_t buf[1 + CIV_MAX];
        buf[0] = (uint8_t)len;
        memcpy(buf + 1, f, len);
        xQueueSend(g_rxq, buf, 0);
        g_rxFrames = g_rxFrames + 1;
    }
}

static void netTask(void*) {
    if (doConnect()) {
        uint32_t lastIdle = millis(), lastPing = millis(), lastAuth = millis();
        uint8_t rx[800];   // alzato da 256 (v1.06): un pacchetto scope via WLAN
                            // (comando 27 00, tutto in un colpo) puo' superare
                            // 256 byte - un buffer troppo piccolo lo troncherebbe
                            // silenziosamente a livello di recv() UDP
        while (!g_stop) {
            uint8_t m[1 + CIV_MAX];
            while (xQueueReceive(g_txq, m, 0) == pdTRUE) serialSendCiv(m + 1, m[0]);
            int n;
            while ((n = recvT(s_ctrl.sock, rx, sizeof(rx), 0)) > 0) { s_lastCtrlRx = millis(); handleRx(s_ctrl, rx, n, false); }
            while ((n = recvT(s_ser.sock, rx, sizeof(rx), 0)) > 0) { s_lastSerRx = millis(); handleRx(s_ser, rx, n, true); }
            if (s_aud.sock >= 0) {
                static uint8_t arx[1600];
                int guard = 0;
                while (guard++ < 40 && (n = recvT(s_aud.sock, arx, sizeof(arx), 0)) > 0) handleAudioRx(arx, n);
            }
            uint32_t now = millis();
            if (!g_audReady && s_audBu && s_aud.sock >= 0 && now - s_audBuLast >= 1000) {     // riprova l'avvio dell'audio
                s_audBuLast = now;
                uint8_t pk[16] = {0x10, 0, 0, 0, (uint8_t)(s_audBu == 2 ? 0x06 : 0x03), 0, (uint8_t)(s_audBu == 2 ? 0x01 : 0x00), 0};
                putBE32(pk + 8, s_aud.lsid); putBE32(pk + 12, s_aud.rsid);
                sendRaw(s_aud, pk, 16); sendRaw(s_aud, pk, 16);
            }
            if (now - lastIdle >= 100) { pkt0Idle(s_ctrl); pkt0Idle(s_ser); if (g_audReady) pkt0Idle(s_aud); lastIdle = now; }
            if (now - lastPing >= 3000) { pkt7Ping(s_ctrl, 2); pkt7Ping(s_ser, 1); if (g_audReady) pkt7Ping(s_aud, 3); lastPing = now; }
            if (now - lastAuth >= 60000) {                // rinnovo del token ogni minuto
                uint8_t a[64];
                buildAuth(a, 0x05);
                sendTracked(s_ctrl, a, sizeof(a));
                lastAuth = now;
            }
            if (now - s_lastCtrlRx > 8000 && now - s_lastSerRx > 8000) { fail(E_LOST); break; }   // radio sparita
            vTaskDelay(pdMS_TO_TICKS(g_audReady ? 4 : 10));
        }
        teardown(g_stop);
    } else {
        teardown(false);
    }
    if (g_stop) { g_state = ST_IDLE; g_err = E_NONE; }
    if (g_cfg.mode == MODE_AP) { WiFi.disconnect(true); WiFi.mode(WIFI_OFF); }
    g_task = nullptr;
    vTaskDelete(nullptr);
}


// ---------------------------------------------------------------------------
//  COLLEGAMENTO USB (porta seriale CDC-ACM della radio)
// ---------------------------------------------------------------------------
static bool s_usbInstalled = false;
static TaskHandle_t s_usbLibTask = nullptr;
static usb_host_client_handle_t s_usbClient = nullptr;
static usb_device_handle_t s_usbDev = nullptr;
static volatile uint8_t s_usbNewAddr = 0;
static volatile bool s_usbGone = false;
static uint8_t s_usbIntfComm = 0, s_usbIntfData = 1, s_usbEpIn = 0, s_usbEpOut = 0;
static uint16_t s_usbMps = 64;
static usb_transfer_t* s_usbIn = nullptr;
static usb_transfer_t* s_usbOut = nullptr;
static usb_transfer_t* s_usbCtrl = nullptr;
static volatile bool s_usbOutBusy = false, s_usbCtrlDone = false, s_usbCtrlOk = false;
static uint8_t s_usbFrame[CIV_MAX];                    // ricomposizione dei messaggi CI-V (FE FE ... FD)
static int s_usbFrameLen = 0;

static void usbLibTaskFn(void*) {
    for (;;) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
    }
}

static void usbClientEvent(const usb_host_client_event_msg_t* msg, void*) {
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) s_usbNewAddr = msg->new_dev.address;
    else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) s_usbGone = true;
}

// i byte arrivano a pezzi: si ricompongono i messaggi CI-V completi prima di passarli al programma
static void usbFeed(const uint8_t* d, int n) {
    for (int i = 0; i < n; i++) {
        uint8_t c = d[i];
        if (s_usbFrameLen == 0 && c != 0xFE) continue;
        if (s_usbFrameLen == 1 && c != 0xFE) { s_usbFrameLen = 0; continue; }
        if (s_usbFrameLen >= 2 && c == 0xFE && s_usbFrame[s_usbFrameLen - 1] == 0xFE && s_usbFrameLen == 2) continue;
        if (s_usbFrameLen >= CIV_MAX) { s_usbFrameLen = 0; continue; }
        s_usbFrame[s_usbFrameLen++] = c;
        if (c == 0xFD && s_usbFrameLen >= 5) {
            // Scope/waterfall (27 00, v1.06): via USB la radio spezza il
            // sweep in piu' messaggi piccoli (ognuno dentro CIV_MAX - vedi
            // nota sopra handleScopeFrame()), percorso dedicato invece
            // della coda dei comandi normali.
            if (s_usbFrameLen >= 6 && s_usbFrame[4] == 0x27 && s_usbFrame[5] == 0x00) {
                handleScopeFrame(s_usbFrame, s_usbFrameLen);
            } else {
                uint8_t buf[1 + CIV_MAX];
                buf[0] = (uint8_t)s_usbFrameLen;
                memcpy(buf + 1, s_usbFrame, s_usbFrameLen);
                xQueueSend(g_rxq, buf, 0);
                g_rxFrames = g_rxFrames + 1;
            }
            s_usbFrameLen = 0;
        }
    }
}

static void usbInDone(usb_transfer_t* t) {
    if (t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes > 0) usbFeed(t->data_buffer, t->actual_num_bytes);
    if (!g_stop && !s_usbGone && t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED) {
        t->num_bytes = s_usbMps;
        usb_host_transfer_submit(t);
    }
}

static void usbOutDone(usb_transfer_t*) { s_usbOutBusy = false; }
static void usbCtrlDone(usb_transfer_t* t) { s_usbCtrlOk = (t->status == USB_TRANSFER_STATUS_COMPLETED); s_usbCtrlDone = true; }

// richiesta di classe CDC sulla porta seriale (impostazioni della linea)
static bool usbCdcRequest(uint8_t req, uint16_t value, const uint8_t* data, uint16_t len) {
    usb_setup_packet_t* sp = (usb_setup_packet_t*)s_usbCtrl->data_buffer;
    sp->bmRequestType = 0x21;                          // classe, verso l'interfaccia
    sp->bRequest = req;
    sp->wValue = value;
    sp->wIndex = s_usbIntfComm;
    sp->wLength = len;
    if (len) memcpy(s_usbCtrl->data_buffer + sizeof(usb_setup_packet_t), data, len);
    s_usbCtrl->num_bytes = sizeof(usb_setup_packet_t) + len;
    s_usbCtrl->device_handle = s_usbDev;
    s_usbCtrl->bEndpointAddress = 0;
    s_usbCtrl->callback = usbCtrlDone;
    s_usbCtrlDone = false;
    if (usb_host_transfer_submit_control(s_usbClient, s_usbCtrl) != ESP_OK) return false;
    uint32_t t0 = millis();
    while (!s_usbCtrlDone && millis() - t0 < 1000) usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(10));
    return s_usbCtrlDone && s_usbCtrlOk;
}

// Cerca nella configurazione della radio la prima porta seriale CDC (interfaccia di controllo +
// interfaccia dati con due endpoint bulk). Sull'IC-705 e' la porta del CI-V.
static bool usbFindCdc(const usb_config_desc_t* cfg) {
    const uint8_t* p = (const uint8_t*)cfg;
    int total = cfg->wTotalLength;
    int commNum = -1, dataNum = -1;
    uint8_t epIn = 0, epOut = 0;
    uint16_t mps = 64;
    int curIntf = -1, curClass = -1;
    for (int off = 0; off + 2 <= total; off += p[off]) {
        uint8_t len = p[off], type = p[off + 1];
        if (len < 2) break;
        if (type == 0x04 && off + 9 <= total) {          // interfaccia
            curIntf = p[off + 2];
            curClass = p[off + 5];
            if (curClass == 0x02 && commNum < 0) commNum = curIntf;
            if (curClass == 0x0A && dataNum < 0 && commNum >= 0) dataNum = curIntf;
        } else if (type == 0x05 && off + 7 <= total && curIntf == dataNum && dataNum >= 0 && curClass == 0x0A) {
            uint8_t addr = p[off + 2], attr = p[off + 3] & 0x03;
            uint16_t m = p[off + 4] | (p[off + 5] << 8);
            if (attr == 0x02) {                           // bulk
                if ((addr & 0x80) && !epIn) { epIn = addr; mps = m & 0x7FF; }
                if (!(addr & 0x80) && !epOut) epOut = addr;
            }
        }
    }
    if (commNum < 0 || dataNum < 0 || !epIn || !epOut) return false;
    s_usbIntfComm = commNum; s_usbIntfData = dataNum; s_usbEpIn = epIn; s_usbEpOut = epOut;
    s_usbMps = mps ? mps : 64;
    return true;
}

// ---------------------------------------------------------------------------
//  Audio USB (RX+TX) - FT8Tab5 (02/12/2026), su richiesta esplicita
//  dell'utente: anche il 705 via USB deve poter fare FT8 in RX e TX, sulla
//  stessa connessione USB gia' usata per il CI-V, senza nessun cavo audio
//  esterno.
//
//  Il 705 via USB espone REALMENTE una scheda audio USB standard (classe
//  Audio 0x01), non solo porte seriali: lo conferma Icom stessa (le guide
//  WSJT-X per IC-705/IC-7300/IC-9700 fanno scegliere una "USB Audio CODEC"
//  nel pannello Audio quando la radio e' collegata via USB, verificato
//  cercando "IC-705 USB Audio CODEC WSJT-X" il 02/12/2026) - a differenza
//  del CI-V pero', questa interfaccia non era mai stata aperta da questo
//  progetto.
//
//  usbFindAudioEp() sotto scansiona lo STESSO config descriptor gia' letto
//  da usbFindCdc() (interfacce aggiuntive, oltre a quelle CDC) cercando un
//  endpoint isocrono Audio nella direzione richiesta - stessa tecnica di
//  scansione gia' verificata in qmx.h per il flusso I/Q del pannello
//  Spettro QMX. Un passo in piu' di cautela rispetto a qmx.h pero': qui si
//  legge ANCHE il descrittore "Format Type I" (classe 0x24, sottotipo 0x02)
//  associato a ciascuna interfaccia/alt-setting, per sapere DAVVERO quanti
//  canali e che risoluzione usa quell'endpoint (bNrChannels/bSubframeSize,
//  letti dal descrittore standard USB Audio Class 1.0) invece di
//  indovinarli - in qmx.h quel descrittore non era stato ancora letto, si
//  era assunto 16 bit (li' l'endpoint IN era gia' confermato su hardware
//  reale, qui invece non lo e'). Se il 705 usa stereo, in RX si tiene solo
//  il primo canale (sinistro) assumendo che l'audio demodulato sia
//  duplicato su entrambi (schema comune nei codec USB dei ricetrasmettitori
//  - *** DA VERIFICARE ***); in TX lo stesso campione mono viene duplicato
//  su tutti i canali scoperti.
//
//  *** DA VERIFICARE AL PRIMO COLLEGAMENTO VERO ***: nessuna parte di
//  questo blocco (ne' IN ne' OUT) e' mai stata provata su un 705 reale. Se
//  RX/TX non funzionano o il parsing da' risultati assurdi, il modo piu'
//  veloce per capire cosa c'e' davvero e' loggare qui il config descriptor
//  grezzo, non indovinare altri valori.
// ---------------------------------------------------------------------------
static volatile bool g_usbAudioInAvail      = false;  // interfaccia IN trovata (usbFindAudioEp)
static volatile bool g_usbAudioInEnabled    = false;  // stream isocrono IN davvero in volo
static volatile bool g_usbAudioOutAvail     = false;  // interfaccia OUT trovata
static volatile bool g_usbAudioOutRequested = false;  // ft8_tx_audio.h vuole trasmettere ora
static volatile bool g_usbAudioOutEnabled   = false;  // stream isocrono OUT davvero in volo

static uint8_t  s_aInIntf = 0, s_aInAlt = 0, s_aInEp = 0;
static uint16_t s_aInMps  = 0;
static uint8_t  s_aInChannels = 1, s_aInSubframe = 2;    // default prudente: mono 16 bit
static bool     s_aInClaimed = false;
static const int AIN_XFERS = 3, AIN_PKTS = 4;
static usb_transfer_t *s_aInXfer[AIN_XFERS] = {nullptr, nullptr, nullptr};

static uint8_t  s_aOutIntf = 0, s_aOutAlt = 0, s_aOutEp = 0;
static uint16_t s_aOutMps  = 0;
static uint8_t  s_aOutChannels = 1, s_aOutSubframe = 2;
static bool     s_aOutClaimed = false;
static const int AOUT_XFERS = 3, AOUT_PKTS = 4;
static usb_transfer_t *s_aOutXfer[AOUT_XFERS] = {nullptr, nullptr, nullptr};

// Ring buffer PCM 16 bit mono per il TX - un solo produttore (sendAudioPcmUsb(),
// chiamata da fuori del task USB tramite Icom705Link) e un solo consumatore
// (audioOutXferDone(), dentro il task USB), stessa disciplina "niente mutex,
// campi separati" gia' usata altrove in questo file/in qmx.h.
static const int AOUT_RING_SAMPLES = 4800;   // 100ms a 48kHz
static int16_t  s_aOutRing[AOUT_RING_SAMPLES];
static volatile int s_aOutRingHead = 0, s_aOutRingTail = 0, s_aOutRingCount = 0;

// Scansione comune IN/OUT: cerca un endpoint isocrono di classe Audio nella
// direzione richiesta (wantIn), leggendo anche l'ultimo descrittore Format
// Type I incontrato nella stessa interfaccia/alt-setting (vedi nota sopra).
static bool usbFindAudioEp(const usb_config_desc_t* cfg, bool wantIn,
                            uint8_t* outIntf, uint8_t* outAlt, uint8_t* outEp,
                            uint16_t* outMps, uint8_t* outCh, uint8_t* outSub) {
    const uint8_t* p = (const uint8_t*)cfg; int total = cfg->wTotalLength;
    int curIntf = -1, curAlt = -1, curClass = -1;
    uint8_t curCh = 1, curSub = 2;
    uint8_t bestIntf = 0, bestAlt = 0, bestEp = 0, bestCh = 1, bestSub = 2;
    uint16_t bestMps = 0;
    for (int off = 0; off + 2 <= total; off += p[off]) {
        uint8_t len = p[off], type = p[off + 1]; if (len < 2) break;
        if (type == 0x04 && off + 9 <= total) {
            curIntf = p[off + 2]; curAlt = p[off + 3]; curClass = p[off + 5];
            curCh = 1; curSub = 2;   // reset: un Format Type nuovo va letto per questo alt-setting
        } else if (type == 0x24 && curClass == 0x01 /* AUDIO */ && off + 6 <= total && p[off + 2] == 0x02 /* FORMAT_TYPE */) {
            curCh  = p[off + 4];     // bNrChannels
            curSub = p[off + 5];     // bSubframeSize (byte per campione)
        } else if (type == 0x05 && off + 7 <= total && curClass == 0x01 /* AUDIO */) {
            uint8_t addr = p[off + 2], attr = p[off + 3] & 0x03;
            uint16_t m = p[off + 4] | (p[off + 5] << 8);
            bool isIn = (addr & 0x80) != 0;
            if (attr == 0x01 && isIn == wantIn && m > bestMps) {
                bestIntf = (uint8_t) curIntf; bestAlt = (uint8_t) curAlt; bestEp = addr; bestMps = m;
                bestCh = curCh; bestSub = curSub;
            }
        }
    }
    if (bestMps == 0) return false;
    *outIntf = bestIntf; *outAlt = bestAlt; *outEp = bestEp; *outMps = bestMps;
    *outCh = bestCh ? bestCh : 1; *outSub = bestSub ? bestSub : 2;
    return true;
}

static bool usbFindAudioIn(const usb_config_desc_t* cfg) {
    return usbFindAudioEp(cfg, true, &s_aInIntf, &s_aInAlt, &s_aInEp, &s_aInMps, &s_aInChannels, &s_aInSubframe);
}
static bool usbFindAudioOut(const usb_config_desc_t* cfg) {
    return usbFindAudioEp(cfg, false, &s_aOutIntf, &s_aOutAlt, &s_aOutEp, &s_aOutMps, &s_aOutChannels, &s_aOutSubframe);
}

// RX: stesso g_audioSink gia' usato dal percorso di rete (handleAudioRx()
// sopra) - ft8_audio_source.h non sa nemmeno se l'audio arriva da UDP o da
// qui, funziona gia' senza modifiche (icomStart() si limita a registrare il
// callback, e' transport-agnostico).
static void audioInXferDone(usb_transfer_t *t) {
    if (g_usbAudioInEnabled && t->status == USB_TRANSFER_STATUS_COMPLETED && g_audioSink) {
        int frameBytes = s_aInChannels * s_aInSubframe;
        if (frameBytes >= 2) {
            static int16_t pcm[960];
            for (int k = 0; k < t->num_isoc_packets; k++) {
                int n = t->isoc_packet_desc[k].actual_num_bytes;
                if (n <= 0) continue;
                uint8_t *d = t->data_buffer + k * s_aInMps;
                int frames = n / frameBytes;
                int ns = 0;
                for (int i = 0; i < frames && ns < 960; i++) {
                    const uint8_t* f = d + i * frameBytes;
                    // Solo il primo canale (sinistro) - vedi nota *** DA VERIFICARE *** sopra.
                    int16_t v = s_aInSubframe >= 2 ? (int16_t) (f[0] | (f[1] << 8)) : (int16_t) ((int8_t) f[0] << 8);
                    pcm[ns++] = v;
                }
                if (ns > 0) g_audioSink(pcm, ns);
            }
        }
    }
    if (g_usbAudioInEnabled && t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED) {
        t->num_bytes = s_aInMps * AIN_PKTS;
        for (int k = 0; k < AIN_PKTS; k++) t->isoc_packet_desc[k].num_bytes = s_aInMps;
        usb_host_transfer_submit(t);
    }
}

static bool audioInStart() {
    if (!s_usbDev || !s_usbClient || !g_usbAudioInAvail) return false;
    if (!s_aInClaimed) {
        if (usb_host_interface_claim(s_usbClient, s_usbDev, s_aInIntf, s_aInAlt) != ESP_OK) return false;
        s_aInClaimed = true;
    }
    for (int i = 0; i < AIN_XFERS; i++) {
        if (!s_aInXfer[i]) {
            if (usb_host_transfer_alloc(s_aInMps * AIN_PKTS, AIN_PKTS, &s_aInXfer[i]) != ESP_OK) return false;
        }
        usb_transfer_t* t = s_aInXfer[i];
        t->device_handle = s_usbDev;
        t->bEndpointAddress = s_aInEp;
        t->callback = audioInXferDone;
        t->num_bytes = s_aInMps * AIN_PKTS;
        for (int k = 0; k < AIN_PKTS; k++) t->isoc_packet_desc[k].num_bytes = s_aInMps;
        g_usbAudioInEnabled = true;   // va messo a true PRIMA di submit: il callback lo controlla
        if (usb_host_transfer_submit(t) != ESP_OK) { g_usbAudioInEnabled = false; return false; }
    }
    return true;
}
static void audioInStop() { g_usbAudioInEnabled = false; }

// TX: pesca dal ring buffer, completa con silenzio se si svuota (lo stream
// isocrono OUT va tenuto vivo comunque) - stessa logica di qmx.h::outXferDone().
static void audioOutXferDone(usb_transfer_t *t) {
    if (g_usbAudioOutEnabled && t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED) {
        int frameBytes = s_aOutChannels * s_aOutSubframe;
        if (frameBytes < 2) frameBytes = 2;
        uint8_t* d = t->data_buffer;
        for (int k = 0; k < AOUT_PKTS; k++) {
            int wantFrames = s_aOutMps / frameBytes;
            uint8_t* pk = d + k * s_aOutMps;
            int i = 0;
            for (; i < wantFrames && s_aOutRingCount > 0; i++) {
                int16_t v = s_aOutRing[s_aOutRingTail];
                s_aOutRingTail = (s_aOutRingTail + 1) % AOUT_RING_SAMPLES;
                s_aOutRingCount--;
                uint8_t* f = pk + i * frameBytes;
                for (int c = 0; c < s_aOutChannels; c++) {   // stesso campione duplicato su ogni canale
                    f[c * s_aOutSubframe + 0] = (uint8_t) (v & 0xFF);
                    if (s_aOutSubframe >= 2) f[c * s_aOutSubframe + 1] = (uint8_t) ((v >> 8) & 0xFF);
                }
            }
            for (; i < wantFrames; i++) memset(pk + i * frameBytes, 0, frameBytes);  // silenzio di riempimento
            t->isoc_packet_desc[k].num_bytes = s_aOutMps;
        }
        t->num_bytes = s_aOutMps * AOUT_PKTS;
        usb_host_transfer_submit(t);
    }
}

static bool audioOutStart() {
    if (!s_usbDev || !s_usbClient || !g_usbAudioOutAvail) return false;
    if (!s_aOutClaimed) {
        if (usb_host_interface_claim(s_usbClient, s_usbDev, s_aOutIntf, s_aOutAlt) != ESP_OK) return false;
        s_aOutClaimed = true;
    }
    s_aOutRingHead = s_aOutRingTail = s_aOutRingCount = 0;
    for (int i = 0; i < AOUT_XFERS; i++) {
        if (!s_aOutXfer[i]) {
            if (usb_host_transfer_alloc(s_aOutMps * AOUT_PKTS, AOUT_PKTS, &s_aOutXfer[i]) != ESP_OK) return false;
        }
        usb_transfer_t* t = s_aOutXfer[i];
        t->device_handle = s_usbDev;
        t->bEndpointAddress = s_aOutEp;
        t->callback = audioOutXferDone;
        t->num_bytes = s_aOutMps * AOUT_PKTS;
        memset(t->data_buffer, 0, s_aOutMps * AOUT_PKTS);   // primo giro: silenzio
        for (int k = 0; k < AOUT_PKTS; k++) t->isoc_packet_desc[k].num_bytes = s_aOutMps;
        g_usbAudioOutEnabled = true;
        if (usb_host_transfer_submit(t) != ESP_OK) { g_usbAudioOutEnabled = false; return false; }
    }
    return true;
}
static void audioOutStop() { g_usbAudioOutEnabled = false; }

static void usbCloseDevice() {
    if (s_usbIn) { usb_host_endpoint_halt(s_usbDev, s_usbEpIn); usb_host_endpoint_flush(s_usbDev, s_usbEpIn); usb_host_endpoint_clear(s_usbDev, s_usbEpIn); }
    for (int i = 0; i < 20; i++) usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(5));
    if (s_aInClaimed && s_usbDev) { usb_host_interface_release(s_usbClient, s_usbDev, s_aInIntf); s_aInClaimed = false; }
    for (int i = 0; i < AIN_XFERS; i++) if (s_aInXfer[i]) { usb_host_transfer_free(s_aInXfer[i]); s_aInXfer[i] = nullptr; }
    g_usbAudioInEnabled = false; g_usbAudioInAvail = false;
    if (s_aOutClaimed && s_usbDev) { usb_host_interface_release(s_usbClient, s_usbDev, s_aOutIntf); s_aOutClaimed = false; }
    for (int i = 0; i < AOUT_XFERS; i++) if (s_aOutXfer[i]) { usb_host_transfer_free(s_aOutXfer[i]); s_aOutXfer[i] = nullptr; }
    g_usbAudioOutEnabled = false; g_usbAudioOutRequested = false; g_usbAudioOutAvail = false;
    if (s_usbDev) {
        usb_host_interface_release(s_usbClient, s_usbDev, s_usbIntfData);
        usb_host_device_close(s_usbClient, s_usbDev);
        s_usbDev = nullptr;
    }
    if (s_usbIn) { usb_host_transfer_free(s_usbIn); s_usbIn = nullptr; }
    if (s_usbOut) { usb_host_transfer_free(s_usbOut); s_usbOut = nullptr; }
    if (s_usbCtrl) { usb_host_transfer_free(s_usbCtrl); s_usbCtrl = nullptr; }
}

static void usbTask(void*) {
    g_state = ST_WIFI;                                    // "avvio USB"
    if (!s_usbInstalled) {
        usb_host_config_t hc = {};
        hc.skip_phy_setup = false;
        hc.intr_flags = ESP_INTR_FLAG_LEVEL1;
        if (usb_host_install(&hc) != ESP_OK) { fail(E_USB_INSTALL); g_task = nullptr; vTaskDelete(nullptr); return; }
        xTaskCreatePinnedToCore(usbLibTaskFn, "usblib", 4096, nullptr, 3, &s_usbLibTask, 0);
        s_usbInstalled = true;
    }
    usb_host_client_config_t cc = {};
    cc.is_synchronous = false;
    cc.max_num_event_msg = 5;
    cc.async.client_event_callback = usbClientEvent;
    cc.async.callback_arg = nullptr;
    s_usbNewAddr = 0;
    s_usbGone = false;
    s_usbFrameLen = 0;
    if (usb_host_client_register(&cc, &s_usbClient) != ESP_OK) { fail(E_USB_INSTALL); g_task = nullptr; vTaskDelete(nullptr); return; }

    // ---- attesa della radio (puo' essere gia' collegata). Si provano tutti i dispositivi
    // presenti (ci puo' essere un hub in mezzo) finche' se ne trova uno con una porta seriale CDC.
    g_state = ST_HANDSHAKE;
    bool ok = false;
    uint32_t t0 = millis(), lastScan = 0;
    while (!g_stop && !ok && millis() - t0 < 12000) {
        usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(50));
        if (millis() - lastScan < 300) continue;
        lastScan = millis();
        uint8_t list[8];
        int nd = 0;
        if (usb_host_device_addr_list_fill(8, list, &nd) != ESP_OK) continue;
        for (int i = 0; i < nd && !ok; i++) {
            usb_device_handle_t h = nullptr;
            const usb_device_desc_t* dd = nullptr;
            const usb_config_desc_t* cd = nullptr;
            if (usb_host_device_open(s_usbClient, list[i], &h) != ESP_OK) continue;
            if (usb_host_get_device_descriptor(h, &dd) == ESP_OK &&
                usb_host_get_active_config_descriptor(h, &cd) == ESP_OK && usbFindCdc(cd)) {
                s_usbDev = h;
                if (dd->idVendor == 0x0C26) strcpy(g_radioName, dd->idProduct == 0x0036 ? "IC-705" : "Icom");
                else strcpy(g_radioName, "USB");
                // Stessa scansione, interfaccia Audio invece di CDC - vedi blocco
                // "Audio USB (RX+TX)" sopra per il livello di fiducia (mai provato
                // su hardware vero, a differenza del CI-V appena trovato sopra).
                g_usbAudioInAvail = usbFindAudioIn(cd);
                g_usbAudioOutAvail = usbFindAudioOut(cd);
                ok = true;
            } else usb_host_device_close(s_usbClient, h);
        }
        if (!ok && nd > 0 && millis() - t0 > 6000) break;    // c'e' qualcosa, ma non e' una radio
    }
    if (g_stop) { usb_host_client_deregister(s_usbClient); s_usbClient = nullptr; g_state = ST_IDLE; g_err = E_NONE; g_task = nullptr; vTaskDelete(nullptr); return; }
    if (!ok) {
        uint8_t list[8]; int nd = 0;
        usb_host_device_addr_list_fill(8, list, &nd);
        fail(nd > 0 ? E_USB_NOTCDC : E_USB_NODEV);
        usb_host_client_deregister(s_usbClient); s_usbClient = nullptr; g_task = nullptr; vTaskDelete(nullptr); return;
    }
    g_state = ST_OPEN;
    s_usbGone = false;                                    // eventuali dispositivi provati e richiusi non contano

    g_state = ST_CIV;
    ok = usb_host_interface_claim(s_usbClient, s_usbDev, s_usbIntfData, 0) == ESP_OK &&
         usb_host_transfer_alloc(64, 0, &s_usbCtrl) == ESP_OK &&
         usb_host_transfer_alloc(s_usbMps, 0, &s_usbIn) == ESP_OK &&
         usb_host_transfer_alloc(64, 0, &s_usbOut) == ESP_OK;
    if (ok) {
        // 115200 8N1 (per la porta USB della radio e' indifferente) e linee DTR/RTS SPENTE:
        // sul 705 DTR e RTS possono essere usati per PTT o tasto CW, meglio non toccarli
        const uint8_t lc[7] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};
        usbCdcRequest(0x20, 0, lc, 7);                    // SET_LINE_CODING (alcune radio non la gestiscono: non e' un errore)
        usbCdcRequest(0x22, 0x0000, nullptr, 0);          // SET_CONTROL_LINE_STATE: DTR=0 RTS=0
        s_usbIn->device_handle = s_usbDev;
        s_usbIn->bEndpointAddress = s_usbEpIn;
        s_usbIn->callback = usbInDone;
        s_usbIn->num_bytes = s_usbMps;
        ok = usb_host_transfer_submit(s_usbIn) == ESP_OK;
    }
    if (!ok) { fail(E_USB_SETUP); usbCloseDevice(); usb_host_client_deregister(s_usbClient); s_usbClient = nullptr; g_task = nullptr; vTaskDelete(nullptr); return; }

    // RX audio: se l'interfaccia e' stata trovata, la si avvia subito e resta
    // sempre accesa finche' la radio e' collegata - stesso comportamento del
    // percorso di rete, dove la sessione audio viene negoziata una volta sola
    // durante l'"Open" e non ha un interruttore separato (a differenza del TX,
    // che invece va attivato solo durante una vera trasmissione, vedi
    // g_usbAudioOutRequested nel loop sotto).
    if (g_usbAudioInAvail) audioInStart();

    g_state = ST_READY;
    while (!g_stop && !s_usbGone) {
        usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(5));
        if (g_usbAudioOutRequested != g_usbAudioOutEnabled) {
            if (g_usbAudioOutRequested) audioOutStart(); else audioOutStop();
        }
        uint8_t m[1 + CIV_MAX];
        if (!s_usbOutBusy && xQueueReceive(g_txq, m, 0) == pdTRUE) {
            memcpy(s_usbOut->data_buffer, m + 1, m[0]);
            s_usbOut->num_bytes = m[0];
            s_usbOut->device_handle = s_usbDev;
            s_usbOut->bEndpointAddress = s_usbEpOut;
            s_usbOut->callback = usbOutDone;
            s_usbOutBusy = true;
            if (usb_host_transfer_submit(s_usbOut) != ESP_OK) s_usbOutBusy = false;
        }
    }
    if (s_usbGone && !g_stop) fail(E_LOST);
    usbCloseDevice();
    usb_host_client_deregister(s_usbClient);
    s_usbClient = nullptr;
    if (g_stop) { g_state = ST_IDLE; g_err = E_NONE; }
    g_task = nullptr;
    vTaskDelete(nullptr);
}

// ---------------------------------------------------------------------------
//  DIAGNOSTICA USB: elenca i dispositivi visti sulla presa USB (solo per
//  prove). La lettura dei registri grezzi (usbDiagReadHw) resta disattivata
//  sul Tab5/P4 finche' non si verifica il nome della struct - vedi in alto.
// ---------------------------------------------------------------------------
struct DiagDev { uint16_t vid, pid, bcd; uint8_t cls, nIntf, nCdc, nAudio, speed; };
static DiagDev g_dd[4];
static int g_ddN = 0;
static uint32_t g_ddNew = 0, g_ddGone = 0, g_ddScans = 0;
static int g_ddErr = 0;                                 // 0 ok, 1 host non avviato, 2 client non registrato
static bool g_ddOn = false;
static usb_host_client_handle_t s_dgClient = nullptr;
// stato dei registri della porta USB (cosa vede l'hardware, anche se non arriva nessun dispositivo)
struct DiagHw { uint8_t curmod, conid, asess, bsess, pwr, conn, ena, spd, lnst; };
static DiagHw g_dh = {};
static void usbDiagReadHw() {
#if ICOM705_HAVE_USB_DWC_REGS
    uint32_t go = USB_DWC.gotgctl_reg.val, hp = USB_DWC.hprt_reg.val;
    usb_dwc_gotgctl_reg_t g; g.val = go;
    usb_dwc_hprt_reg_t p; p.val = hp;
    g_dh.curmod = g.curmod; g_dh.conid = g.conidsts; g_dh.asess = g.asesvld; g_dh.bsess = g.bsesvld;
    g_dh.pwr = p.prtpwr; g_dh.conn = p.prtconnsts; g_dh.ena = p.prtena; g_dh.spd = p.prtspd; g_dh.lnst = p.prtlnsts;
#else
    g_dh = DiagHw{};   // sul Tab5/P4: non letto finche' non si verifica il registro giusto
#endif
}

static void dgEvent(const usb_host_client_event_msg_t* msg, void*) {
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) g_ddNew++;
    else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) g_ddGone++;
}

static bool usbDiagStart() {
    if (g_task) return false;                           // il collegamento alla radio e' attivo
    g_ddErr = 0; g_ddN = 0; g_ddNew = g_ddGone = g_ddScans = 0;
    if (!s_usbInstalled) {
        usb_host_config_t hc = {};
        hc.skip_phy_setup = false;
        hc.intr_flags = ESP_INTR_FLAG_LEVEL1;
        if (usb_host_install(&hc) != ESP_OK) { g_ddErr = 1; return false; }
        xTaskCreatePinnedToCore(usbLibTaskFn, "usblib", 4096, nullptr, 3, &s_usbLibTask, 0);
        s_usbInstalled = true;
    }
    usb_host_client_config_t cc = {};
    cc.is_synchronous = false;
    cc.max_num_event_msg = 5;
    cc.async.client_event_callback = dgEvent;
    cc.async.callback_arg = nullptr;
    if (usb_host_client_register(&cc, &s_dgClient) != ESP_OK) { s_dgClient = nullptr; g_ddErr = 2; return false; }
    g_ddOn = true;
    return true;
}

static void usbDiagPoll() {
    if (!g_ddOn || !s_dgClient) return;
    usb_host_client_handle_events(s_dgClient, 0);
    usbDiagReadHw();
    static uint32_t lastScan = 0;
    if (millis() - lastScan < 500) return;
    lastScan = millis();
    g_ddScans++;
    uint8_t list[8];
    int nd = 0;
    if (usb_host_device_addr_list_fill(8, list, &nd) != ESP_OK) return;
    int n = 0;
    for (int i = 0; i < nd && n < 4; i++) {
        usb_device_handle_t h = nullptr;
        if (usb_host_device_open(s_dgClient, list[i], &h) != ESP_OK) continue;
        DiagDev d = {};
        const usb_device_desc_t* dd = nullptr;
        const usb_config_desc_t* cd = nullptr;
        usb_device_info_t info = {};
        if (usb_host_get_device_descriptor(h, &dd) == ESP_OK) { d.vid = dd->idVendor; d.pid = dd->idProduct; d.bcd = dd->bcdUSB; d.cls = dd->bDeviceClass; }
        if (usb_host_device_info(h, &info) == ESP_OK) d.speed = (uint8_t)info.speed;
        if (usb_host_get_active_config_descriptor(h, &cd) == ESP_OK && cd) {
            const uint8_t* p = (const uint8_t*)cd;
            int total = cd->wTotalLength, off = 0;
            while (off + 2 <= total) {
                int len = p[off], type = p[off + 1];
                if (len < 2) break;
                if (type == 4 && len >= 9) {
                    d.nIntf++;
                    if (p[off + 5] == 2) d.nCdc++;
                    if (p[off + 5] == 1) d.nAudio++;
                }
                off += len;
            }
        }
        g_dd[n++] = d;
        usb_host_device_close(s_dgClient, h);
    }
    g_ddN = n;
}

static void usbDiagStop() {
    if (s_dgClient) { usb_host_client_deregister(s_dgClient); s_dgClient = nullptr; }
    g_ddOn = false;
}

// ---------------------------------------------------------------------------
//  Interfaccia per il programma
// ---------------------------------------------------------------------------
static bool busy() { return g_task != nullptr; }

static bool start(const Config& c) {
    if (g_task) return false;
    g_cfg = c;
    g_stop = false;
    g_err = E_NONE;
    g_rxFrames = 0;
    if (!g_txq) g_txq = xQueueCreate(8, 1 + CIV_MAX);
    if (!g_rxq) g_rxq = xQueueCreate(16, 1 + CIV_MAX);
    if (c.mode == MODE_USB) {                                       // via cavo: niente WiFi, niente login
        xQueueReset(g_txq);
        xQueueReset(g_rxq);
        g_usbAudioInAvail = false; g_usbAudioInEnabled = false;
        g_usbAudioOutAvail = false; g_usbAudioOutRequested = false; g_usbAudioOutEnabled = false;
        g_state = ST_WIFI;
        if (xTaskCreatePinnedToCore(usbTask, "ic705usb", 6144, nullptr, 2, &g_task, 1) != pdPASS) { g_task = nullptr; fail(E_USB_INSTALL); return false; }
        return true;
    }
    if (!c.user[0]) { fail(E_NO_USER); return false; }
    if (c.mode == MODE_AP && !c.ssid[0]) { fail(E_NO_SSID); return false; }
    if (!g_txq) g_txq = xQueueCreate(8, 1 + CIV_MAX);
    if (!g_rxq) g_rxq = xQueueCreate(16, 1 + CIV_MAX);
    xQueueReset(g_txq);
    xQueueReset(g_rxq);
    g_state = ST_WIFI;
    if (xTaskCreatePinnedToCore(netTask, "ic705", 8192, nullptr, 2, &g_task, 1) != pdPASS) { g_task = nullptr; fail(E_SOCKET); return false; }
    return true;
}

static void stop() { g_stop = true; }

static void setAudioSink(AudioSink f) { g_audioSink = f; }
static bool audioReady() { return g_audReady; }
static void setAppName(const char* n) { g_appName = n; }

// API Audio USB (FT8Tab5, 02/12/2026) - vedi blocco "Audio USB (RX+TX)" piu'
// sopra per i limiti noti (mai provato su hardware vero). L'RX non ha
// bisogno di API dedicata: usa lo stesso setAudioSink() di sempre. Il TX
// usa nomi diversi da audioTxReady()/sendAudioPcm() (il percorso di rete
// qui sopra) apposta, per non confonderli: sono due motori indipendenti,
// scelti da Icom705Link in base a mode() (vedi radio_icom705_link.h).
static bool usbAudioRxAvailable() { return g_usbAudioInAvail; }
static bool usbAudioTxAvailable() { return g_usbAudioOutAvail; }

static void setUsbAudioTx(bool on) {
    if (!on) { s_aOutRingHead = s_aOutRingTail = s_aOutRingCount = 0; }
    g_usbAudioOutRequested = on;
}
static int sendAudioPcmUsb(const int16_t* pcm, int nSamples) {
    int queued = 0;
    for (int i = 0; i < nSamples; i++) {
        if (s_aOutRingCount >= AOUT_RING_SAMPLES) break;
        s_aOutRing[s_aOutRingHead] = pcm[i];
        s_aOutRingHead = (s_aOutRingHead + 1) % AOUT_RING_SAMPLES;
        s_aOutRingCount++;
        queued++;
    }
    return queued;
}
static int usbAudioTxQueuedSamples() { return s_aOutRingCount; }

static bool ready() { return g_state == ST_READY; }

// Modo corrente (AP/NET/USB), per chi fuori da questo modulo deve decidere
// se puo' toccare il WiFi (es. WifiMgr, novità v0.82): in MODE_AP la radio
// e' agganciata alla propria rete, non a quella di casa.
static Mode mode() { return (Mode) g_cfg.mode; }   // v1.81: cast esplicito (g_cfg.mode e' uint8_t: senza cast non compila)
static bool wifiActive() { return g_state >= ST_WIFI && g_state != ST_ERROR && g_cfg.mode != MODE_USB; }

static bool sendCiv(const uint8_t* f, uint8_t len) {
    if (g_state != ST_READY || len > CIV_MAX) return false;
    uint8_t b[1 + CIV_MAX];
    b[0] = len;
    memcpy(b + 1, f, len);
    bool ok = xQueueSend(g_txq, b, 0) == pdTRUE;
    if (ok) s_lastTx = millis();
    return ok;
}

// Vero se c'e' stato un vero scambio dati (TX o RX) negli ultimi windowMs -
// per l'iconina "scambio dati" della barra di stato (novità v0.83). Va letto
// dalla stessa unita' di compilazione dove vive radioLink (vedi nota su
// "static" vs "inline" in wifi_mgr.h/config.h per il perche').
static bool recentActivity(uint32_t windowMs = 600) {
    uint32_t now = millis();
    return (now - s_lastCtrlRx < windowMs) || (now - s_lastSerRx < windowMs) || (now - s_lastTx < windowMs);
}

// Un pacchetto ricevuto puo' contenere uno o piu' messaggi CI-V (FE FE ... FD)
static bool recvCiv(uint8_t* f, uint8_t& len) {
    if (!g_rxq) return false;
    uint8_t b[1 + CIV_MAX];
    if (xQueueReceive(g_rxq, b, 0) != pdTRUE) return false;
    len = b[0];
    memcpy(f, b + 1, len);
    return true;
}

// Scope/waterfall (comandi CI-V 27 xx, v1.06) - vedi handleScopeFrame()
// piu' sopra per le fonti citate e i limiti noti (DA VERIFICARE). Letture
// di sola copia: nessun lock, stesso spirito "volatile" del resto di
// questo file - nel peggiore dei casi un singolo sweep letto a meta' si
// vede come un fotogramma col rumore, accettabile per un display dal vivo.
static uint32_t scopeSeq() { return g_scopeSeq; }
static int scopeData(uint8_t* out, int maxLen) {
    int n = g_scopeLen;
    if (n > maxLen) n = maxLen;
    if (n > 0) memcpy(out, g_scopeBuf, (size_t)n);
    return n;
}
static uint8_t scopeMode() { return g_scopeMode; }
static double scopeF1Hz() { return g_scopeF1Hz; }
static double scopeF2Hz() { return g_scopeF2Hz; }
static bool scopeOutOfRange() { return g_scopeOutOfRange; }

static const char* stateText(int st) {
    switch (st) {
    case ST_IDLE: return "Non collegato";
    case ST_WIFI: return g_cfg.mode == MODE_USB ? "Avvio USB..." : "Collegamento WiFi...";
    case ST_HANDSHAKE: return g_cfg.mode == MODE_USB ? "Cerco la radio USB..." : "Contatto la radio...";
    case ST_LOGIN: return "Login...";
    case ST_AUTH: return "Autorizzazione...";
    case ST_OPEN: return "Apertura CI-V...";
    case ST_CIV: return "Avvio CI-V...";
    case ST_READY: return "COLLEGATO";
    default: return "ERRORE";
    }
}

static const char* errText(int e) {
    switch (e) {
    case E_NO_SSID: return "Manca il nome della rete del 705";
    case E_WIFI: return "Rete WiFi del 705 non raggiunta";
    case E_NO_IP: return "Indirizzo IP della radio mancante";
    case E_SOCKET: return "Errore interno di rete";
    case E_NO_REPLY: return "La radio non risponde (Remote ON?)";
    case E_LOGIN_TO: return "Login senza risposta";
    case E_BAD_AUTH: return "Utente o password errati";
    case E_BUSY: return "Radio occupata da un altro programma";
    case E_AUTH_TO: return "Autorizzazione senza risposta";
    case E_OPEN_TO: return "La radio non apre il CI-V";
    case E_CIV_HS: return "Canale CI-V non risponde";
    case E_LOST: return "Collegamento perso";
    case E_USB: return "USB non disponibile";
    case E_USB_INSTALL: return "USB host non avviato";
    case E_USB_NODEV: return "Radio USB non trovata";
    case E_USB_NOTCDC: return "Dispositivo USB non riconosciuto";
    case E_USB_SETUP: return "Porta CI-V USB non aperta";
    case E_NO_USER: return "Manca l'utente della radio";
    default: return "";
    }
}

} // namespace icom705
