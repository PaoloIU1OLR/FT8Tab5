// ft8_tx_audio.h - FT8Tab5: sintesi del tono FT8 (GFSK a 8 toni) a partire
// dai simboli prodotti da ft8_encode() (ft8_lib), e consegna alla radio per
// due vie alternative (vedi "Come arriva l'audio alla radio" sotto).
//
// *** Come arriva l'audio alla radio ***
// Prima stesura (01/12/2026): un solo percorso, l'uscita cuffia/linea del
// Tab5 (M5.Speaker.playRaw) con un cavo audio TRS/TRRS verso l'ingresso
// microfono/dati della radio (SP/MIC sul 705, Mic/PTT sulla QMX) - il PTT
// passa comunque da CAT (RadioLink::setPtt(), non VOX), quindi il livello
// audio non deve far scattare nulla.
//
// 02/12/2026: aggiunto un secondo percorso, su richiesta esplicita
// dell'utente ("entrambi i metodi in base alla connessione: se connesso via
// USB tutto via USB, se connesso via WiFi AP gestito tramite WiFi") - per il
// 705 collegato in WiFi (AP o Rete), l'audio TX viene inviato via rete alla
// radio con icom705::sendAudioPcm() (radio_icom705.h), SENZA bisogno di
// nessun cavo audio - simmetrico a come arriva gia' l'audio RX (vedi
// ft8_audio_source.h). playIcomNetwork()/serviceNetwork() sotto implementano
// questo percorso; play() (M5.Speaker) resta per il caso via cavo (QMX, o
// 705 scelto via cavo invece che WiFi). Il chiamante (ft8_engine.h::send())
// decide quale dei due usare in base a icom705::mode().
//
// *** Audio TX della QMX via USB non ancora implementato ***
// La QMX ha una vera scheda audio USB bidirezionale (confermato dalla
// documentazione ufficiale QRP Labs: "48ksps 24-bit stereo" - e' cosi' che
// WSJT-X su PC le manda l'audio FT8), ma qmx.h in questo progetto apre oggi
// SOLO l'endpoint isocrono IN (per il pannello Spettro QMX, mai l'uscita):
// serve un endpoint isocrono OUT nuovo, con la sua stessa interfaccia/
// alt-setting UAC da scoprire sul dispositivo vero (vedi i tanti *** DA
// VERIFICARE *** gia' in qmx.h sull'endpoint IN, scoperto per tentativi).
// Non essendoci hardware qui per scoprire quell'alt-setting senza rischiare
// di scrivere codice USB isocrono sbagliato (e magari disturbare l'IN che
// invece gia' funziona), questa parte resta da fare come prossimo passo
// dedicato, non improvvisata qui alla cieca - stesso approccio gia' usato
// per il resto del progetto (vedi nota "QMX: audio FT8 (TODO)" in
// ft8_audio_source.h). Lo stesso vale per il 705 collegato via USB (oggi
// quella modalita' fa solo CI-V, niente audio): finche' non e' pronta,
// scegliere il 705 in WiFi (AP o Rete) per la TX via rete, oppure il cavo
// audio con qualunque radio per play().
//
// synth_gfsk() qui sotto e' PORTATA (non riscritta) da demo/gen_ft8.c del
// repository kgoba/ft8_lib (MIT, Karlis Goba) - e' il generatore di
// riferimento usato dal tool a riga di comando "gen_ft8" della libreria
// stessa, non fa parte della libreria compilata (src/ft8_lib) ma e' lecito
// portarla qui sotto la stessa licenza MIT (vedi LICENSE-ft8_lib.txt).
//
// *** DA VERIFICARE sul Tab5 vero ***
//  - FT8TX_SAMPLE_RATE e' stata portata da 12000 a 48000 Hz (02/12/2026):
//    oltre a essere la frequenza che la sessione audio di rete del 705 si
//    aspetta (vedi radio_icom705.h), 48000 e' anche una delle frequenze piu'
//    comuni per i codec audio (a differenza dei 12000 "insoliti" di prima),
//    quindi dovrebbe risolvere anche il dubbio originale sulla riproduzione
//    pulita lato M5.Speaker/ES8388 - resta comunque da ascoltare sul campo.
//  - Il livello per M5.Speaker.playRaw() e' pensato per cuffie, non per un
//    ingresso mic a bassa impedenza: serve quasi certamente un partitore
//    resistivo esterno sul cavo, non e' un problema di firmware.
//  - Il volume (M5.Speaker.setVolume()) non e' impostato qui: come notato in
//    panels/panel_cw.h di OLR Suite Tab5, "MAI M5.Speaker.setVolume() -
//    suonava al volume di default" - va deciso quando si sente il risultato
//    reale, probabilmente diverso dal volume comodo per l'orecchio umano.
//  - Il percorso di rete (playIcomNetwork()/serviceNetwork()) non e' mai
//    stato provato: ne' il formato dei pacchetti (vedi radio_icom705.h per
//    le fonti), ne' il ritmo di invio (qui scandito dal loop() principale
//    ogni ~20ms, non da un task dedicato a 48kHz esatti come fa cp705
//    apposta per evitare artefatti sulla portante - FT8 dovrebbe tollerare
//    meglio di un tono CW continuo questa minore regolarita', ma va
//    verificato ascoltando il segnale trasmesso).
#pragma once
#include <Arduino.h>
#include <M5Unified.h>
#include <math.h>
#include <esp_heap_caps.h>
#include "radio_icom705.h"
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
// Due percorsi di consegna, scelti dal chiamante (ft8_engine.h::send(), in
// base a icom705::mode()) - vedi nota in testa al file. Un solo "sink" attivo
// alla volta: s_sink ricorda quale, cosi' isPlaying()/stop() sanno dove
// guardare senza che il chiamante debba ripetere la scelta ad ogni verifica.
// ---------------------------------------------------------------------------
enum Sink { SINK_NONE = 0, SINK_SPEAKER = 1, SINK_ICOM_NET = 2 };
static Sink s_sink = SINK_NONE;

// Percorso via cavo (QMX, o 705 se scelto via cavo invece che WiFi): non
// bloccante, M5.Speaker.playRaw accoda e ritorna subito - vedi isPlaying()
// per sapere quando e' finita. Il chiamante deve aver gia' alzato il PTT
// (RadioLink::setPtt) PRIMA di chiamare questa funzione, e abbassarlo solo
// dopo che isPlaying() torna false.
static bool play() {
  if (!s_pcm || s_pcmLen <= 0) return false;
  if (!M5.Speaker.playRaw(s_pcm, (size_t) s_pcmLen, (uint32_t) FT8TX_SAMPLE_RATE, false, 1, -1, true)) return false;
  s_sink = SINK_SPEAKER;
  return true;
}

// Percorso via rete (705 in WiFi, AP o Rete): non bloccante allo stesso modo,
// ma qui "in riproduzione" e' simulato a orologio (icom705::sendAudioPcm()
// scrive su un socket, non "suona" nulla da solo) - serviceNetwork() va
// richiamata spesso (ft8_engine.h::pollTx(), ogni giro di loop()) per
// mandare i campioni al ritmo giusto, vedi nota in testa al file sul ritmo
// di invio non ancora verificato.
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

static bool isPlaying() {
  if (s_sink == SINK_SPEAKER) return M5.Speaker.isPlaying();
  if (s_sink == SINK_ICOM_NET) { serviceNetwork(); return s_netSent < s_pcmLen; }
  return false;
}

static void stop() {
  if (s_sink == SINK_SPEAKER) M5.Speaker.stop();
  s_sink = SINK_NONE;
}

} // namespace ft8tx
