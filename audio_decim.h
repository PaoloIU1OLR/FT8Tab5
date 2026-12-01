// audio_decim.h - FT8Tab5: SOLO il decimatore Decim6, ESTRATTO verbatim da
// cw_decoder.h (OLR Suite Tab5 / Cardputer, modulo cwdec::) senza copiare
// tutto il resto di quel file (Goertzel/soglie/CW, qui inutile). Stesso
// nome di struct e namespace dell'originale, per tracciabilita' - se OLR
// Suite Tab5 aggiorna Decim6, si puo' ricopiare questo blocco pari pari.
//
// E' un filtro FIR passa-basso (Blackman, 48 coefficienti, taglio fisso a
// 3000 Hz assoluti) seguito da un sottocampionamento di fattore M. Gia'
// usato e verificato in OLR Suite Tab5 per ridurre l'audio IC-705 (WiFi,
// 48 kHz) a 8 kHz per CW Assist (M=6). Qui si usa M=4 (48000 -> 12000 Hz,
// la frequenza che ft8_lib si aspetta in ingresso) - il taglio a 3000 Hz
// resta perfetto per FT8 (banda utile 200-3000 Hz, Nyquist a 6000 Hz dopo
// la riduzione): nessuna modifica necessaria al filtro stesso.
//
// Nessuna dipendenza da Arduino/M5Stack: solo stdint/string/math, quindi
// compila anche fuori dal Tab5 (controllo di sintassi su PC).
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

namespace cwdec {

static const float PI_F = 3.14159265358979f;

struct Decim6 {
    static const int NT = 48;
    float h[NT];
    float hist[NT];
    int pos = 0, phase = 0;

    int M = 6; // fattore di riduzione

    // m = fattore (4: 48 -> 12 kHz per FT8Tab5; 6: 48 -> 8 kHz come CW Assist), fsIn = frequenza di ingresso
    void begin(int m = 6, float fsIn = 48000.0f) {
        M = m;
        const float fc = 3000.0f / fsIn;
        float sum = 0;
        for (int i = 0; i < NT; i++) {
            float mm = i - (NT - 1) / 2.0f;
            float s = (fabsf(mm) < 1e-6f) ? 2.0f * fc : sinf(2.0f * PI_F * fc * mm) / (PI_F * mm);
            float w = 0.42f - 0.5f * cosf(2.0f * PI_F * i / (NT - 1)) + 0.08f * cosf(4.0f * PI_F * i / (NT - 1)); // Blackman
            h[i] = s * w;
            sum += h[i];
        }
        for (int i = 0; i < NT; i++) h[i] /= sum;
        memset(hist, 0, sizeof(hist));
        pos = 0; phase = 0;
    }

    // n campioni in ingresso -> fino a n/M+1 campioni in uscita
    int process(const int16_t* in, int n, int16_t* out) {
        int k = 0;
        for (int i = 0; i < n; i++) {
            hist[pos] = in[i];
            pos = (pos + 1) % NT;
            if (++phase >= M) {
                phase = 0;
                float acc = 0;
                int p = pos;
                for (int t = 0; t < NT; t++) { acc += h[t] * hist[p]; if (++p >= NT) p = 0; }
                if (acc > 32767.f) acc = 32767.f;
                if (acc < -32768.f) acc = -32768.f;
                out[k++] = (int16_t) acc;
            }
        }
        return k;
    }
};

} // namespace cwdec
