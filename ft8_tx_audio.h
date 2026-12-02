// ft8_tx_audio.h - FT8Tab5: sintesi del tono FT8 (GFSK a 8 toni) a partire
// dai simboli prodotti da ft8_encode() (ft8_lib), e consegna alla radio SOLO
// per via digitale (vedi "Come arriva l'audio alla radio" sotto).
//
// *** Come arriva l'audio alla radio ***
// Prima stesura (01/12/2026): un solo percorso, l'uscita cuffia/linea del
// Tab5 (M5.Speaker.playRaw) con un cavo audio TRS/TRRS verso l'ingresso
// microfono/dati della radio.
//
// 02/12/2026: TOLTO il cavo audio, su richiesta esplicita dell'utente
// ("l'audio non deve essere mandato tramite uscita audio ma deve sfruttare
// la porta CI-V/USB se la connessione e' USB, oppure le porte UDP se in
// WiFi") - niente piu' uscita cuffia/jack in nessun caso, solo percorsi
// digitali diretti verso la radio:
//  - 705 in WiFi (AP o Rete): icom705::sendAudioPcm() (radio_icom705.h) manda
//    l'audio sulla stessa sessione UDP gia' usata per l'audio RX (vedi
//    ft8_audio_source.h) - playIcomNetwork()/serviceNetwork() sotto. Formato
//    pacchetti confermato da due fonti indipendenti (vedi radio_icom705.h),
//    ma mai provato in aria.
//  - QMX via USB e 705 via USB: percorso USB GENERICO (playUsbAudio()/
//    serviceUsbAudio() sotto, aggiunto 02/12/2026), che non sa quale radio
//    concreta ha dietro - passa semplicemente per RadioLink::
//    usbAudioTxStart()/usbAudioTxPush()/usbAudioTxQueued()/usbAudioTxStop()
//    (radio_link.h), implementate da QmxLink (qmx.h) e da Icom705Link
//    (radio_icom705.h) avvolgendo ciascuna il proprio motore USB. Entrambi i
//    motori usano la stessa tecnica di scansione descrittori (endpoint
//    isocrono di classe Audio nel config descriptor), ma NESSUNO dei due e'
//    mai stato provato su hardware vero - fiducia molto piu' bassa del
//    percorso di rete sopra e, per la QMX, anche piu' bassa del suo stesso
//    endpoint IN (gia' confermato funzionante per il pannello Spettro).
// In tutti i casi dove manca un percorso digitale pronto (oggi es. RedCorner/
// uSDX+ senza interfaccia audio USB), ft8_engine.h::send() RIFIUTA di
// trasmettere invece di accendere il PTT a vuoto (niente modulazione vera
// dietro).
//
// synth_gfsk() qui sotto e' PORTATA (non riscritta) da demo/gen_ft8.c del
// repository kgoba/ft8_lib (MIT, Karlis Goba) - e' il generatore di
// riferimento usato dal tool a riga di comando "gen_ft8" della libreria
// stessa, non fa parte della libreria compilata (src/ft8_lib) ma e' lecito
// portarla qui sotto la stessa licenza MIT (vedi LICENSE-ft8_lib.txt).
//
// *** DA VERIFICARE sul Tab5 vero ***
//  - FT8TX_SAMPLE_RATE e' 48000 Hz, la frequenza che la sessione audio di
//    rete del 705 si aspetta (vedi radio_icom705.h) - resta valida anche per
//    un futuro percorso USB (QMX/705: entrambi "48ksps" di fabbrica).
//  - Il percorso di rete (playIcomNetwork()/serviceNetwork()) non e' mai
//    stato provato: ne' il formato dei pacchetti (vedi radio_icom705.h per
//    le fonti), ne' il ritmo di invio (qui scandito dal loop() principale
//    ogni ~20ms, non da un task dedicato a 48kHz esatti come fa cp705
//    apposta per evitare artefatti sulla portante - FT8 dovrebbe tollerare
//    meglio di un tono CW continuo questa minore regolarita', ma va
//    verificato ascoltando il segnale trasmesso).
#pragma once
#include <Arduino.h>
#include <math.h>
#include <esp_heap_caps.h>
#include "radio_icom705.h"
#include "radio_link.h"
extern "C" {
  #include "src/ft8/constants.h"
  #include "src/ft8/encode.h"
}

namespace ft8tx {

static const int FT8TX_SAMPLE_RATE = 48000; // vedi nota sopra: prima era 12000
static const float FT8TX_SYMBOL_BT = 2.0f;  // GFSK BT per FT8 (da ft8_lib/demo/gen_ft8.c)
static const float FT8TX_AUDIO_FREQ_HZ = 1500.0f; // tono base (centro banda utile FT8, spostabile)

static const float GFSK_CONST_K = 5.336446f; // == pi * sqrt(2 / log(2)), da gen_ft8.c

// Porta identica da demo/gen_ft8.c (gfsk_pulse)
static void gfskPulse(int n_spsym, float symbol_bt, float *pulse) {
  for (int i = 0; i < 3 * n_spsym; ++i) {
    float t = i / (float) n_spsym - 1.5f;
    float arg1 = GFSK_CONST_K * symbol_bt * (t + 0.5f);
    float arg2 = GFSK_CONST_K * symbol_bt * (t - 0.5f);
    pulse[i] = (erff(arg1) - erff(arg2)) / 2;
  }
}

// Porta identica da demo/gen_ft8.c (synth_gfsk), solo rinominata per lo
// stile del progetto; stessa matematica, stesso risultato.
// signal deve avere spazio per n_sym * round(signal_rate*symbol_period) campioni.
static void synthGfsk(const uint8_t *symbols, int n_sym, float f0, float symbol_bt,
                       float symbol_period, int signal_rate, float *signal) {
  int n_spsym = (int) (0.5f + signal_rate * symbol_period);
  int n_wave = n_sym * n_spsym;
  float hmod = 1.0f;

  float *dphi = (float *) malloc((size_t) (n_wave + 2 * n_spsym) * sizeof(float));
  float *pulse = (float *) malloc((size_t) (3 * n_spsym) * sizeof(float));
  if (!dphi || !pulse) { free(dphi); free(pulse); return; } // PSRAM esaurita: niente TX invece di un crash

  float dphi_peak = 2 * (float) M_PI * hmod / n_spsym;
  for (int i = 0; i < n_wave + 2 * n_spsym; ++i) dphi[i] = 2 * (float) M_PI * f0 / signal_rate;

  gfskPulse(n_spsym, symbol_bt, pulse);

  for (int i = 0; i < n_sym; ++i) {
    int ib = i * n_spsym;
    for (int j = 0; j < 3 * n_spsym; ++j) dphi[j + ib] += dphi_peak * symbols[i] * pulse[j];
  }
  for (int j = 0; j < 2 * n_spsym; ++j) {
    dphi[j] += dphi_peak * pulse[j + n_spsym] * symbols[0];
    dphi[j + n_sym * n_spsym] += dphi_peak * pulse[j] * symbols[n_sym - 1];
  }

  float phi = 0;
  for (int k = 0; k < n_wave; ++k) {
    signal[k] = sinf(phi);
    phi = fmodf(phi + dphi[k + n_spsym], 2 * (float) M_PI);
  }

  int n_ramp = n_spsym / 8;
  for (int i = 0; i < n_ramp; ++i) {
    float env = (1 - cosf(2 * (float) M_PI * i / (2 * n_ramp))) / 2;
    signal[i] *= env;
    signal[n_wave - 1 - i] *= env;
  }

  free(dphi);
  free(pulse);
}

// ---------------------------------------------------------------------------
//  Buffer di uscita (PSRAM: ~310 KB a 12 kHz per un periodo FT8 intero)
// ---------------------------------------------------------------------------
static int16_t *s_pcm = nullptr;
static int      s_pcmLen = 0;

// Genera il PCM per i 79 toni FT8 (tones[], da ft8_encode()) e lo mette in
// s_pcm pronto per play(). Non suona nulla da solo: chiamare play() dopo.
// Ritorna false se manca memoria (s_pcm resta quello precedente, se c'era).
static bool prepare(const uint8_t *tones79) {
  float symbol_period = FT8_SYMBOL_PERIOD; // 0.160 s, da ft8/constants.h
  int n_spsym = (int) (0.5f + FT8TX_SAMPLE_RATE * symbol_period);
  int n_wave = FT8_NN * n_spsym; // FT8_NN = 79

  float *signal = (float *) heap_caps_malloc((size_t) n_wave * sizeof(float), MALLOC_CAP_SPIRAM);
  if (!signal) signal = (float *) malloc((size_t) n_wave * sizeof(float)); // ripiego se la PSRAM non e' disponibile/configurata
  if (!signal) return false;

  synthGfsk(tones79, FT8_NN, FT8TX_AUDIO_FREQ_HZ, FT8TX_SYMBOL_BT, symbol_period, FT8TX_SAMPLE_RATE, signal);

  if (s_pcm) { free(s_pcm); s_pcm = nullptr; }
  s_pcm = (int16_t *) heap_caps_malloc((size_t) n_wave * sizeof(int16_t), MALLOC_CAP_SPIRAM);
  if (!s_pcm) s_pcm = (int16_t *) malloc((size_t) n_wave * sizeof(int16_t));
  if (!s_pcm) { free(signal); return false; }

  for (int i = 0; i < n_wave; i++) {
    float v = signal[i] * 30000.0f; // margine sotto 32767 per evitare clipping sui picchi dell'inviluppo
    if (v > 32000.f) v = 32000.f;
    if (v < -32000.f) v = -32000.f;
    s_pcm[i] = (int16_t) v;
  }
  s_pcmLen = n_wave;
  free(signal);
  return true;
}

// ---------------------------------------------------------------------------
// Due percorsi di consegna digitale, scelti dal chiamante (ft8_engine.h::
// send(), in base a usesNetworkAudioTx()/usesUsbAudioTx() della radio attiva
// - vedi radio_link.h). Un solo sink attivo alla volta: s_sink ricorda quale,
// cosi' isPlaying()/stop() sanno dove guardare senza che il chiamante debba
// ripetere la scelta ad ogni verifica. Niente piu' cavo/uscita audio, vedi
// nota in testa al file.
// ---------------------------------------------------------------------------
enum Sink { SINK_NONE = 0, SINK_ICOM_NET = 1, SINK_USB_RADIO = 2 };
static Sink s_sink = SINK_NONE;

// --- 705 in WiFi: via rete (UDP) -------------------------------------------
// Non bloccante: qui "in riproduzione" e' simulato a orologio
// (icom705::sendAudioPcm() scrive su un socket, non "suona" nulla da solo) -
// serviceNetwork() va richiamata spesso (ft8_engine.h::pollTx(), ogni giro di
// loop()) per mandare i campioni al ritmo giusto, vedi nota in testa al file
// sul ritmo di invio non ancora verificato.
static uint32_t s_netStartMs = 0;
static int      s_netSent = 0;

static bool playIcomNetwork() {
  if (!s_pcm || s_pcmLen <= 0) return false;
  if (!icom705::audioTxReady()) return false;  // sessione audio non ancora pronta: niente TX a vuoto
  s_sink = SINK_ICOM_NET;
  s_netStartMs = millis();
  s_netSent = 0;
  return true;
}

static void serviceNetwork() {
  if (s_sink != SINK_ICOM_NET) return;
  uint32_t elapsedMs = millis() - s_netStartMs;
  int wantSent = (int) ((uint64_t) elapsedMs * FT8TX_SAMPLE_RATE / 1000);
  if (wantSent > s_pcmLen) wantSent = s_pcmLen;
  int toSend = wantSent - s_netSent;
  if (toSend <= 0) return;
  const int kChunkCap = 960;  // ~20ms a 48kHz: un giro di loop() tipico, vedi nota in testa al file
  if (toSend > kChunkCap) toSend = kChunkCap;
  icom705::sendAudioPcm(s_pcm + s_netSent, toSend);
  s_netSent += toSend;
}

// --- QMX o 705, via USB: ring buffer verso lo stream isocrono OUT -----------
// Generico apposta (RadioLink::usbAudioTx*(), vedi radio_link.h): non sa se
// dietro c'e' la QMX (qmx.h) o il 705 via USB (radio_icom705.h), due motori
// USB host completamente indipendenti con la stessa forma di API. Qui non
// serve un ritmo manuale a orologio come per la rete: il ring buffer della
// radio e' drenato dalle sottomissioni isocrone reali (il loro tempo lo
// detta l'hardware USB, non noi) - serviceUsbAudio() si limita a tenerlo
// pieno il piu' possibile, ogni giro di loop(). isPlaying() resta vera
// finche' il PCM non e' stato tutto accodato E il ring si e' svuotato
// (altrimenti si rischia di togliere il PTT mentre l'ultimo pezzetto e'
// ancora in volo).
static RadioLink* s_usbRadio = nullptr;
static int        s_usbSent = 0;

static bool playUsbAudio(RadioLink* radio) {
  if (!s_pcm || s_pcmLen <= 0) return false;
  if (!radio || !radio->usbAudioTxStart()) return false;  // interfaccia audio USB non trovata su questa radio
  s_usbRadio = radio;
  s_sink = SINK_USB_RADIO;
  s_usbSent = 0;
  return true;
}

static void serviceUsbAudio() {
  if (s_sink != SINK_USB_RADIO || !s_usbRadio) return;
  if (s_usbSent >= s_pcmLen) return;
  s_usbSent += s_usbRadio->usbAudioTxPush(s_pcm + s_usbSent, s_pcmLen - s_usbSent);
}

static bool isPlaying() {
  if (s_sink == SINK_ICOM_NET) { serviceNetwork(); return s_netSent < s_pcmLen; }
  if (s_sink == SINK_USB_RADIO) {
    serviceUsbAudio();
    return s_usbSent < s_pcmLen || (s_usbRadio && s_usbRadio->usbAudioTxQueued() > 0);
  }
  return false;
}

static void stop() {
  if (s_sink == SINK_USB_RADIO && s_usbRadio) s_usbRadio->usbAudioTxStop();
  s_sink = SINK_NONE;
  s_usbRadio = nullptr;
}

} // namespace ft8tx
