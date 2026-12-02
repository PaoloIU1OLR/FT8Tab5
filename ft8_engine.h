// =============================================================================
// FT8Tab5 (fork di OLR Suite Tab5, 01/12/2026)
// ft8_engine.h - motore FT8: scheduling slot 15s, decodifica, composizione e
//                invio messaggi (assistito), aggancio a RadioLink::setPtt().
//
// Nuovo file, scritto per FT8Tab5. Non esiste un equivalente in OLR Suite
// Tab5 (qui si riusa solo lo *stile* dei moduli header-only "namespace +
// static" già visto in radio_icom705.h / qmx.h, per restare coerenti).
//
// Questo file mette insieme:
//   - ft8_audio_source.h  (campioni audio RX, 12 kHz float)
//   - ft8_tx_audio.h      (sintesi GFSK + consegna digitale alla radio: via
//                          rete per il 705 in WiFi, vedi quel file)
//   - ft8_lib vendorizzata in src/ft8, src/fft, src/common (decodifica reale,
//     NON una simulazione: ftx_find_candidates/ftx_decode_candidate sono le
//     funzioni vere di kgoba/ft8_lib)
//   - RadioLink::setPtt() (aggiunto in questa fork) per il PTT
//
// *** DA VERIFICARE SU HARDWARE REALE ***
// Il Tab5 non era ancora arrivato quando e' stata scritta OLR Suite Tab5, e
// non e' arrivato nemmeno per questa fork: quanto segue e' stato scritto e
// controllato solo a livello sintattico (g++/clang++ + gcc sui sorgenti
// ft8_lib vendorizzati), MAI eseguito su un ESP32-P4 reale. In particolare
// restano da verificare sul campo:
//   1) Il carico CPU/RAM di monitor_process()+ftx_find_candidates() ogni 15s
//      sul task FreeRTOS che lo chiama: ft8_lib e' pensata per girare su PC,
//      qui gira su un microcontrollore (sia pure doppio RISC-V a 360 MHz con
//      32 MB di PSRAM). Se il decode non finisce prima del prossimo slot,
//      bisogna spostarlo su un task/core dedicato (vedi nota in decodeSlot()).
//   2) La precisione del sync NTP/UTC: la cadenza a 15s di FT8 richiede un
//      orologio allineato a poche centinaia di ms. Il codice qui sotto si
//      appoggia a gettimeofday(), che a sua volta dipende dal sync NTP gia'
//      presente in OLR Suite Tab5 (vedi status_bar.h, NTP_SANE_EPOCH) - se
//      l'ora di sistema non e' sincronizzata, FT8 semplicemente non decodera'
//      nulla (gli slot non saranno allineati a quelli degli altri stabilitori)
//      ma non andra' in crash: e' un fallimento "silenzioso e sicuro".
//   3) Il percorso RX e' collegato SOLO all'audio WiFi del 705 (vedi
//      ft8_audio_source.h): il QMX via USB non fornisce ancora PCM (vedi
//      quel file per il perche').
// =============================================================================

#pragma once

#include <Arduino.h>
#include <sys/time.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#include "src/ft8/decode.h"
#include "src/ft8/encode.h"
#include "src/ft8/message.h"
#include "src/ft8/constants.h"
#include "src/common/monitor.h"

#include "ft8_audio_source.h"
#include "ft8_tx_audio.h"
#include "radio_link.h"

namespace ft8eng {

// ---------------------------------------------------------------------------
// Parametri di decodifica, identici a quelli di demo/decode_ft8.c (la CLI di
// riferimento di ft8_lib) per restare sul "cammino battuto" della libreria:
//   f_min/f_max = banda audio 200-3000 Hz (voce SSB tipica, dove FT8 vive)
//   sample_rate = 12000 Hz (vedi ft8_audio_source.h: Decim6 a fattore 4 da
//                 48 kHz dell'audio WiFi del 705)
//   time_osr/freq_osr = 2/2 (oversampling costellazione, valori "standard"
//                 usati da WSJT-X e dalla demo ft8_lib)
// ---------------------------------------------------------------------------
static const int kMinScore = 10;
static const int kMaxCandidates = 140;
static const int kLdpcIterations = 25;
static const int kMaxDecodedMessages = 50;
static const int kFreqOsr = 2;
static const int kTimeOsr = 2;
static const int kAudioSampleRate = 12000;

// ---------------------------------------------------------------------------
// Tabella hash dei nominativi, porting diretto di demo/decode_ft8.c (stessa
// logica, stessi nomi di campo) - serve a ftx_message_decode() per
// ricostruire i nominativi "hashati" nei messaggi Type 1/2 (compressione dei
// 77 bit del payload FT8).
// ---------------------------------------------------------------------------
#define FT8ENG_HASHTABLE_SIZE 256

struct HashEntry {
  char callsign[12];
  uint32_t hash;
};

static HashEntry s_hashtable[FT8ENG_HASHTABLE_SIZE];
static int s_hashtableCount = 0;

static void hashtableInit() {
  s_hashtableCount = 0;
  memset(s_hashtable, 0, sizeof(s_hashtable));
}

static void hashtableAdd(const char* callsign, uint32_t hash) {
  uint16_t hash10 = (hash >> 12) & 0x3FFu;
  int idx = (hash10 * 23) % FT8ENG_HASHTABLE_SIZE;
  while (s_hashtable[idx].callsign[0] != '\0') {
    if (((s_hashtable[idx].hash & 0x3FFFFFu) == hash) &&
        (0 == strcmp(s_hashtable[idx].callsign, callsign))) {
      s_hashtable[idx].hash &= 0x3FFFFFu;
      return;
    }
    idx = (idx + 1) % FT8ENG_HASHTABLE_SIZE;
  }
  s_hashtableCount++;
  strncpy(s_hashtable[idx].callsign, callsign, 11);
  s_hashtable[idx].callsign[11] = '\0';
  s_hashtable[idx].hash = hash;
}

static bool hashtableLookup(ftx_callsign_hash_type_t hash_type, uint32_t hash, char* callsign) {
  uint8_t shift = (hash_type == FTX_CALLSIGN_HASH_10_BITS) ? 12 : (hash_type == FTX_CALLSIGN_HASH_12_BITS ? 10 : 0);
  uint16_t hash10 = (hash >> (12 - shift)) & 0x3FFu;
  int idx = (hash10 * 23) % FT8ENG_HASHTABLE_SIZE;
  while (s_hashtable[idx].callsign[0] != '\0') {
    if (((s_hashtable[idx].hash & 0x3FFFFFu) >> shift) == hash) {
      strcpy(callsign, s_hashtable[idx].callsign);
      return true;
    }
    idx = (idx + 1) % FT8ENG_HASHTABLE_SIZE;
  }
  callsign[0] = '\0';
  return false;
}

static ftx_callsign_hash_interface_t s_hashIf = {
  .lookup_hash = hashtableLookup,
  .save_hash = hashtableAdd
};

// ---------------------------------------------------------------------------
// Messaggio decodificato, pronto per la UI (panel_ft8.h)
// ---------------------------------------------------------------------------
struct DecodedMessage {
  char text[40];      // testo decodificato, es. "CQ IU1OLR JN45"
  float freqHz;        // offset in Hz dentro la banda audio (200-3000)
  float timeSec;        // offset temporale dentro lo slot (secondi)
  int score;            // punteggio sync Costas (qualita' del candidato)
  int64_t slotEpoch;    // inizio slot UTC (epoch, multiplo di 15) a cui appartiene
};

static const int kMaxKeptMessages = 24;  // ultimi N messaggi tenuti per la UI
static DecodedMessage s_messages[kMaxKeptMessages];
static int s_messageCount = 0;  // quanti slot validi in s_messages (<= kMaxKeptMessages)
static int s_messageHead = 0;   // prossimo indice libero (buffer circolare)

static void pushMessage(const DecodedMessage& m) {
  s_messages[s_messageHead] = m;
  s_messageHead = (s_messageHead + 1) % kMaxKeptMessages;
  if (s_messageCount < kMaxKeptMessages) s_messageCount++;
}

// Legge i messaggi decodificati piu' recenti (ordine: dal piu' vecchio al piu'
// nuovo fra quelli richiesti). Pensata per essere chiamata dalla UI ad ogni
// draw(), non dal task audio.
static int getRecentMessages(DecodedMessage* out, int maxOut) {
  int n = (s_messageCount < maxOut) ? s_messageCount : maxOut;
  for (int i = 0; i < n; ++i) {
    int idx = (s_messageHead - n + i + kMaxKeptMessages * 4) % kMaxKeptMessages;
    out[i] = s_messages[idx];
  }
  return n;
}

// ---------------------------------------------------------------------------
// Stato del monitor ft8_lib (waterfall + FFT) - un'unica istanza, un solo
// slot alla volta (niente doppio buffering: la decodifica avviene DOPO la
// chiusura dello slot, quando il nuovo slot e' gia' iniziato ad accumulare
// nel prossimo monitor_reset(); per questo motivo la decodifica deve essere
// "abbastanza veloce" - vedi nota (1) in cima al file).
// ---------------------------------------------------------------------------
static monitor_t s_mon;
static bool s_monReady = false;

static int64_t s_currentSlotEpoch = -1;  // inizio (epoch, multiplo di 15) dello slot in accumulo
static int s_blocksFedThisSlot = 0;

// Buffer di appoggio per accumulare campioni float fino a riempire esattamente
// un "blocco" ft8_lib (mon.block_size campioni, vedi monitor_init: per
// 12000 Hz e symbol_period 0.160s, block_size = 1920 campioni).
static const int kMaxBlockSize = 4096;  // margine di sicurezza sopra 1920
static float s_blockBuf[kMaxBlockSize];
static int s_blockFill = 0;

// ---------------------------------------------------------------------------
// Normalizzazione di livello per blocco (AGC "povero"): tecnica confermata
// nel codice reale di hamrec/cp705 (ft8_audio_pipeline.cpp), stesso problema
// di fondo (audio del 705 via WiFi, livello variabile e non garantito come
// un WAV gia' normalizzato). Porta il livello medio assoluto del blocco a
// 0.1, con guadagno limitato a [0.1x, 10x] per non amplificare rumore puro
// quando il blocco e' quasi silenzio. Prima di questa modifica FT8Tab5 non
// faceva alcuna normalizzazione: se il volume RX del 705/RedCorner non era
// per caso gia' quasi ottimale, la decodifica poteva risultare debole o
// assente senza nessun indizio del perche'.
// ---------------------------------------------------------------------------
static void normalizeBlockLevel(float* block, int n) {
  double acc = 0.0;
  for (int i = 0; i < n; ++i) acc += fabsf(block[i]);
  float level = (float) (acc / n);
  float gain = (level > 1e-6f) ? (0.1f / level) : 1.0f;
  if (gain < 0.1f) gain = 0.1f;
  if (gain > 10.0f) gain = 10.0f;
  for (int i = 0; i < n; ++i) block[i] *= gain;
}

// ---------------------------------------------------------------------------
// init() - da chiamare una volta sola, in setup(), DOPO aver avviato la
// sorgente audio (ft8audio::start(...)).
// ---------------------------------------------------------------------------
static bool init() {
  if (s_monReady) return true;

  monitor_config_t cfg;
  cfg.f_min = 200;
  cfg.f_max = 3000;
  cfg.sample_rate = kAudioSampleRate;
  cfg.time_osr = kTimeOsr;
  cfg.freq_osr = kFreqOsr;
  cfg.protocol = FTX_PROTOCOL_FT8;

  monitor_init(&s_mon, &cfg);
  if (s_mon.wf.block_stride <= 0 || s_mon.block_size <= 0 || s_mon.block_size > kMaxBlockSize) {
    // *** DA VERIFICARE ***: non dovrebbe mai succedere con i parametri sopra
    // (block_size atteso = 12000*0.16 = 1920), ma meglio fallire in modo
    // esplicito che scrivere fuori da s_blockBuf.
    monitor_free(&s_mon);
    return false;
  }

  hashtableInit();
  s_messageCount = 0;
  s_messageHead = 0;
  s_currentSlotEpoch = -1;
  s_blocksFedThisSlot = 0;
  s_blockFill = 0;

  s_monReady = true;
  return true;
}

static void shutdown() {
  if (!s_monReady) return;
  monitor_free(&s_mon);
  s_monReady = false;
}

// Epoch UTC corrente in secondi (double, con sottosecondi) - gettimeofday()
// invece di time() per avere la precisione necessaria ad allineare gli slot
// FT8 (15.000 s esatti), come fa demo/decode_ft8.c con clock_gettime().
static double utcNow() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (double) tv.tv_sec + (double) tv.tv_usec / 1e6;
}

static int64_t slotStartFor(double epochSeconds) {
  return (int64_t) floor(epochSeconds / (double) FT8_SLOT_TIME) * (int64_t) FT8_SLOT_TIME;
}

// ---------------------------------------------------------------------------
// decodeSlot() - porting di decode() in demo/decode_ft8.c: dallo stesso
// identico algoritmo (ftx_find_candidates -> ftx_decode_candidate ->
// ftx_message_decode, con deduplica via hash), ma invece di stampare su
// stdout accoda i risultati in s_messages[] per la UI.
//
// *** DA VERIFICARE ***: su PC questa funzione impiega tipicamente pochi
// decimi di secondo con pochissimi candidati nel waterfall di una banda
// affollata; sull'ESP32-P4 il tempo reale e' sconosciuto finche' non si
// misura su hardware vero. Se risultasse troppo lenta per stare nella
// finestra di ~2s di silenzio fra la fine di uno slot e l'inizio del
// prossimo (schema tipico FT8: Rx 0-12.6s, Tx 0.5-13.1s del sotto-slot
// successivo), va spostata su un secondo task FreeRTOS fissato sull'altro
// core del P4, cosa che questa v1 NON fa (gira nello stesso loop/task del
// resto della UI, in modo volutamente semplice per la prima verifica).
// ---------------------------------------------------------------------------
// Forward declaration: la macchina a stati del QSO (piu' sotto, insieme a
// QsoContext/QsoState) deve vedere OGNI messaggio appena decodificato per
// poter funzionare in automatico (Auto CQ / Auto Risposta) - in modalita'
// Manuale la stessa funzione aggiorna comunque lo stato "a cosa stiamo
// rispondendo" senza mai trasmettere da sola (vedi autoProcessDecodedMessage()).
static void autoProcessDecodedMessage(const DecodedMessage& dm);

static void decodeSlot(int64_t slotEpoch) {
  const ftx_waterfall_t* wf = &s_mon.wf;

  ftx_candidate_t candidateList[kMaxCandidates];
  int numCandidates = ftx_find_candidates(wf, kMaxCandidates, candidateList, kMinScore);

  ftx_message_t decoded[kMaxDecodedMessages];
  ftx_message_t* decodedHash[kMaxDecodedMessages];
  for (int i = 0; i < kMaxDecodedMessages; ++i) decodedHash[i] = nullptr;

  for (int idx = 0; idx < numCandidates; ++idx) {
    const ftx_candidate_t* cand = &candidateList[idx];

    float freqHz = (s_mon.min_bin + cand->freq_offset + (float) cand->freq_sub / wf->freq_osr) / s_mon.symbol_period;
    float timeSec = (cand->time_offset + (float) cand->time_sub / wf->time_osr) * s_mon.symbol_period;

    ftx_message_t message;
    ftx_decode_status_t status;
    if (!ftx_decode_candidate(wf, cand, kLdpcIterations, &message, &status)) {
      continue;  // LDPC/CRC falliti: candidato scartato (comportamento identico alla demo)
    }

    int idxHash = message.hash % kMaxDecodedMessages;
    bool foundEmpty = false, foundDup = false;
    do {
      if (decodedHash[idxHash] == nullptr) {
        foundEmpty = true;
      } else if (decodedHash[idxHash]->hash == message.hash &&
                 0 == memcmp(decodedHash[idxHash]->payload, message.payload, sizeof(message.payload))) {
        foundDup = true;
      } else {
        idxHash = (idxHash + 1) % kMaxDecodedMessages;
      }
    } while (!foundEmpty && !foundDup);

    if (!foundEmpty) continue;  // duplicato: gia' visto in questo slot

    memcpy(&decoded[idxHash], &message, sizeof(message));
    decodedHash[idxHash] = &decoded[idxHash];

    DecodedMessage out;
    out.freqHz = freqHz;
    out.timeSec = timeSec;
    out.score = cand->score;
    out.slotEpoch = slotEpoch;

    char text[FTX_MAX_MESSAGE_LENGTH];
    ftx_message_offsets_t offsets;
    ftx_message_rc_t rc = ftx_message_decode(&message, &s_hashIf, text, &offsets);
    if (rc != FTX_MESSAGE_RC_OK) {
      snprintf(text, sizeof(text), "[errore unpack %d]", (int) rc);
    }
    strncpy(out.text, text, sizeof(out.text) - 1);
    out.text[sizeof(out.text) - 1] = '\0';

    pushMessage(out);
    autoProcessDecodedMessage(out);
  }
}

// ---------------------------------------------------------------------------
// poll() - da chiamare il piu' spesso possibile dal loop() Arduino (nessun
// delay() al suo interno: scarica quello che c'e' nel ring buffer audio e
// ritorna). Gestisce sia l'accumulo nel monitor sia il cambio slot.
//
// Ritorna true se in questa chiamata e' stata completata una decodifica di
// slot (utile per far ridisegnare la UI solo quando serve davvero).
// ---------------------------------------------------------------------------
static bool poll() {
  if (!s_monReady) return false;
  if (!ft8audio::isRunning()) return false;

  bool didDecode = false;

  // 1) Rileva il cambio di slot UTC a 15s, indipendentemente dal fatto che
  //    siano arrivati campioni audio o no (se la radio tace, lo slot deve
  //    comunque chiudersi e aprirsi al momento giusto).
  double nowSec = utcNow();
  int64_t slot = slotStartFor(nowSec);
  if (s_currentSlotEpoch < 0) {
    // primo avvio: agganciati allo slot corrente senza decodificare
    s_currentSlotEpoch = slot;
    monitor_reset(&s_mon);
    s_blocksFedThisSlot = 0;
    s_blockFill = 0;
  } else if (slot != s_currentSlotEpoch) {
    // chiusura slot precedente: decodifica quello che e' stato accumulato
    decodeSlot(s_currentSlotEpoch);
    didDecode = true;

    monitor_reset(&s_mon);
    s_currentSlotEpoch = slot;
    s_blocksFedThisSlot = 0;
    s_blockFill = 0;
  }

  // 2) Scarica il ring buffer audio e alimenta monitor_process() a blocchi
  //    esatti di s_mon.block_size campioni (monitor_process si auto-protegge
  //    da overflow: ignora silenziosamente i blocchi oltre wf.max_blocks,
  //    vedi common/monitor.c).
  float tmp[256];
  int got;
  while ((got = ft8audio::pullFloat(tmp, (int) (sizeof(tmp) / sizeof(tmp[0])))) > 0) {
    int consumed = 0;
    while (consumed < got) {
      int room = s_mon.block_size - s_blockFill;
      int n = got - consumed;
      if (n > room) n = room;
      memcpy(s_blockBuf + s_blockFill, tmp + consumed, n * sizeof(float));
      s_blockFill += n;
      consumed += n;

      if (s_blockFill >= s_mon.block_size) {
        normalizeBlockLevel(s_blockBuf, s_mon.block_size);
        monitor_process(&s_mon, s_blockBuf);
        s_blocksFedThisSlot++;
        s_blockFill = 0;
      }
    }
  }

  return didDecode;
}

// =============================================================================
// Parte TX - composizione e invio messaggi assistiti.
//
// Scelta di design: invece di ricostruire manualmente i campi del messaggio
// standard (ftx_message_encode_std(msg, hash_if, call_to, call_de, extra)),
// qui si usa ftx_message_encode() a partire da una stringa di testo gia'
// formattata (es. "CQ IU1OLR JN45", "IU1OLR DL1ABC -12", "DL1ABC IU1OLR RR73"),
// perche':
//   - e' la stessa funzione "general purpose" usata da WSJT-X per il testo
//     libero e fallback automatico sui formati standard/non-standard;
//   - riduce drasticamente la superficie di codice nuovo scritto "alla cieca"
//     (niente parsing manuale di call_to/call_de/report/grid separati);
//   - lascia alla UI (panel_ft8.h) il compito, molto piu' semplice, di
//     costruire la stringa giusta a partire sullo stato del QSO.
//
// 02/12/2026: riscritto su richiesta esplicita dell'utente, che ha chiesto
// pulsanti RX/TX, una modalita' Manuale "come JTDX/WSJT" (sequenza classica a
// 6 messaggi: CQ -> rapporto di ritorno (call+locatore) -> rapporto -> ack
// (R+rapporto) -> RR73 -> 73), una modalita' AUTO CQ (chiama CQ, fa il QSO da
// solo con il primo che risponde, logga, riparte con un altro CQ) e una
// modalita' AUTO RISPOSTA (resta in ascolto, risponde al primo CQ sentito, 3
// tentativi poi torna ad ascoltare). Questo SOSTITUISCE la scelta precedente
// (v1, commento qui sopra rimasto per memoria storica) di non automatizzare
// mai l'invio: su richiesta esplicita dell'utente lo facciamo ora, ma vale la
// stessa cautela di sempre in questo progetto -> *** DA VERIFICARE SU
// HARDWARE REALE, MAI PROVATA IN UN QSO VERO ***. In particolare non e' mai
// stata validata la logica di aggancio al "primo che risponde"/"primo CQ
// sentito" su una banda affollata con piu' stazioni in parallelo: in teoria
// resta agganciata al primo nominativo (dxCall) che trova e ignora gli altri
// finche' non conclude o abbandona quel contatto, ma va verificato in aria.
// =============================================================================

enum QsoRole {
  ROLE_NONE = 0,      // nessun ruolo: non stiamo ne' chiamando CQ ne' rispondendo a qualcuno
  ROLE_CQER = 1,       // siamo noi ad aver chiamato CQ
  ROLE_ANSWERER = 2    // abbiamo risposto al CQ di qualcun altro
};

// Sequenza classica WSJT-X/JTDX (6 messaggi), suddivisa per ruolo:
//   CQer:      TX_CQ ("CQ MYCALL MYGRID")
//              -> (rx: "MYCALL HISCALL GRID")
//              -> TX_REPORT ("HISCALL MYCALL +NN")
//              -> (rx: "MYCALL HISCALL R+NN")
//              -> TX_RR73 ("HISCALL MYCALL RR73") -> chiude subito, non aspetta altro
//   Answerer:  TX_REPLY ("HISCALL MYCALL GRID")
//              -> (rx: "MYCALL HISCALL +NN")
//              -> TX_ACK ("HISCALL MYCALL R+NN")
//              -> (rx: "MYCALL HISCALL RR73" -> chiude subito)
//                 (rx: "MYCALL HISCALL RRR"  -> TX_73 ("HISCALL MYCALL 73") -> chiude)
// Ogni valore rappresenta "la prossima cosa che dobbiamo trasmettere" (anche
// se non ancora trasmessa fisicamente: vedi autoTick()), non "l'ultima gia'
// inviata" - stessa convenzione gia' usata dal codice precedente (lo stato si
// imposta PRIMA di chiamare send()).
enum QsoState {
  QSO_IDLE = 0,        // nessun QSO in corso
  QSO_TX_CQ = 1,       // prossimo invio: CQ (CQer)
  QSO_TX_REPLY = 2,    // prossimo invio: risposta a un CQ altrui, con locatore (Answerer)
  QSO_TX_REPORT = 3,   // prossimo invio: rapporto (CQer)
  QSO_TX_ACK = 4,      // prossimo invio: conferma rapporto, R+NN (Answerer)
  QSO_TX_RR73 = 5,     // prossimo invio: RR73, chiude il QSO lato CQer
  QSO_TX_73 = 6,       // prossimo invio: 73, chiude il QSO lato Answerer
  QSO_DONE = 7         // QSO concluso (e loggato)
};

// Modalita' operativa, selezionabile dalla UI (panel_ft8.h): Manuale lascia
// tutte le decisioni all'operatore (solo i 4 pulsanti, mai invio automatico);
// le due Auto* fanno tutto da sole mentre il "tasto TX" e' armato (vedi
// txEnabled_ sotto) - vedi autoTick().
enum OperMode {
  MODE_MANUAL = 0,
  MODE_AUTO_CQ = 1,
  MODE_AUTO_ANSWER = 2
};

struct QsoContext {
  char myCall[16];
  char myGrid[8];
  char dxCall[16];
  char dxGrid[8];     // locatore del corrispondente (per il log finale)
  int reportSent;     // dB, placeholder finche' non si decide come stimarlo (vedi nota sotto)
  int reportRecv;
  QsoRole role;
  QsoState state;
  int retries;        // trasmissioni ripetute in questo stato senza progresso (vedi autoTick())
};

static QsoContext s_qso;
static OperMode s_mode = MODE_MANUAL;
static bool txEnabled_ = false;   // "tasto TX": finche' e' spento l'automazione segue il traffico ma non trasmette mai
static bool oddSlotTx_ = false;   // meta' dei 15s in cui trasmettiamo in QUESTO QSO (vedi isMySlotNow())
static int64_t s_lastAutoTxSlot = -1;  // ultimo slot in cui autoTick() ha gia' trasmesso (evita doppio invio nello stesso slot)

// "3 tentativi poi torna in autorisposta" (richiesta esplicita dell'utente,
// per Auto Risposta): applichiamo lo stesso limite, per coerenza/sicurezza,
// anche agli stati "in attesa" di un QSO di Auto CQ gia' avviato - SOLO il CQ
// iniziale resta a ripetizione illimitata (e' la sua natura: si continua a
// chiamare CQ finche' non risponde qualcuno, vedi autoTick()).
static const int kMaxRetries = 3;

static void qsoReset(const char* myCall, const char* myGrid) {
  memset(&s_qso, 0, sizeof(s_qso));
  strncpy(s_qso.myCall, myCall, sizeof(s_qso.myCall) - 1);
  strncpy(s_qso.myGrid, myGrid, sizeof(s_qso.myGrid) - 1);
  s_qso.role = ROLE_NONE;
  s_qso.state = QSO_IDLE;
  // Rientrare nel pannello riparte sempre da Manuale e TX disarmato: dato che
  // qui si parla di trasmissioni automatiche mai provate in aria, e' piu'
  // sicuro che l'operatore debba riscegliere ogni volta la modalita' e
  // riarmare il TX, invece di ritrovarsi un Auto CQ gia' attivo da una
  // sessione precedente del pannello.
  s_mode = MODE_MANUAL;
  txEnabled_ = false;
  oddSlotTx_ = false;
  s_lastAutoTxSlot = -1;
}

static void setMode(OperMode m) {
  // Cambiare modalita' a meta' di un QSO e' ambiguo (soprattutto passando a
  // Manuale mentre l'automazione era in attesa di una risposta): si
  // preferisce sempre ripartire puliti piuttosto che lasciare uno stato a
  // meta' che poi nessuno fa avanzare.
  s_mode = m;
  s_qso.role = ROLE_NONE;
  s_qso.state = QSO_IDLE;
  s_qso.dxCall[0] = '\0';
  s_qso.dxGrid[0] = '\0';
  s_qso.retries = 0;
  s_lastAutoTxSlot = -1;
}

static OperMode getMode() { return s_mode; }

static void setTxEnabled(bool on) { txEnabled_ = on; }
static bool isTxEnabled() { return txEnabled_; }

// NOTA SUL RAPPORTO (dB): WSJT-X calcola il rapporto FT8 da -24 a +(qualche
// unita') in base al SNR stimato durante la decodifica. ft8_lib (la libreria
// vendorizzata qui) espone cand->score (punteggio di sincronismo Costas), che
// NON e' lo stesso numero e non e' linearmente convertibile in SNR senza un
// lavoro di calibrazione che qui non e' stato fatto. *** DA VERIFICARE ***:
// per questa v1 il rapporto e' lasciato a scelta manuale dell'operatore
// (default -10, modificabile dalla UI prima dell'invio) invece di stimarlo
// automaticamente da cand->score, per non mandare in aria numeri inventati.
static const int kDefaultReport = -10;

static bool txBusy_ = false;
static RadioLink* s_radio = nullptr;  // impostato da setRadio(), usato da pollTx()

static void setRadio(RadioLink* radio) {
  s_radio = radio;
}

// Avvia subito la trasmissione del testo dato (gia' formattato secondo le
// convenzioni FT8, es. "CQ IU1OLR JN45"). Non blocca: la riproduzione vera e
// propria avanza nei successivi poll()/pollTx(). Ritorna false se non e'
// possibile partire (radio non pronta, PTT non supportato, encode fallito,
// trasmissione gia' in corso).
static bool send(const char* text) {
  if (txBusy_) return false;
  if (s_radio == nullptr) return false;

  ftx_message_t msg;
  ftx_message_rc_t rc = ftx_message_encode(&msg, &s_hashIf, text);
  if (rc != FTX_MESSAGE_RC_OK) {
    return false;  // testo non codificabile nei formati FT8 standard/free text
  }

  uint8_t tones[FT8_NN];
  ft8_encode(msg.payload, tones);

  if (!ft8tx::prepare(tones)) {
    return false;  // es. memoria esaurita: vedi ft8_tx_audio.h
  }

  // FT8Tab5 (02/12/2026): niente piu' cavo audio come ripiego (richiesta
  // esplicita dell'utente: "entrambi i metodi in base alla connessione...
  // se USB tutto via USB se WiFi via WiFi") - se questa radio non ha NESSUN
  // percorso audio DIGITALE pronto, send() fallisce subito, PRIMA di toccare
  // il PTT: meglio un "non posso trasmettere" chiaro che accendere il TX per
  // 12,6s senza una modulazione vera dietro (TX sprecato, e in aria solo una
  // portante/rumore invece di FT8). Oggi: 705 in WiFi -> rete (UDP); QMX e
  // 705 via USB, se trovano la loro interfaccia audio USB, -> USB (percorso
  // generico RadioLink::usbAudioTx*(), vedi radio_link.h/ft8_tx_audio.h).
  bool viaNetwork = s_radio->usesNetworkAudioTx();
  bool viaUsb     = !viaNetwork && s_radio->usesUsbAudioTx();  // una radio usa un solo percorso alla volta
  if (!viaNetwork && !viaUsb) {
    return false;  // nessun percorso audio digitale per questa radio/modo - vedi nota sopra
  }

  // PTT PRIMA dell'audio (margine per il rilascio dello squelch/relay TX
  // della radio), simmetrico a come viene tolto in pollTx() DOPO la fine
  // dell'audio. *** DA VERIFICARE ***: quanto margine serve davvero dipende
  // dalla radio (705 via CI-V, QMX via CAT seriale) e non e' misurabile
  // senza hardware; per ora nessun ritardo esplicito e' inserito fra
  // setPtt(true) e playIcomNetwork()/playUsbAudio().
  if (!s_radio->setPtt(true)) {
    return false;  // radio non supporta/non accetta il PTT via CAT
  }

  bool started = viaNetwork ? ft8tx::playIcomNetwork() : ft8tx::playUsbAudio(s_radio);
  if (!started) {
    s_radio->setPtt(false);  // rollback: non lasciare il PTT alzato a vuoto
    return false;
  }

  txBusy_ = true;
  return true;
}

// Da chiamare spesso dal loop() quanto poll(): controlla se la riproduzione
// audio e' terminata e in tal caso abbassa il PTT. Separata da send() perche'
// la riproduzione di un periodo FT8 dura ~12.6s e non si puo' bloccare il
// loop() per tutto quel tempo.
static void pollTx() {
  if (!txBusy_) return;
  if (ft8tx::isPlaying()) return;

  if (s_radio != nullptr) {
    s_radio->setPtt(false);
  }
  txBusy_ = false;
}

static bool isTransmitting() {
  return txBusy_;
}

// true nei 15 secondi "miei" secondo la convenzione standard FT8 (slot pari/
// dispari): su una banda, un capo del QSO trasmette negli slot con
// floor(epoch/15) pari, l'altro in quelli dispari. txOddSlot indica in quale
// dei due gruppi si e' deciso di trasmettere (scelta libera al primo CQ,
// poi va mantenuta per tutto il QSO).
static bool isMySlotNow(bool txOddSlot) {
  int64_t slot = (int64_t) floor(utcNow() / (double) FT8_SLOT_TIME);
  bool odd = (slot % 2) != 0;
  return odd == txOddSlot;
}

// =============================================================================
// Automazione QSO (Auto CQ / Auto Risposta) + log minimale.
//
// *** DA VERIFICARE SU HARDWARE REALE, MAI PROVATA IN UN QSO VERO *** (vedi
// nota in testa alla sezione QSO sopra).
// =============================================================================

// --- formattatori dei 6 messaggi standard, a partire da s_qso -------------
static void formatCq(char* out, size_t n)     { snprintf(out, n, "CQ %s %s", s_qso.myCall, s_qso.myGrid); }
static void formatReply(char* out, size_t n)  { snprintf(out, n, "%s %s %s", s_qso.dxCall, s_qso.myCall, s_qso.myGrid); }
static void formatReport(char* out, size_t n) { snprintf(out, n, "%s %s %+d", s_qso.dxCall, s_qso.myCall, s_qso.reportSent); }
static void formatAck(char* out, size_t n)    { snprintf(out, n, "%s %s R%+d", s_qso.dxCall, s_qso.myCall, s_qso.reportSent); }
static void formatRR73(char* out, size_t n)   { snprintf(out, n, "%s %s RR73", s_qso.dxCall, s_qso.myCall); }
static void format73(char* out, size_t n)     { snprintf(out, n, "%s %s 73", s_qso.dxCall, s_qso.myCall); }

// Scrive in out il testo che verrebbe trasmesso ORA per lo stato corrente
// (usata sia dalla UI manuale, per mostrare/inviare il messaggio "giusto" al
// posto dei 4 pulsanti fissi di prima, sia da autoTick()). Torna false se lo
// stato corrente non corrisponde a nessun invio (IDLE/DONE).
static bool currentMessageText(char* out, size_t n) {
  switch (s_qso.state) {
    case QSO_TX_CQ:     formatCq(out, n); return true;
    case QSO_TX_REPLY:  formatReply(out, n); return true;
    case QSO_TX_REPORT: formatReport(out, n); return true;
    case QSO_TX_ACK:    formatAck(out, n); return true;
    case QSO_TX_RR73:   formatRR73(out, n); return true;
    case QSO_TX_73:     format73(out, n); return true;
    default: out[0] = '\0'; return false;
  }
}

// --- tokenizzazione/classificazione di un messaggio FT8 standard ----------
// Stessa idea di extractDxCall() in panel_ft8.h, generalizzata: qui serve
// anche distinguere locatore/rapporto/RRR/RR73/73, non solo il nominativo.
static int tokenizeMsg(const char* text, char tokens[6][16]) {
  char buf[48];
  strncpy(buf, text, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  int nt = 0;
  char* saveptr = nullptr;
  char* tok = strtok_r(buf, " ", &saveptr);
  while (tok != nullptr && nt < 6) {
    strncpy(tokens[nt], tok, 15);
    tokens[nt][15] = '\0';
    nt++;
    tok = strtok_r(nullptr, " ", &saveptr);
  }
  return nt;
}

enum TokenKind { TK_GRID, TK_REPORT, TK_ACK, TK_RRR, TK_RR73, TK_73, TK_OTHER };

static TokenKind classifyToken(const char* t) {
  size_t len = strlen(t);
  if (strcmp(t, "RRR") == 0) return TK_RRR;
  if (strcmp(t, "RR73") == 0) return TK_RR73;
  if (strcmp(t, "73") == 0) return TK_73;
  if ((t[0] == '+' || t[0] == '-') && len >= 2 && len <= 3) {
    bool digits = true;
    for (size_t i = 1; i < len; i++) if (!isdigit((unsigned char) t[i])) digits = false;
    if (digits) return TK_REPORT;
  }
  if (t[0] == 'R' && len >= 3 && len <= 4 && (t[1] == '+' || t[1] == '-')) {
    bool digits = true;
    for (size_t i = 2; i < len; i++) if (!isdigit((unsigned char) t[i])) digits = false;
    if (digits) return TK_ACK;
  }
  // locatore Maidenhead: 2 lettere + 2 cifre (+ opzionali altre 2 lettere), es. "JN45"/"JN45CD"
  if (len == 4 || len == 6) {
    bool ok = isalpha((unsigned char) t[0]) && isalpha((unsigned char) t[1]) &&
              isdigit((unsigned char) t[2]) && isdigit((unsigned char) t[3]);
    if (ok && len == 6) ok = isalpha((unsigned char) t[4]) && isalpha((unsigned char) t[5]);
    if (ok) return TK_GRID;
  }
  return TK_OTHER;
}

static int reportValue(const char* t) { return atoi(t); }       // "+05"/"-12" -> intero con segno
static int ackValue(const char* t)    { return atoi(t + 1); }   // "R+05"/"R-12" -> intero con segno (salta la "R")

// --- log QSO minimale, solo in RAM --------------------------------------
// *** DA VERIFICARE ***: non esiste ancora, in questo sketch separato, un
// equivalente del "Light QRP Log" di OLR Suite Tab5/Cardputer ADV (ne' SD ne'
// flash qui) - per soddisfare "a termine qso... va messo a log" si tiene per
// ora un log in RAM (perso al riavvio), visibile dalla UI (panel_ft8.h). Se
// in futuro FT8Tab5 viene integrato nella suite principale, questo e' il
// punto giusto per scrivere invece sul log vero (ADIF su SD, stesso formato
// del resto del progetto).
struct QsoLogEntry {
  char call[16];
  char grid[8];
  int reportSent;
  int reportRecv;
  int64_t epoch;
};
static const int kMaxQsoLog = 20;
static QsoLogEntry s_qsoLog[kMaxQsoLog];
static int s_qsoLogCount = 0;
static int s_qsoLogHead = 0;

static void qsoLogAdd(const QsoLogEntry& e) {
  s_qsoLog[s_qsoLogHead] = e;
  s_qsoLogHead = (s_qsoLogHead + 1) % kMaxQsoLog;
  if (s_qsoLogCount < kMaxQsoLog) s_qsoLogCount++;
}

static int getRecentQsoLog(QsoLogEntry* out, int maxOut) {
  int n = (s_qsoLogCount < maxOut) ? s_qsoLogCount : maxOut;
  for (int i = 0; i < n; ++i) {
    int idx = (s_qsoLogHead - n + i + kMaxQsoLog * 4) % kMaxQsoLog;
    out[i] = s_qsoLog[idx];
  }
  return n;
}

static void qsoLogThis() {
  QsoLogEntry e;
  strncpy(e.call, s_qso.dxCall, sizeof(e.call) - 1); e.call[sizeof(e.call) - 1] = '\0';
  strncpy(e.grid, s_qso.dxGrid, sizeof(e.grid) - 1); e.grid[sizeof(e.grid) - 1] = '\0';
  e.reportSent = s_qso.reportSent;
  e.reportRecv = s_qso.reportRecv;
  e.epoch = (int64_t) utcNow();
  qsoLogAdd(e);
}

// Entra in un nuovo stato "in attesa di trasmettere" azzerando il contatore
// di ritrasmissioni - forza anche un invio alla prossima occasione utile
// (s_lastAutoTxSlot = -1, vedi autoTick()).
static void enterState(QsoState st) {
  s_qso.state = st;
  s_qso.retries = 0;
  s_lastAutoTxSlot = -1;
}

// 3 tentativi esauriti senza risposta: si molla questo contatto. Per Auto CQ
// si torna a IDLE (autoTick() ripartira' subito con un altro CQ); per Auto
// Risposta si torna a IDLE in ascolto di un nuovo CQ ("torna in autorisposta",
// richiesta esplicita dell'utente).
static void autoAbandon() {
  s_qso.role = ROLE_NONE;
  s_qso.state = QSO_IDLE;
  s_qso.dxCall[0] = '\0';
  s_qso.dxGrid[0] = '\0';
  s_qso.retries = 0;
}

// Chiamata da decodeSlot() per OGNI messaggio appena decodificato (sia in
// manuale che nelle due modalita' Auto): aggiorna la macchina a stati quando
// il messaggio e' rilevante, ma NON trasmette mai direttamente - l'invio vero
// e proprio resta compito di autoTick() (Auto*) o dei pulsanti (Manuale),
// cosi' la UI vede comunque avanzare lo stato/il "prossimo messaggio
// suggerito" anche in modalita' Manuale, senza che nulla parta da solo.
static void autoProcessDecodedMessage(const DecodedMessage& dm) {
  char tokens[6][16];
  int nt = tokenizeMsg(dm.text, tokens);
  if (nt < 3) return;

  // --- CQ di qualcun altro: rilevante solo per Auto Risposta, e solo se
  //     siamo liberi (nessun altro QSO gia' in corso) ----------------------
  if (strcmp(tokens[0], "CQ") == 0) {
    if (s_mode != MODE_AUTO_ANSWER) return;
    if (s_qso.role != ROLE_NONE || s_qso.state != QSO_IDLE) return;
    const char* call = tokens[nt - 2];
    const char* grid = tokens[nt - 1];
    if (classifyToken(grid) != TK_GRID) return;  // "CQ DX"/formati non standard senza locatore: ignorato
    if (strcmp(call, s_qso.myCall) == 0) return;  // non rispondere a se stessi (eco/loopback)

    strncpy(s_qso.dxCall, call, sizeof(s_qso.dxCall) - 1); s_qso.dxCall[sizeof(s_qso.dxCall) - 1] = '\0';
    strncpy(s_qso.dxGrid, grid, sizeof(s_qso.dxGrid) - 1); s_qso.dxGrid[sizeof(s_qso.dxGrid) - 1] = '\0';

    // *** DA VERIFICARE, MAI PROVATO IN ARIA ***: convenzione standard FT8,
    // rispondere nella meta' OPPOSTA a quella del chiamante (altrimenti si
    // trasmetterebbe sopra chi sta ancora chiamando CQ nello stesso slot).
    bool cqOdd = (((int64_t) floor(dm.slotEpoch / (double) FT8_SLOT_TIME)) % 2) != 0;
    oddSlotTx_ = !cqOdd;

    s_qso.role = ROLE_ANSWERER;
    enterState(QSO_TX_REPLY);
    return;
  }

  // --- messaggio diretto: deve essere rivolto A noi e provenire dal nostro
  //     corrispondente attuale (ignoriamo tutto il resto: restiamo agganciati
  //     al primo contatto finche' non si chiude o si abbandona) ------------
  if (s_qso.role == ROLE_NONE || s_qso.dxCall[0] == '\0') return;
  if (strcmp(tokens[0], s_qso.myCall) != 0) return;
  if (strcmp(tokens[1], s_qso.dxCall) != 0) return;

  TokenKind k = classifyToken(tokens[2]);

  if (s_qso.role == ROLE_CQER) {
    if (s_qso.state == QSO_TX_CQ && k == TK_GRID) {
      strncpy(s_qso.dxGrid, tokens[2], sizeof(s_qso.dxGrid) - 1); s_qso.dxGrid[sizeof(s_qso.dxGrid) - 1] = '\0';
      s_qso.reportSent = kDefaultReport;  // *** DA VERIFICARE ***: vedi nota su kDefaultReport sopra
      enterState(QSO_TX_REPORT);
    } else if (s_qso.state == QSO_TX_REPORT && k == TK_ACK) {
      s_qso.reportRecv = ackValue(tokens[2]);
      enterState(QSO_TX_RR73);
    }
    // TK_RRR/TK_RR73/TK_73 qui non dovrebbero capitare (li manda l'Answerer,
    // e come CQer chiudiamo subito con RR73 senza aspettarli): ignorati.
  } else if (s_qso.role == ROLE_ANSWERER) {
    if (s_qso.state == QSO_TX_REPLY && k == TK_REPORT) {
      s_qso.reportRecv = reportValue(tokens[2]);
      s_qso.reportSent = kDefaultReport;  // *** DA VERIFICARE ***: vedi nota su kDefaultReport sopra
      enterState(QSO_TX_ACK);
    } else if (s_qso.state == QSO_TX_ACK && (k == TK_RR73 || k == TK_RRR)) {
      if (k == TK_RR73) {
        // L'altro capo ha gia' chiuso con RR73: non serve altro, QSO concluso.
        qsoLogThis();
        s_qso.role = ROLE_NONE;
        s_qso.state = QSO_DONE;
      } else {
        enterState(QSO_TX_73);  // RRR semplice (non RR73): tocca a noi chiudere con 73
      }
    }
  }
}

// Da chiamare ad ogni giro, tanto spesso quanto poll()/pollTx() (vedi
// FT8Panel::service() in panel_ft8.h): in Manuale non fa nulla (l'operatore
// decide sempre tramite i pulsanti); nelle due modalita' Auto trasmette da
// sola quando e' il nostro turno (isMySlotNow()) e il "tasto TX" e' armato
// (txEnabled_) - se il TX e' disarmato l'automazione segue comunque il
// traffico (autoProcessDecodedMessage() resta attivo) ma non trasmette mai,
// cosi' si puo' osservare cosa farebbe prima di armarla davvero.
static void autoTick() {
  if (txBusy_) return;             // non si decide nulla di nuovo mentre si sta gia' trasmettendo
  if (s_mode == MODE_MANUAL) return;

  if (s_mode == MODE_AUTO_CQ) {
    if (s_qso.role == ROLE_NONE && s_qso.state == QSO_IDLE) {
      // "si riparte con un altro CQ" (anche dopo un QSO appena concluso/
      // abbandonato): scelta libera e arbitraria della meta' di slot, come
      // gia' faceva il pulsante manuale "CQ".
      oddSlotTx_ = (((int64_t) (millis() / 1000)) % 2) != 0;
      s_qso.role = ROLE_CQER;
      enterState(QSO_TX_CQ);
    }
  } else if (s_mode == MODE_AUTO_ANSWER) {
    if (s_qso.role == ROLE_NONE && s_qso.state == QSO_IDLE) {
      return;  // aspetta che autoProcessDecodedMessage() trovi un CQ a cui agganciarsi
    }
  }

  if (s_qso.state == QSO_IDLE || s_qso.state == QSO_DONE) return;

  if (!isMySlotNow(oddSlotTx_)) return;
  int64_t slot = (int64_t) floor(utcNow() / (double) FT8_SLOT_TIME);
  if (slot == s_lastAutoTxSlot) return;  // gia' trasmesso in questo slot, aspetta il prossimo nostro turno

  // Stati "terminali": chiudono il QSO subito dopo l'invio, senza aspettare
  // un'ulteriore risposta (RR73/73 sono per definizione l'ultima parola).
  if (s_qso.state == QSO_TX_RR73 || s_qso.state == QSO_TX_73) {
    char text[40];
    currentMessageText(text, sizeof(text));
    if (txEnabled_ && send(text)) {
      s_lastAutoTxSlot = slot;
      qsoLogThis();
      s_qso.role = ROLE_NONE;
      s_qso.state = QSO_DONE;  // il prossimo giro (role==NONE) fa ripartire Auto CQ/torna in ascolto Auto Risposta
    }
    return;
  }

  // Stati "in attesa di una risposta": CQ (ripetizione illimitata) oppure
  // REPLY/REPORT/ACK di un QSO gia' avviato (ripetizione limitata, vedi
  // kMaxRetries e la nota li' accanto).
  if (s_qso.state != QSO_TX_CQ && s_qso.retries >= kMaxRetries) {
    autoAbandon();
    return;
  }

  char text[40];
  if (!currentMessageText(text, sizeof(text))) return;
  if (txEnabled_ && send(text)) {
    s_lastAutoTxSlot = slot;
    s_qso.retries++;
  }
}

}  // namespace ft8eng
