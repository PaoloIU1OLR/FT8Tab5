// qmx.h - collegamento alla QRP Labs QMX (e al RedCorner/uSDX+, stesso
// protocollo) via USB, CAT stile Kenwood TS-480 - PORTATO dalla OLR Suite
// Cardputer v2.8 dell'utente (file identico, novità v0.90): nessuna API
// M5Stack-specifica nell'originale, solo Arduino-ESP32/ESP-IDF puro,
// stessa infrastruttura USB Host nativa già usata da radio_icom705.h
// (confermato funzionante sul Tab5/ESP32-P4 - vedi nota OrcSDR nel piano
// di progetto). Qui cambia solo il framing dei pacchetti (ASCII
// terminato da ';', non binario CI-V).
//
// La QMX si presenta come porta seriale USB standard (CDC-ACM). Il
// firmware fa da host USB e invia comandi ASCII terminati da ';', ad
// esempio "FA00014074000;" per sintonizzarsi su 14.074 MHz. Supporta
// anche IF; (stato completo), MD; (modo), TX;/RX;.
//
// Il RedCorner dell'utente (ricetrasmettitore basato su uSDX+, uso
// "handtalk") usa lo stesso protocollo CAT Kenwood-style della QMX: sul
// Tab5 condivide questo stesso motore (vedi radio_qmx_link.h, radioType
// in config.h) esattamente come la Cardputer usa qmx:: anche per
// RT_TRUSDX, non solo per RT_QMX.
//
// *** Verifica incrociata (20/11/2026), nessun codice copiato ***: i FATTI
// di protocollo sotto sono presi dal manuale CAT ufficiale QRP Labs
// (qrp-labs.com/images/qmx/manuals/cat_1_04_003.pdf, pubblico) e confermati
// indipendentemente leggendo (non copiando - quel progetto e' GPLv3 dal
// 9/10/2026, il nostro qmx.h e' invece codice nostro portato dal Cardputer)
// il progetto open-source "QMX+ Panadapter" di Steffen Lav OZ1LAV
// (github.com/SteffenLav/qmx-panadapter, file main/cat/cat.c):
//  - Identita' USB della QMX/QMX+: VID 0x0483 / PID 0xA34C (vedi
//    QMX_KNOWN_VID/PID sotto - usata solo per un'etichetta diagnostica più
//    precisa, MAI come filtro: il RedCorner/uSDX+ ha quasi certamente un
//    VID/PID diverso - probabile chip USB-seriale generico CH340/CP210x -
//    e la scelta di quale radio e' "attiva" resta quella dell'utente in
//    Settaggi, non un'esclusione automatica).
//  - Baud CAT atteso dal manuale/da quel progetto: 38400, non 115200 come
//    impostiamo sotto in usbTask() (lc[] in LINE_CODING). Probabilmente
//    irrilevante: su una UART virtuale CDC-ACM il baud configurato spesso
//    non viene nemmeno letto dal firmware del dispositivo (e' quel che
//    succede su molti microcontrollori con CDC nativo) - ma e' un punto
//    preciso da riverificare al primo collegamento vero (vedi "Prossimi
//    passi" nel piano di progetto: se FA;/MD; non arrivano, provare prima
//    a cambiare qui 0xC2,0x01 che e' 115200 in LE, in 0x00,0x96 che e' 38400).
//  - La QMX espone IN REALTA' due interfacce CDC sulla stessa connessione
//    USB (porta CAT principale all'interfaccia 0, una seconda porta seriale
//    a partire dall'interfaccia 5) - usbFindCdc() sotto prende la PRIMA
//    trovata, che e' quella giusta per il CAT; nota qui solo per non
//    sorprendersi se in futuro serve la seconda porta.
//  - Comando "Q9 1;" (abilita l'uscita I/Q grezza sulla scheda audio USB
//    della QMX, classe UAC 48kHz, al posto dell'audio demodulato): quando
//    annotato qui (v0.96) era ancora un'idea futura fuori scope; da v1.16 e'
//    davvero implementato - vedi il blocco "I/Q USB (panadapter QMX)" piu'
//    sotto per il motore completo (CAT + streaming isocrono + FFT nostra).
//
// *** ATTENZIONE (stessa regola "static vs inline" di v0.82/v0.83) ***:
// questo modulo usa variabili `static` (non `inline`) - va incluso SOLO
// da file che finiscono nella stessa translation unit del .ino (qui:
// tramite radio_qmx_link.h, incluso solo dal .ino e dai pannelli, mai da
// wifi_mgr.cpp/config.cpp).

#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <math.h>
#include "usb/usb_host.h"
#include "esp_intr_alloc.h"
#include "fft_lite.h"

namespace qmx {

// Identita' USB nota della QRP Labs QMX/QMX+ (fonte: manuale CAT QRP Labs,
// vedi nota a inizio file) - solo per l'etichetta diagnostica in
// g_radioName, non un filtro: non escludere mai un CDC con VID/PID diverso,
// potrebbe essere il RedCorner/uSDX+ dell'utente.
static const uint16_t QMX_KNOWN_VID = 0x0483;
static const uint16_t QMX_KNOWN_PID = 0xA34C;

enum State { ST_IDLE = 0, ST_WIFI, ST_READY, ST_ERROR };
enum Err { E_NONE = 0, E_USB, E_USB_INSTALL, E_USB_NODEV, E_USB_NOTCDC, E_USB_SETUP, E_LOST };

struct Config { uint8_t dummy; };

static volatile int  g_state = ST_IDLE;
static volatile int  g_err = E_NONE;
static volatile bool g_stop = false;
static char          g_radioName[32] = "";   // v1.90: era [17] ma vi si copiava "QMX/RedCorner (CDC generico)" (29 byte): scrittura oltre il buffer
static Config        g_cfg;
static TaskHandle_t  g_task = nullptr;
static QueueHandle_t g_txq = nullptr, g_rxq = nullptr;
static const int     CAT_MAX = 48;
static volatile uint32_t g_rxFrames = 0;

static volatile uint32_t g_freq = 0;        // Hz, VFO A
static volatile uint8_t  g_mode = 0;        // 1=LSB 2=USB 3=CW 4=FM 5=AM 6=FSK 7=CWR
static volatile bool     g_tx = false;

// Timestamp TX/RX (novità v0.90, non presenti sulla Cardputer): per
// l'iconina "scambio dati" della barra di stato (status_bar.h, vedi
// RadioLink::recentActivity() - stesso schema di radio_icom705.h v0.83).
static volatile uint32_t s_lastTx = 0, s_lastRx = 0;

// ---------------------------------------------------------------------------
//  I/Q USB (panadapter QMX) - v1.16: NUOVO, prima vera FFT del progetto
// ---------------------------------------------------------------------------
// La QMX/QMX+ espone, sulla stessa presa USB-C usata per il CAT, anche una
// seconda interfaccia USB Audio Class (UAC) standard - confermato dalla
// pagina prodotto QRP Labs pubblica ("24-bit 48 ksps USB sound card") e da
// una segnalazione pubblica su un forum SDR di un utente QMX+ che la vede
// come dispositivo audio USB generico in gqrx/SDR++. Normalmente quella
// interfaccia porta l'audio demodulato; il comando CAT "Q9 1;" (manuale CAT
// QRP Labs ufficiale, pubblico: "Q9: Get/Set IQ Mode - Set IQ Mode: 1
// enables IQ Mode... In IQ Mode, the raw I & Q samples...") la commuta sui
// campioni I/Q grezzi invece dell'audio - stesso meccanismo usato dal
// progetto GPLv3 "QMX+ Panadapter" di Steffen Lav OZ1LAV, letto (non
// copiato, vedi nota v0.96 sopra) solo come conferma indipendente che
// l'interfaccia e' davvero una UAC standard e non qualcosa di proprietario.
//
// *** DA VERIFICARE AL PRIMO COLLEGAMENTO VERO *** (nessun hardware
// disponibile, tutto scritto "alla cieca" come il resto del progetto prima
// di dicembre 2026) - questo e' il punto PIU' incerto del progetto finora,
// piu' ancora dello scope CI-V del 705 (v1.06), perche' qui si parla
// direttamente con un endpoint USB isocrono scritto da zero, mai testato:
//  - quale alt-setting dell'interfaccia AudioStreaming sia quella "giusta"
//    (qui si prende semplicemente la prima con banda > 0 in usbFindIq() -
//    l'alt-setting 0 e' quasi sempre "zero banda", usata da UAC per
//    disattivare lo stream quando non in uso, quindi va scartata, ma non e'
//    garantito che la prima alternativa utile sia quella attiva di default);
//  - se il canale sinistro sia davvero I e il destro Q (assunto dalle
//    convenzioni generiche SDR-su-USB-audio trovate online, NON confermato
//    in modo specifico per la QMX - se lo spettro risultasse "specchiato"
//    rispetto alla frequenza sintonizzata, provare a scambiare i due canali
//    in iqXferDone() sotto);
//  - se 48000 Hz sia davvero il sample rate attivo di default o se serva
//    mandare un comando UAC SET_CUR esplicito (qui NON mandato, si assume il
//    default - vedi g_iqSampleRateHz);
//  - l'endpoint di feedback per la sincronizzazione del clock campioni (UAC
//    "synchronous"/"asynchronous"/"adaptive", bmAttributes dell'endpoint)
//    NON e' gestito qui: si assume un flusso semplice senza correzione di
//    deriva. Su sessioni brevi (qualche minuto) probabilmente non e' un
//    problema visibile; su sessioni lunghe potrebbe accumulare un offset
//    di frequenza visualizzata - da verificare quanto conti in pratica;
//  - se la risposta "Q9n;" al comando Q9 arrivi davvero nel formato assunto
//    da parseLine() sotto (un solo carattere numerico dopo "Q9").
//
// Risultato: 256 bin (fftshift, DC/VFO al centro), stile identico a
// icom705::scopeData() cosi' il pannello Spettro QMX riusa quasi parola per
// parola il disegno gia' scritto per il pannello Spettro IC-705 (v1.06).
static const int IQ_FFT_N = 256;
static volatile bool     g_iqRequested = false;   // richiesto dall'utente (setIqMode) - letto solo dentro usbTask()
static volatile bool     g_iqEnabled   = false;   // stato effettivo (transfer isocroni in volo)
static volatile bool     g_iqConfirmed = false;   // risposta "Q9n;" vista e coerente con g_iqEnabled
static volatile bool     g_iqAvail     = false;   // interfaccia audio USB trovata su questo dispositivo
static volatile uint32_t g_iqSeq       = 0;
static uint8_t  g_iqMag[IQ_FFT_N];                 // spettro pronto, 0-255, fftshift (centro = VFO)
static volatile double   g_iqSampleRateHz = 48000.0;  // *** DA VERIFICARE: assunto, vedi nota sopra ***

static float s_iqRe[IQ_FFT_N], s_iqIm[IQ_FFT_N];
static int   s_iqFill = 0;
static fftlite::Plan s_iqPlan;

// Seconda interfaccia (Audio Streaming) dello STESSO dispositivo USB CDC
// gia' aperto da usbFindCdc()/usbTask() - non un device/client separato.
static uint8_t  s_iqIntf = 0, s_iqAlt = 0, s_iqEp = 0;
static uint16_t s_iqMps = 0;
static bool     s_iqClaimed = false;
static const int IQ_XFERS = 3, IQ_PKTS = 4;        // qualche transfer in volo, valore di comodo
static usb_transfer_t *s_iqXfer[IQ_XFERS] = {nullptr, nullptr, nullptr};

static void iqRunFft() {
  fftlite::planInit(s_iqPlan, IQ_FFT_N);
  fftlite::hannWindow(s_iqRe, IQ_FFT_N);
  fftlite::hannWindow(s_iqIm, IQ_FFT_N);
  fftlite::transform(s_iqPlan, s_iqRe, s_iqIm);
  float mags[IQ_FFT_N];
  float maxV = 1.0f;
  for (int i = 0; i < IQ_FFT_N; i++) {
    float m = sqrtf(s_iqRe[i] * s_iqRe[i] + s_iqIm[i] * s_iqIm[i]);
    mags[i] = m;
    if (m > maxV) maxV = m;
  }
  // Scala relativa al picco del blocco corrente (nessuna media tra blocchi,
  // nessuna calibrazione assoluta in dB/S-unit) - *** DA VERIFICARE se serva
  // qualcosa di piu' stabile una volta visto come si comporta su hardware
  // vero ***, stesso spirito "semplificazione dichiarata" di altre parti
  // del progetto (es. ripristino Doppler in v0.80).
  for (int i = 0; i < IQ_FFT_N; i++) {
    int shifted = (i + IQ_FFT_N / 2) % IQ_FFT_N;   // fftshift: bin centrale = DC = frequenza VFO
    float db = 20.0f * log10f(mags[shifted] / maxV + 1e-6f);  // <= 0 dB
    float norm = (db + 60.0f) / 60.0f;              // -60..0 dB -> 0..1 (intervallo arbitrario)
    if (norm < 0) norm = 0;
    if (norm > 1) norm = 1;
    g_iqMag[i] = (uint8_t) (norm * 255.0f);
  }
  g_iqSeq = g_iqSeq + 1;
}

static void iqXferDone(usb_transfer_t *t) {
  if (g_iqEnabled && t->status == USB_TRANSFER_STATUS_COMPLETED) {
    for (int k = 0; k < t->num_isoc_packets; k++) {
      int n = t->isoc_packet_desc[k].actual_num_bytes;
      if (n <= 0) continue;
      uint8_t *d = t->data_buffer + k * s_iqMps;
      // 16 bit stereo LE: sinistro=I destro=Q, *** DA VERIFICARE, vedi nota
      // sopra *** (se lo spettro risulta "ribaltato", scambiare li<->qi).
      int pairs = n / 4;
      for (int i = 0; i < pairs; i++) {
        int16_t li = (int16_t) (d[i * 4 + 0] | (d[i * 4 + 1] << 8));
        int16_t qi = (int16_t) (d[i * 4 + 2] | (d[i * 4 + 3] << 8));
        if (s_iqFill < IQ_FFT_N) {
          s_iqRe[s_iqFill] = (float) li;
          s_iqIm[s_iqFill] = (float) qi;
          s_iqFill++;
        }
        if (s_iqFill >= IQ_FFT_N) {
          iqRunFft();
          s_iqFill = 0;
        }
      }
    }
  }
  if (g_iqEnabled && t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED) {
    t->num_bytes = s_iqMps * IQ_PKTS;
    for (int k = 0; k < IQ_PKTS; k++) t->isoc_packet_desc[k].num_bytes = s_iqMps;
    usb_host_transfer_submit(t);
  }
}

// ---------------------------------------------------------------------------
//  USB CDC-ACM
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
static char s_lineBuf[CAT_MAX];
static int s_lineLen = 0;

static const char* errText(int e) {
    switch (e) {
        case E_NONE: return "Nessun errore";
        case E_USB: return "Errore USB";
        case E_USB_INSTALL: return "USB host non disponibile";
        case E_USB_NODEV: return "Nessun dispositivo USB rilevato";
        case E_USB_NOTCDC: return "Dispositivo USB non riconosciuto come QMX/RedCorner";
        case E_USB_SETUP: return "Impossibile aprire la porta CAT";
        case E_LOST: return "Collegamento USB perso";
        default: return "Errore";
    }
}
static const char* stateText(int s) {
    switch (s) {
        case ST_IDLE: return "non collegato";
        case ST_WIFI: return "ricerca USB";
        case ST_READY: return "collegato";
        case ST_ERROR: return "errore";
        default: return "";
    }
}

static void fail(int e) { g_err = e; g_state = ST_ERROR; }

// Parse una linea CAT ricevuta dalla QMX/RedCorner
static void parseLine(const char* s, int n) {
    if (n < 2) return;
    if (s[0] == 'F' && s[1] == 'A' && n >= 13) {
        // FA + 11 cifre = frequenza Hz
        uint64_t f = 0;
        for (int i = 2; i < 13; i++) if (s[i] >= '0' && s[i] <= '9') f = f * 10 + (s[i] - '0');
        g_freq = (uint32_t)f;
    } else if (s[0] == 'M' && s[1] == 'D' && n >= 3) {
        g_mode = (uint8_t)(s[2] - '0');
    } else if (s[0] == 'I' && s[1] == 'F' && n >= 38) {
        // Formato IF: FFFFFFFFFFF SSSSSS OOOO [1 char] T [MM]...
        // offset 2..13 = freq (11 cifre)
        uint64_t f = 0;
        for (int i = 2; i < 13; i++) if (s[i] >= '0' && s[i] <= '9') f = f * 10 + (s[i] - '0');
        if (f > 0) g_freq = (uint32_t)f;
        // offset 28 (circa): TX/RX indicator (0 RX, 1 TX)
        if (n > 28 && (s[28] == '0' || s[28] == '1')) g_tx = (s[28] == '1');
        // offset 29: modo (1-9)
        if (n > 29 && s[29] >= '1' && s[29] <= '9') g_mode = (uint8_t)(s[29] - '0');
    } else if (s[0] == 'T' && s[1] == 'X') {
        g_tx = true;
    } else if (s[0] == 'R' && s[1] == 'X') {
        g_tx = false;
    } else if (s[0] == 'Q' && s[1] == '9' && n >= 3) {
        // Riscontro al comando "Q9 x;" (novità v1.16) - *** DA VERIFICARE:
        // formato della risposta assunto "Q9n;" (un solo carattere dopo
        // Q9), vedi nota "I/Q USB" piu' sopra ***.
        g_iqConfirmed = (s[2] == (g_iqRequested ? '1' : '0'));
    }
    g_rxFrames++;
    s_lastRx = millis();
}

static void usbFeed(const uint8_t* d, int n) {
    for (int i = 0; i < n; i++) {
        char c = (char)d[i];
        if (c == ';' || c == '\n' || c == '\r') {
            if (s_lineLen > 0) { parseLine(s_lineBuf, s_lineLen); s_lineLen = 0; }
        } else if (s_lineLen < CAT_MAX - 1) {
            s_lineBuf[s_lineLen++] = c;
        } else { s_lineLen = 0; }
    }
}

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
static void usbInDone(usb_transfer_t* t) {
    if (t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes > 0) usbFeed(t->data_buffer, t->actual_num_bytes);
    if (!g_stop && !s_usbGone && t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED) {
        t->num_bytes = s_usbMps;
        usb_host_transfer_submit(t);
    }
}
static void usbOutDone(usb_transfer_t*) { s_usbOutBusy = false; }
static void usbCtrlDone(usb_transfer_t* t) { s_usbCtrlOk = (t->status == USB_TRANSFER_STATUS_COMPLETED); s_usbCtrlDone = true; }

static bool usbCdcRequest(uint8_t req, uint16_t value, const uint8_t* data, uint16_t len) {
    usb_setup_packet_t* sp = (usb_setup_packet_t*)s_usbCtrl->data_buffer;
    sp->bmRequestType = 0x21; sp->bRequest = req; sp->wValue = value;
    sp->wIndex = s_usbIntfComm; sp->wLength = len;
    if (len) memcpy(s_usbCtrl->data_buffer + sizeof(usb_setup_packet_t), data, len);
    s_usbCtrl->num_bytes = sizeof(usb_setup_packet_t) + len;
    s_usbCtrl->device_handle = s_usbDev;
    s_usbCtrl->bEndpointAddress = 0; s_usbCtrl->callback = usbCtrlDone; s_usbCtrlDone = false;
    if (usb_host_transfer_submit_control(s_usbClient, s_usbCtrl) != ESP_OK) return false;
    uint32_t t0 = millis();
    while (!s_usbCtrlDone && millis() - t0 < 1000) usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(10));
    return s_usbCtrlDone && s_usbCtrlOk;
}

static bool usbFindCdc(const usb_config_desc_t* cfg) {
    const uint8_t* p = (const uint8_t*)cfg; int total = cfg->wTotalLength;
    int commNum = -1, dataNum = -1; uint8_t epIn = 0, epOut = 0; uint16_t mps = 64;
    int curIntf = -1, curClass = -1;
    for (int off = 0; off + 2 <= total; off += p[off]) {
        uint8_t len = p[off], type = p[off + 1]; if (len < 2) break;
        if (type == 0x04 && off + 9 <= total) {
            curIntf = p[off + 2]; curClass = p[off + 5];
            if (curClass == 0x02 && commNum < 0) commNum = curIntf;
            if (curClass == 0x0A && dataNum < 0 && commNum >= 0) dataNum = curIntf;
        } else if (type == 0x05 && off + 7 <= total && curIntf == dataNum && dataNum >= 0 && curClass == 0x0A) {
            uint8_t addr = p[off + 2], attr = p[off + 3] & 0x03;
            uint16_t m = p[off + 4] | (p[off + 5] << 8);
            if (attr == 0x02) {
                if ((addr & 0x80) && !epIn) { epIn = addr; mps = m & 0x7FF; }
                if (!(addr & 0x80) && !epOut) epOut = addr;
            }
        }
    }
    if (commNum < 0 || dataNum < 0 || !epIn || !epOut) return false;
    s_usbIntfComm = commNum; s_usbIntfData = dataNum; s_usbEpIn = epIn; s_usbEpOut = epOut;
    s_usbMps = mps ? mps : 64; return true;
}

// Cerca, nello STESSO descrittore di configurazione gia' letto da
// usbFindCdc() sopra, un'interfaccia Audio Streaming (classe 0x01) con un
// endpoint isocrono IN a banda non nulla (l'alt-setting 0 di UAC e' quasi
// sempre "zero banda", usata per disattivare lo stream - va scartata, vedi
// nota "I/Q USB" piu' sopra per i punti ancora da verificare).
static bool usbFindIq(const usb_config_desc_t* cfg) {
    const uint8_t* p = (const uint8_t*)cfg; int total = cfg->wTotalLength;
    int curIntf = -1, curAlt = -1, curClass = -1;
    uint8_t bestIntf = 0, bestAlt = 0, bestEp = 0; uint16_t bestMps = 0;
    for (int off = 0; off + 2 <= total; off += p[off]) {
        uint8_t len = p[off], type = p[off + 1]; if (len < 2) break;
        if (type == 0x04 && off + 9 <= total) {
            curIntf = p[off + 2]; curAlt = p[off + 3]; curClass = p[off + 5];
        } else if (type == 0x05 && off + 7 <= total && curClass == 0x01 /* AUDIO */) {
            uint8_t addr = p[off + 2], attr = p[off + 3] & 0x03;
            uint16_t m = p[off + 4] | (p[off + 5] << 8);
            if (attr == 0x01 && (addr & 0x80) && m > bestMps) {
                bestIntf = (uint8_t) curIntf; bestAlt = (uint8_t) curAlt; bestEp = addr; bestMps = m;
            }
        }
    }
    if (bestMps == 0) return false;
    s_iqIntf = bestIntf; s_iqAlt = bestAlt; s_iqEp = bestEp; s_iqMps = bestMps;
    return true;
}

// ---------------------------------------------------------------------------
//  Audio USB (TX) - FT8Tab5 (02/12/2026), su richiesta esplicita dell'utente
//  ("l'audio...deve sfruttare la porta USB se la connessione e' USB"):
//  endpoint isocrono OUT della stessa interfaccia Audio Streaming di
//  usbFindIq() sopra, trovato con la STESSA logica di scansione descrittori
//  (nessuna differenza nel protocollo USB standard tra IN e OUT) - ma con un
//  livello di fiducia molto piu' basso: usbFindIq()/il suo endpoint IN sono
//  verificati su hardware vero, questo endpoint OUT no. Il manuale CAT QRP
//  Labs conferma che la QMX ha una scheda audio USB "48ksps 24-bit stereo"
//  BIDIREZIONALE (la stessa che usa WSJT-X su PC), quindi un endpoint
//  isocrono OUT deve esistere da qualche parte nella config - ma formato
//  esatto sul filo (qui si assume PCM 16 bit mono, come il percorso di rete
//  del 705), eventuale necessita' di un endpoint di feedback isocrono (non
//  implementato sotto) e comportamento reale della QMX quando riceve questo
//  stream restano *** DA VERIFICARE al primo collegamento vero ***. Se il
//  risultato non torna, il modo piu' veloce per capire cosa c'e' davvero e'
//  loggare qui il config descriptor grezzo, non indovinare altri valori.
// ---------------------------------------------------------------------------
static volatile bool g_audioOutAvail     = false;  // interfaccia trovata (usbFindAudioOut)
static volatile bool g_audioOutRequested = false;  // ft8_tx_audio.h vuole trasmettere ora
static volatile bool g_audioOutEnabled   = false;  // stream isocrono OUT davvero in volo

static uint8_t  s_outIntf = 0, s_outAlt = 0, s_outEp = 0;
static uint16_t s_outMps  = 0;
static bool     s_outClaimed = false;
static const int OUT_XFERS = 3, OUT_PKTS = 4;
static usb_transfer_t *s_outXfer[OUT_XFERS] = {nullptr, nullptr, nullptr};

// Ring buffer PCM 16 bit mono: un solo produttore (queueAudioPcm(), chiamata
// da ft8_tx_audio.h fuori dal task USB) e un solo consumatore (outXferDone(),
// dentro il task USB) - stessa disciplina "niente mutex, campi separati" di
// g_iqMag/s_iqFill sopra. 4800 campioni = 100ms a 48kHz, margine comodo
// rispetto alla cadenza di loop() (~20ms) che lo tiene rifornito.
static const int OUT_RING_SAMPLES = 4800;
static int16_t  s_outRing[OUT_RING_SAMPLES];
static volatile int s_outRingHead = 0, s_outRingTail = 0, s_outRingCount = 0;

static bool usbFindAudioOut(const usb_config_desc_t* cfg) {
    const uint8_t* p = (const uint8_t*)cfg; int total = cfg->wTotalLength;
    int curIntf = -1, curAlt = -1, curClass = -1;
    uint8_t bestIntf = 0, bestAlt = 0, bestEp = 0; uint16_t bestMps = 0;
    for (int off = 0; off + 2 <= total; off += p[off]) {
        uint8_t len = p[off], type = p[off + 1]; if (len < 2) break;
        if (type == 0x04 && off + 9 <= total) {
            curIntf = p[off + 2]; curAlt = p[off + 3]; curClass = p[off + 5];
        } else if (type == 0x05 && off + 7 <= total && curClass == 0x01 /* AUDIO */) {
            uint8_t addr = p[off + 2], attr = p[off + 3] & 0x03;
            uint16_t m = p[off + 4] | (p[off + 5] << 8);
            // Differenza dall'IN sopra: qui si cerca OUT, cioe' bit 0x80 di
            // addr A ZERO (per l'IN serve acceso).
            if (attr == 0x01 && !(addr & 0x80) && m > bestMps) {
                bestIntf = (uint8_t) curIntf; bestAlt = (uint8_t) curAlt; bestEp = addr; bestMps = m;
            }
        }
    }
    if (bestMps == 0) return false;
    s_outIntf = bestIntf; s_outAlt = bestAlt; s_outEp = bestEp; s_outMps = bestMps;
    return true;
}

static void outXferDone(usb_transfer_t *t) {
    if (g_audioOutEnabled && t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED) {
        // Riempie ogni pacchetto isocrono dal ring buffer; se non c'e'
        // abbastanza audio in coda, completa con silenzio (zeri) - lo
        // stream isocrono OUT va tenuto vivo comunque (molti dispositivi UAC
        // si aspettano un flusso continuo una volta scelto l'alt-setting).
        uint8_t* d = t->data_buffer;
        const int bytesPerSample = 2;  // 16 bit mono - *** DA VERIFICARE, vedi nota sopra ***
        for (int k = 0; k < OUT_PKTS; k++) {
            int wantSamples = s_outMps / bytesPerSample;
            uint8_t* pk = d + k * s_outMps;
            int i = 0;
            for (; i < wantSamples && s_outRingCount > 0; i++) {
                int16_t v = s_outRing[s_outRingTail];
                s_outRingTail = (s_outRingTail + 1) % OUT_RING_SAMPLES;
                s_outRingCount--;
                pk[i * 2] = (uint8_t) (v & 0xFF);
                pk[i * 2 + 1] = (uint8_t) ((v >> 8) & 0xFF);
            }
            for (; i < wantSamples; i++) { pk[i * 2] = 0; pk[i * 2 + 1] = 0; }  // silenzio di riempimento
            t->isoc_packet_desc[k].num_bytes = s_outMps;
        }
        t->num_bytes = s_outMps * OUT_PKTS;
        usb_host_transfer_submit(t);
    }
}

static bool audioOutStart() {
    if (!s_usbDev || !s_usbClient || !g_audioOutAvail) return false;
    if (!s_outClaimed) {
        if (usb_host_interface_claim(s_usbClient, s_usbDev, s_outIntf, s_outAlt) != ESP_OK) return false;
        s_outClaimed = true;
    }
    s_outRingHead = s_outRingTail = s_outRingCount = 0;
    for (int i = 0; i < OUT_XFERS; i++) {
        if (!s_outXfer[i]) {
            if (usb_host_transfer_alloc(s_outMps * OUT_PKTS, OUT_PKTS, &s_outXfer[i]) != ESP_OK) return false;
        }
        usb_transfer_t* t = s_outXfer[i];
        t->device_handle = s_usbDev;
        t->bEndpointAddress = s_outEp;
        t->callback = outXferDone;
        t->num_bytes = s_outMps * OUT_PKTS;
        memset(t->data_buffer, 0, s_outMps * OUT_PKTS);  // primo giro: silenzio, niente spazzatura in aria
        for (int k = 0; k < OUT_PKTS; k++) t->isoc_packet_desc[k].num_bytes = s_outMps;
        g_audioOutEnabled = true;  // va messo a true PRIMA di submit: il callback lo controlla
        if (usb_host_transfer_submit(t) != ESP_OK) { g_audioOutEnabled = false; return false; }
    }
    return true;
}

static void audioOutStop() {
    g_audioOutEnabled = false;
    // Interfaccia lasciata "claimed" come per l'I/Q (iqStop()) - rilasciata
    // solo in usbCloseDevice().
}

static void usbCloseDevice() {
    if (s_usbIn) { usb_host_endpoint_halt(s_usbDev, s_usbEpIn); usb_host_endpoint_flush(s_usbDev, s_usbEpIn); usb_host_endpoint_clear(s_usbDev, s_usbEpIn); }
    for (int i = 0; i < 20; i++) usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(5));
    if (s_iqClaimed && s_usbDev) { usb_host_interface_release(s_usbClient, s_usbDev, s_iqIntf); s_iqClaimed = false; }
    for (int i = 0; i < IQ_XFERS; i++) if (s_iqXfer[i]) { usb_host_transfer_free(s_iqXfer[i]); s_iqXfer[i] = nullptr; }
    g_iqEnabled = false; g_iqRequested = false; g_iqAvail = false;
    if (s_outClaimed && s_usbDev) { usb_host_interface_release(s_usbClient, s_usbDev, s_outIntf); s_outClaimed = false; }
    for (int i = 0; i < OUT_XFERS; i++) if (s_outXfer[i]) { usb_host_transfer_free(s_outXfer[i]); s_outXfer[i] = nullptr; }
    g_audioOutEnabled = false; g_audioOutRequested = false; g_audioOutAvail = false;
    if (s_usbDev) {
        usb_host_interface_release(s_usbClient, s_usbDev, s_usbIntfData);
        usb_host_device_close(s_usbClient, s_usbDev);
        s_usbDev = nullptr;
    }
    if (s_usbIn) { usb_host_transfer_free(s_usbIn); s_usbIn = nullptr; }
    if (s_usbOut) { usb_host_transfer_free(s_usbOut); s_usbOut = nullptr; }
    if (s_usbCtrl) { usb_host_transfer_free(s_usbCtrl); s_usbCtrl = nullptr; }
}

// Avvia/ferma davvero lo streaming isocrono - chiamate SOLO da dentro
// usbTask() (vedi poll di g_iqRequested nel suo loop principale piu' sotto):
// usb_host_client_*/usb_host_interface_claim operano sullo stesso client
// usato da quel task, quindi tutte le chiamate USB vere restano in un solo
// task, stessa disciplina "static vs inline/una sola translation unit" gia'
// documentata altrove nel progetto - qui si applica anche alla proprieta'
// del thread, non solo alla visibilita' delle variabili.
static bool iqStart() {
    if (!s_usbDev || !s_usbClient || !g_iqAvail) return false;
    if (!s_iqClaimed) {
        if (usb_host_interface_claim(s_usbClient, s_usbDev, s_iqIntf, s_iqAlt) != ESP_OK) return false;
        s_iqClaimed = true;
    }
    fftlite::planInit(s_iqPlan, IQ_FFT_N);
    s_iqFill = 0;
    for (int i = 0; i < IQ_XFERS; i++) {
        if (!s_iqXfer[i]) {
            if (usb_host_transfer_alloc(s_iqMps * IQ_PKTS, IQ_PKTS, &s_iqXfer[i]) != ESP_OK) return false;
        }
        usb_transfer_t* t = s_iqXfer[i];
        t->device_handle = s_usbDev;
        t->bEndpointAddress = s_iqEp;
        t->callback = iqXferDone;
        t->num_bytes = s_iqMps * IQ_PKTS;
        for (int k = 0; k < IQ_PKTS; k++) t->isoc_packet_desc[k].num_bytes = s_iqMps;
        g_iqEnabled = true;   // va messo a true PRIMA di submit: il callback lo controlla
        if (usb_host_transfer_submit(t) != ESP_OK) { g_iqEnabled = false; return false; }
    }
    return true;
}

static void iqStop() {
    g_iqEnabled = false;
    // Niente usb_host_interface_release() qui apposta: resta "claimed" cosi'
    // non va ri-fatto ad ogni accensione/spegnimento dal pannello - viene
    // rilasciata solo alla disconnessione completa, in usbCloseDevice().
}

static void usbTask(void*) {
    g_state = ST_WIFI;
    if (!s_usbInstalled) {
        usb_host_config_t hc = {}; hc.skip_phy_setup = false; hc.intr_flags = ESP_INTR_FLAG_LEVEL1;
        esp_err_t r = usb_host_install(&hc);
        if (r != ESP_OK && r != ESP_ERR_INVALID_STATE) { fail(E_USB_INSTALL); g_task = nullptr; vTaskDelete(nullptr); return; }
        if (r == ESP_OK) xTaskCreatePinnedToCore(usbLibTaskFn, "usblib", 4096, nullptr, 3, &s_usbLibTask, 0);
        s_usbInstalled = true;
    }
    usb_host_client_config_t cc = {}; cc.is_synchronous = false; cc.max_num_event_msg = 5;
    cc.async.client_event_callback = usbClientEvent; cc.async.callback_arg = nullptr;
    s_usbNewAddr = 0; s_usbGone = false; s_lineLen = 0;
    if (usb_host_client_register(&cc, &s_usbClient) != ESP_OK) { fail(E_USB_INSTALL); g_task = nullptr; vTaskDelete(nullptr); return; }

    bool ok = false; uint32_t t0 = millis(), lastScan = 0;
    while (!g_stop && !ok && millis() - t0 < 12000) {
        usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(50));
        if (millis() - lastScan < 300) continue;
        lastScan = millis();
        uint8_t list[8]; int nd = 0;
        if (usb_host_device_addr_list_fill(8, list, &nd) != ESP_OK) continue;
        for (int i = 0; i < nd && !ok; i++) {
            usb_device_handle_t h = nullptr;
            const usb_device_desc_t* dd = nullptr;
            const usb_config_desc_t* cd = nullptr;
            if (usb_host_device_open(s_usbClient, list[i], &h) != ESP_OK) continue;
            if (usb_host_get_device_descriptor(h, &dd) == ESP_OK &&
                usb_host_get_active_config_descriptor(h, &cd) == ESP_OK && usbFindCdc(cd)) {
                s_usbDev = h;
                // Etichetta diagnostica (novità v0.96): VID/PID noto della
                // QMX/QMX+ -> "QMX", altro CDC -> probabile RedCorner/uSDX+
                // (chip USB-seriale generico) - vedi nota a inizio file.
                // Non cambia la logica di collegamento, solo cosa si vede
                // in Settaggi/log quando qualcosa non va (es. cavo
                // sbagliato, o radio diversa da quella selezionata).
                if (dd->idVendor == QMX_KNOWN_VID && dd->idProduct == QMX_KNOWN_PID)
                    snprintf(g_radioName, sizeof(g_radioName), "%s", "QMX");
                else
                    snprintf(g_radioName, sizeof(g_radioName), "%s", "QMX/RedCorner (CDC generico)");
                // Novità v1.16: la stessa descrizione USB puo' contenere anche
                // l'interfaccia audio I/Q (vedi blocco "I/Q USB" sopra) - se non
                // c'e' (es. RedCorner/uSDX+ senza UAC), il pannello Spettro QMX
                // lo segnala e basta, nessun impatto sul CAT.
                g_iqAvail = usbFindIq(cd);
                // Stessa scansione, direzione OUT - vedi nota "Audio USB (TX)"
                // sopra per il livello di fiducia (molto piu' basso dell'IN).
                g_audioOutAvail = usbFindAudioOut(cd);
                ok = true;
            } else usb_host_device_close(s_usbClient, h);
        }
        if (!ok && nd > 0 && millis() - t0 > 6000) break;
    }
    if (g_stop) { usb_host_client_deregister(s_usbClient); s_usbClient = nullptr; g_state = ST_IDLE; g_err = E_NONE; g_task = nullptr; vTaskDelete(nullptr); return; }
    if (!ok) {
        uint8_t list[8]; int nd = 0; usb_host_device_addr_list_fill(8, list, &nd);
        fail(nd > 0 ? E_USB_NOTCDC : E_USB_NODEV);
        usb_host_client_deregister(s_usbClient); s_usbClient = nullptr; g_task = nullptr; vTaskDelete(nullptr); return;
    }
    s_usbGone = false;

    ok = usb_host_interface_claim(s_usbClient, s_usbDev, s_usbIntfData, 0) == ESP_OK &&
         usb_host_transfer_alloc(64, 0, &s_usbCtrl) == ESP_OK &&
         usb_host_transfer_alloc(s_usbMps, 0, &s_usbIn) == ESP_OK &&
         usb_host_transfer_alloc(64, 0, &s_usbOut) == ESP_OK;
    if (ok) {
        // QMX usa 115200 8N1 di default. DTR=1 e RTS=1 per abilitare la seriale CDC
        const uint8_t lc[7] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};
        usbCdcRequest(0x20, 0, lc, 7);
        usbCdcRequest(0x22, 0x0003, nullptr, 0);          // DTR=1 RTS=1
        s_usbIn->device_handle = s_usbDev; s_usbIn->bEndpointAddress = s_usbEpIn;
        s_usbIn->callback = usbInDone; s_usbIn->num_bytes = s_usbMps;
        ok = usb_host_transfer_submit(s_usbIn) == ESP_OK;
    }
    if (!ok) { fail(E_USB_SETUP); usbCloseDevice(); usb_host_client_deregister(s_usbClient); s_usbClient = nullptr; g_task = nullptr; vTaskDelete(nullptr); return; }

    g_state = ST_READY;
    // Richiesta iniziale: freq VFO A e modo
    const char* init = "FA;MD;";
    for (const char* p = init; *p; ++p) {
        uint8_t m[1 + CAT_MAX]; m[0] = 1; m[1] = *p;
        xQueueSend(g_txq, m, 0);
    }
    while (!g_stop && !s_usbGone) {
        usb_host_client_handle_events(s_usbClient, pdMS_TO_TICKS(5));
        // Novità v1.16: accende/spegne davvero lo streaming I/Q qui, nel
        // task che possiede il client USB (vedi nota su iqStart()/iqStop()
        // sopra) - setIqMode() nell'API pubblica si limita a marcare
        // g_iqRequested e mandare il comando CAT.
        if (g_iqRequested != g_iqEnabled) {
            if (g_iqRequested) iqStart(); else iqStop();
        }
        if (g_audioOutRequested != g_audioOutEnabled) {
            if (g_audioOutRequested) audioOutStart(); else audioOutStop();
        }
        uint8_t m[1 + CAT_MAX];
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
    usb_host_client_deregister(s_usbClient); s_usbClient = nullptr;
    if (g_stop) { g_state = ST_IDLE; g_err = E_NONE; }
    g_task = nullptr; vTaskDelete(nullptr);
}

// ---------------------------------------------------------------------------
//  API pubblica
// ---------------------------------------------------------------------------
static bool busy() { return g_state != ST_IDLE && g_state != ST_ERROR && g_task != nullptr; }
static bool ready() { return g_state == ST_READY; }

// Vero se c'e' stato un vero scambio CAT (TX o RX) negli ultimi windowMs -
// per l'iconina "scambio dati" della barra di stato (novità v0.90, stesso
// schema di radio_icom705.h::recentActivity() in v0.83).
static bool recentActivity(uint32_t windowMs = 600) {
    uint32_t now = millis();
    return (now - s_lastRx < windowMs) || (now - s_lastTx < windowMs);
}

static void sendCat(const char* cmd) {
    if (!g_txq || !cmd) return;
    int n = strlen(cmd); if (n <= 0 || n >= CAT_MAX) return;
    uint8_t m[1 + CAT_MAX]; m[0] = (uint8_t)n; memcpy(m + 1, cmd, n);
    if (xQueueSend(g_txq, m, 0) == pdTRUE) s_lastTx = millis();
}
static void setFreq(uint32_t hz) {
    char b[16]; snprintf(b, sizeof(b), "FA%011lu;", (unsigned long)hz);
    sendCat(b);
}
static void setMode(uint8_t civMode) {
    // mappa i codici CI-V ai codici Kenwood: LSB=1 USB=2 CW=3 FM=4 AM=5 RTTY=6 CWR=7
    uint8_t k = 2;    // default USB
    switch (civMode) {
        case 0x00: k = 1; break;  // LSB
        case 0x01: k = 2; break;  // USB
        case 0x03: k = 3; break;  // CW
        case 0x04: k = 6; break;  // RTTY
        case 0x05: k = 4; break;  // FM
        case 0x07: k = 7; break;  // CW-R
        case 0x08: k = 9; break;  // RTTY-R
        case 0x02: k = 5; break;  // AM
    }
    char b[8]; snprintf(b, sizeof(b), "MD%u;", k);
    sendCat(b);
}
static uint32_t getFreq() { return g_freq; }
static uint8_t  getMode() { return g_mode; }
static bool     isTx()    { return g_tx; }

// API I/Q (novità v1.16, panadapter QMX) - vedi blocco "I/Q USB" piu' sopra.
// setIqMode() si limita a mandare il comando CAT e a marcare la richiesta:
// l'accensione/spegnimento vera dello streaming isocrono avviene dentro
// usbTask() (stessa disciplina "una sola translation unit possiede le
// chiamate USB" di tutto il resto del file).
static void setIqMode(bool on) {
    sendCat(on ? "Q9 1;" : "Q9 0;");
    g_iqConfirmed = false;
    g_iqRequested = on;
}
static bool     iqAvailable()     { return g_iqAvail; }
static bool     iqEnabled()       { return g_iqEnabled; }
static bool     iqConfirmed()     { return g_iqConfirmed; }
static uint32_t iqSeq()           { return g_iqSeq; }
static double   iqSampleRateHz()  { return g_iqSampleRateHz; }
static int iqData(uint8_t* out, int maxLen) {
    int n = IQ_FFT_N; if (n > maxLen) n = maxLen;
    if (n > 0) memcpy(out, g_iqMag, (size_t) n);
    return n;
}

// API Audio USB TX (FT8Tab5, 02/12/2026) - vedi blocco "Audio USB (TX)" piu'
// sopra per i limiti noti (endpoint OUT mai provato su hardware vero).
// Usata da ft8_tx_audio.h, simmetrica a come setIqMode()/iqAvailable() sopra
// sono usate dal pannello Spettro.
static bool audioTxAvailable() { return g_audioOutAvail; }
static bool audioTxActive()    { return g_audioOutEnabled; }

// Accende/spegne lo streaming isocrono OUT - l'avvio/arresto vero avviene
// dentro usbTask() (stessa disciplina "una sola translation unit possiede le
// chiamate USB" di iqStart()/iqStop() sopra), qui si marca solo la richiesta.
static void setAudioTx(bool on) {
    if (!on) { s_outRingHead = s_outRingTail = s_outRingCount = 0; }
    g_audioOutRequested = on;
}

// Accoda campioni PCM 16 bit mono nel ring buffer - non bloccante, scarta
// l'eccesso se il ring e' pieno (non dovrebbe succedere se il chiamante
// rispetta la cadenza di loop(), vedi ft8_tx_audio.h::serviceUsbAudio() -
// 02/12/2026: la QMX passa oggi per quel percorso generico via RadioLink,
// vedi radio_qmx_link.h).
// Ritorna quanti campioni sono stati davvero accodati.
static int queueAudioPcm(const int16_t* pcm, int nSamples) {
    int queued = 0;
    for (int i = 0; i < nSamples; i++) {
        if (s_outRingCount >= OUT_RING_SAMPLES) break;
        s_outRing[s_outRingHead] = pcm[i];
        s_outRingHead = (s_outRingHead + 1) % OUT_RING_SAMPLES;
        s_outRingCount++;
        queued++;
    }
    return queued;
}
static int audioTxQueuedSamples() { return s_outRingCount; }

static void start(const Config& cfg) {
    if (g_task) return;
    g_cfg = cfg; g_err = E_NONE; g_stop = false; g_rxFrames = 0;
    g_freq = 0; g_mode = 0; g_tx = false; g_radioName[0] = 0;
    g_iqRequested = false; g_iqEnabled = false; g_iqConfirmed = false; g_iqAvail = false;
    g_audioOutRequested = false; g_audioOutEnabled = false; g_audioOutAvail = false;
    if (!g_txq) g_txq = xQueueCreate(16, 1 + CAT_MAX);
    if (!g_rxq) g_rxq = xQueueCreate(16, 1 + CAT_MAX);
    xTaskCreatePinnedToCore(usbTask, "qmxcat", 6144, nullptr, 4, &g_task, 1);
}

static void stop() {
    g_stop = true;
    uint32_t t0 = millis();
    while (g_task && millis() - t0 < 3000) delay(10);
    g_state = ST_IDLE; g_err = E_NONE;
}

}   // namespace qmx
