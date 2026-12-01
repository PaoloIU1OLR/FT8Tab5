// fft_lite.h - FFT radice-2 (Cooley-Tukey) scritta da zero per questo
// progetto, in virgola mobile, pensata per blocchi piccoli (default N=256,
// vedi IQ_FFT_N in qmx.h) - non e' una libreria general-purpose, solo
// quello che serve al pannello Spettro della QMX (v1.16).
//
// Algoritmo didattico/di pubblico dominio (Cooley-Tukey radice-2,
// decimazione in tempo con bit-reversal) - nessuna riga copiata da
// nessuna libreria o progetto terzo. Prima vera FFT del progetto: per
// l'IC-705 (v1.06) non serve mai, perche' e' la RADIO stessa a calcolare
// lo spettro e a mandarlo via CI-V (vedi radio_icom705.h) - qui serve
// davvero, perche' la QMX manda solo campioni I/Q grezzi (vedi qmx.h,
// blocco "I/Q USB").
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

namespace fftlite {

// Tabella di bit-reversal e dei fattori di rotazione (twiddle) per una data
// dimensione N (potenza di 2), calcolata una sola volta - planInit() e'
// idempotente se richiamata con lo stesso N.
struct Plan {
  int n = 0;
  int logN = 0;
  uint16_t *rev = nullptr;
  float *cosT = nullptr;
  float *sinT = nullptr;
};

static inline int ilog2(int n) {
  int l = 0;
  while ((1 << l) < n) l++;
  return l;
}

static inline void planInit(Plan &p, int n) {
  if (p.n == n && p.rev) return;
  delete[] p.rev; delete[] p.cosT; delete[] p.sinT;
  p.n = n; p.logN = ilog2(n);
  p.rev = new uint16_t[n];
  for (int i = 0; i < n; i++) {
    uint16_t r = 0;
    for (int b = 0; b < p.logN; b++) if (i & (1 << b)) r |= (1 << (p.logN - 1 - b));
    p.rev[i] = r;
  }
  p.cosT = new float[n / 2];
  p.sinT = new float[n / 2];
  for (int i = 0; i < n / 2; i++) {
    float ang = -2.0f * (float) M_PI * i / n;
    p.cosT[i] = cosf(ang);
    p.sinT[i] = sinf(ang);
  }
}

// Trasformata in-place (complessa, I/Q -> spettro complesso). re[]/im[]
// devono avere lunghezza plan.n. Richiede planInit() gia' chiamata con lo
// stesso N usato qui.
static inline void transform(Plan &p, float *re, float *im) {
  int n = p.n;
  for (int i = 0; i < n; i++) {
    int j = p.rev[i];
    if (j > i) {
      float t = re[i]; re[i] = re[j]; re[j] = t;
      t = im[i]; im[i] = im[j]; im[j] = t;
    }
  }
  for (int size = 2; size <= n; size <<= 1) {
    int half = size / 2;
    int step = n / size;
    for (int start = 0; start < n; start += size) {
      for (int k = 0; k < half; k++) {
        float c = p.cosT[k * step], s = p.sinT[k * step];
        int a = start + k, b = start + k + half;
        float tr = re[b] * c - im[b] * s;
        float ti = re[b] * s + im[b] * c;
        re[b] = re[a] - tr; im[b] = im[a] - ti;
        re[a] = re[a] + tr; im[a] = im[a] + ti;
      }
    }
  }
}

// Finestra di Hann applicata PRIMA della transform() per ridurre lo
// "spreading" spettrale (stesso principio di cw_decoder.h::goertzel, qui
// un'implementazione separata perche' lavora su un buffer intero, non su
// un singolo inviluppo).
static inline void hannWindow(float *buf, int n) {
  for (int i = 0; i < n; i++) {
    float w = 0.5f - 0.5f * cosf(2.0f * (float) M_PI * i / (n - 1));
    buf[i] *= w;
  }
}

}  // namespace fftlite
