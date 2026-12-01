// ft8_tx_audio.h - FT8Tab5: sintesi del tono FT8 (GFSK a 8 toni) a partire
// dai simboli prodotti da ft8_encode() (ft8_lib), e riproduzione tramite
// l'altoparlante/uscita cuffia del Tab5 (M5Unified, M5.Speaker.playRaw).
//
// *** Come arriva l'audio alla radio ***
// Qui si genera solo il segnale audio (lo stesso tono che WSJT-X manderebbe
// alla scheda audio di un PC); portarlo alla radio e' compito del cablaggio
// esterno, non del firmware: uscita cuffia/linea del Tab5 (jack 3.5mm,
// codec ES8388 di bordo) -> ingresso microfono/dati della radio (SP/MIC sul
// 705, Mic/PTT sulla QMX) con un cavo audio TRS/TRRS adatto. Il PTT invece
// passa da CAT (RadioLink::setPtt(), non da VOX - vedi radio_icom705_link.h/
// radio_qmx_link.h) cosi' non serve che il livello audio sia tarato per far
// scattare un VOX.
//
// synth_gfsk() qui sotto e' PORTATA (non riscritta) da demo/gen_ft8.c del
// repository kgoba/ft8_lib (MIT, Karlis Goba) - e' il generatore di
// riferimento usato dal tool a riga di comando "gen_ft8" della libreria
// stessa, non fa parte della libreria compilata (src/ft8_lib) ma e' lecito
// portarla qui sotto la stessa licenza MIT (vedi LICENSE-ft8_lib.txt).
//
// *** DA VERIFICARE sul Tab5 vero ***
//  - M5.Speaker.playRaw() a 12000 Hz: frequenza insolita, non tra le piu'
//    comuni (44100/48000/16000) - se il codec ES8388 non la riproduce pulita,
//    generare invece a 16000 Hz (basta cambiare FT8TX_SAMPLE_RATE qui sotto:
//    synth_gfsk() accetta qualunque signal_rate) e verificare che il livello
//    in uscita sia adatto all'ingresso microfono della radio (serve quasi
//    certamente attenuare: l'uscita cuffia di un Tab5 e' pensata per cuffie,
//    non per un ingresso mic a bassa impedenza - un partitore resistivo
//    esterno e' probabilmente necessario, non e' un problema di firmware).
//  - Il volume (M5.Speaker.setVolume()) non e' impostato qui: come notato in
//    panels/panel_cw.h di OLR Suite Tab5, "MAI M5.Speaker.setVolume() -
//    suonava al volume di default" - va deciso quando si sente il risultato
//    reale, probabilmente diverso dal volume comodo per l'orecchio umano.
#pragma once
#include <Arduino.h>
#include <M5Unified.h>
#include <math.h>
#include <esp_heap_caps.h>
extern "C" {
  #include "src/ft8/constants.h"
  #include "src/ft8/encode.h"
}

namespace ft8tx {

static const int FT8TX_SAMPLE_RATE = 12000; // vedi nota sopra se va cambiata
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

// Avvia la riproduzione (non bloccante: M5.Speaker.playRaw accoda e
// ritorna subito - vedi isPlaying() per sapere quando e' finita). Il
// chiamante (ft8_engine.h) deve aver gia' alzato il PTT (RadioLink::setPtt)
// PRIMA di chiamare questa funzione, e abbassarlo solo dopo che isPlaying()
// torna false.
static bool play() {
  if (!s_pcm || s_pcmLen <= 0) return false;
  return M5.Speaker.playRaw(s_pcm, (size_t) s_pcmLen, (uint32_t) FT8TX_SAMPLE_RATE, false, 1, -1, true);
}

static bool isPlaying() { return M5.Speaker.isPlaying(); }
static void stop() { M5.Speaker.stop(); }

} // namespace ft8tx
