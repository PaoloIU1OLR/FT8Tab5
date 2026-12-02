// ft8_audio_source.h - FT8Tab5: anello audio a 12 kHz (la frequenza che
// ft8_lib si aspetta, vedi ft8_engine.h) alimentato dalla radio collegata,
// sullo stesso schema gia' verificato da cw_assist_audio.h (OLR Suite
// Tab5): anello circolare + audio_decim.h::cwdec::Decim6 per la riduzione.
//
// *** SOLO IC-705 (WiFi) e' davvero alimentato in questa prima versione ***
// icom705::setAudioSink() (radio_icom705.h) e' un callback gia' scritto e,
// a quanto riferito dall'utente, verificato su hardware reale sia in modo
// AP sia in modo Rete: PCM 48 kHz mono, esattamente lo stesso usato da
// CW Assist. Qui si riusa pari pari, solo con Decim6 a fattore 4 (48 kHz
// -> 12 kHz) invece di 6 (-> 8 kHz).
//
// *** QMX/RedCorner: NESSUN audio per ora, solo CAT (frequenza/PTT) ***
// qmx::iqData() (qmx.h) NON e' un flusso PCM: restituisce lo spettro FFT
// gia' calcolato (g_iqMag[], 256 bin, per il pannello Spettro QMX) - i
// campioni grezzi arrivano negli URB isocroni dentro iqXferDone() e
// vengono consumati li' per la FFT, senza restare disponibili altrove.
// Inoltre quella pipeline si accende solo in modo Q9 1 (I/Q grezzo per il
// panadapter): per FT8 servirebbe l'audio DEMODULATO (Q9 0, il default),
// mai instradato da nessuna parte del codice attuale. Costruire un
// secondo tap sugli stessi URB (bypassando la FFT, aggiungendo un anello
// come questo) e' fattibile - la parte difficile (trovare/aprire
// l'interfaccia USB Audio giusta) e' gia' scritta in qmx.h - ma tocca
// codice USB isocrono delicato e MAI testato su hardware vero: si è
// scelto di non improvvisarlo alla cieca in questa prima versione.
// response(QmxAudioSource sotto) resta quindi un segnaposto che non
// fornisce mai campioni, cosi' il resto del motore (ft8_engine.h) e' gia'
// pronto per riceverli il giorno in cui questo tap viene scritto e
// verificato - vedi README.md, sezione "QMX: audio FT8 (TODO)".
#pragma once
#include <Arduino.h>
#include "audio_decim.h"
#include "radio_icom705.h"

namespace ft8audio {

// ~1.3 s di margine a 12 kHz (sufficiente: un blocco FT8 e' 1920 campioni,
// ~160 ms) - stessa logica di dimensionamento di cwassist::ring (li' erano
// ~0.5 s a 8 kHz).
static const int RING = 16384; // potenza di 2, per il mascheramento (& (RING-1))
static int16_t ring[RING];
static volatile uint32_t ringW = 0;
static uint32_t ringR = 0;
static uint32_t ringOver = 0;

static void ringPush(const int16_t *s, int n) {
  uint32_t w = ringW;
  for (int i = 0; i < n; i++) ring[(w + i) & (RING - 1)] = s[i];
  __sync_synchronize();
  ringW = w + n;
}

static int ringPop(int16_t *d, int maxN) {
  uint32_t w = ringW;
  __sync_synchronize();
  uint32_t avail = w - ringR;
  if (avail > (uint32_t) (RING - 1024)) { ringR = w - 4096; avail = 4096; ringOver++; }
  int n = avail < (uint32_t) maxN ? (int) avail : maxN;
  for (int i = 0; i < n; i++) d[i] = ring[(ringR + i) & (RING - 1)];
  ringR += n;
  return n;
}

// ---------------------------------------------------------------------------
//  Sorgente IC-705 (WiFi, 48 kHz PCM via icom705::setAudioSink) -> 12 kHz
// ---------------------------------------------------------------------------
static cwdec::Decim6 dec48;
static volatile bool icomSinkOn = false;

static void icomAudioSink(const int16_t *p, int n) { // chiamata dal compito di rete (48 kHz)
  if (!icomSinkOn) return;
  int16_t o[128];
  while (n > 0) {
    int c = n > 480 ? 480 : n; // 480 campioni in -> fino a 120 fuori (fattore 4)
    int m = dec48.process(p, c, o);
    ringPush(o, m);
    p += c; n -= c;
  }
}

// 02/12/2026: Source/curSource/running spostati QUI (prima stavano dopo
// icomStart()/icomStop(), piu' sotto) perche' ora icomStart()/icomStop()
// li toccano direttamente - vedi nota dentro icomStart() per il perche'.
enum Source { SRC_NONE = 0, SRC_ICOM705_WIFI = 1, SRC_QMX_USB = 2 };
static Source curSource = SRC_NONE;
static bool running = false;

static void icomStart() {
  dec48.begin(4, 48000.0f); // 48 kHz -> 12 kHz (ft8_lib vuole 12000 Hz, vedi ft8_engine.h)
  icomSinkOn = true;
  icom705::setAudioSink(icomAudioSink);
  // 02/12/2026: BUG reale segnalato dall'utente ("non c'e' un tasto per
  // abilitare la ricezione o se c'e' non si riesce a premere") - FT8Panel::
  // onEnter() (panel_ft8.h) e il tasto RX (quando lo si riaccende) chiamano
  // icomStart() DIRETTAMENTE, non start(Source) piu' sotto - che e' l'unico
  // altro punto che tocca "running". Risultato: icomSinkOn diventava true
  // (il callback veniva davvero registrato, l'audio scorreva) ma "running"
  // restava false per sempre perche' nessuno lo impostava qui - isRunning()
  // (letta dal tasto RX per decidere testo/colore della pillola e cosa fare
  // al tocco) tornava sempre false: la pillola mostrava "RX off" a vita e
  // ritoccarla richiamava solo di nuovo icomStart() (gia' attivo, nessun
  // effetto visibile) invece di fermarlo. Fix: icomStart()/icomStop() sono
  // ora la fonte di verita' anche per "running" e "curSource", cosi'
  // restano coerenti sia chiamati da qui sia da start()/stop() sotto.
  curSource = SRC_ICOM705_WIFI;
  running = true;
}
static void icomStop() {
  icomSinkOn = false;
  icom705::setAudioSink(nullptr);
  if (curSource == SRC_ICOM705_WIFI) running = false;
}

// ---------------------------------------------------------------------------
//  Sorgente QMX/RedCorner - segnaposto, vedi nota in testa al file (TODO)
// ---------------------------------------------------------------------------
namespace qmx_todo {
  static bool start() { return false; } // mai "pronta": niente audio da offrire
  static void stop() {}
}

// ---------------------------------------------------------------------------
//  Interfaccia per ft8_engine.h (Source/curSource/running ora dichiarati
//  piu' sopra, prima di icomStart()/icomStop() - vedi nota li')
// ---------------------------------------------------------------------------
static bool start(Source src) {
  icomStop(); qmx_todo::stop();
  ringR = ringW; // scarta quanto accumulato prima dell'avvio
  curSource = src;
  if (src == SRC_ICOM705_WIFI) { icomStart(); running = true; return true; }
  if (src == SRC_QMX_USB) { running = qmx_todo::start(); return running; } // sempre false per ora
  running = false;
  return false;
}

static void stop() {
  icomStop();
  qmx_todo::stop();
  running = false;
}

static bool isRunning() { return running; }
static Source source() { return curSource; }
static uint32_t overflowCount() { return ringOver; }

// Campioni a 12 kHz pronti nell'anello, convertiti in float [-1,1] per
// monitor_process() (ft8_lib non richiede una scala assoluta: usa solo
// magnitudini relative per Costas/soglia candidati - vedi demo/decode_ft8.c
// originale, che fa lo stesso partendo da un file WAV normalizzato allo
// stesso modo).
static int pullFloat(float *out, int maxN) {
  static int16_t tmp[1024];
  int want = maxN > 1024 ? 1024 : maxN;
  int n = ringPop(tmp, want);
  for (int i = 0; i < n; i++) out[i] = tmp[i] / 32768.0f;
  return n;
}

} // namespace ft8audio
