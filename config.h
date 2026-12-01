// config.h - configurazione condivisa su SD, compatibile con il formato
// usato da OLR Suite QRP / 705-Sat sul Cardputer ADV (stesso config.txt,
// cosi' le due famiglie di firmware possono leggere la stessa SD).
//
// Formato: righe "CHIAVE=VALORE", righe sconosciute vengono conservate e
// riscritte intatte (come gia' deciso per l'unione OLR Suite / 705-Sat).
#pragma once
#include <Arduino.h>
#include <vector>

struct WifiSlot {
  String ssid;
  String pass;
};

struct OlrConfig {
  // Identita' stazione
  String callsign;
  String locator;
  // v2.1x: codice parco POTA della propria eventuale attivazione (es.
  // "IT-1234"), vuoto se non si sta attivando - richiesto esplicitamente
  // dall'utente ("dove inserisco la referenza della mia eventuale
  // attivazione pota?"): prima il campo "Parco POTA" esisteva solo nel
  // modulo del Log (per QSO, scritto in ADIF come MY_SIG_INFO - vedi
  // qso_log.h), da ridigitare per ogni contatto durante tutta
  // l'attivazione. Qui si imposta UNA volta sola prima di uscire in POTA,
  // e panel_log.h::prefillFromLast() lo ripropone in automatico su ogni
  // nuovo QSO (resta comunque modificabile/azzerabile per il singolo QSO).
  String myPota;
  // v2.1x: "sto facendo un'attivazione POTA/SOTA in questa sessione?" -
  // tasto sulla schermata principale del Log, accanto a "Contest: SI/NO"
  // (richiesta esplicita dell'utente, 01/12/2026: prima myPota sopra si
  // poteva impostare solo nei Settaggi, senza un modo per dire "oggi NON sto
  // attivando"). Quando true, il campo "Parco POTA" per-QSO del Log resta
  // quello di sempre (precompilato da myPota, scritto in ADIF come
  // MY_SIG/MY_SIG_INFO = la MIA attivazione); quando false, lo stesso campo
  // cambia significato e serve per il riferimento POTA/SOTA del
  // CORRISPONDENTE che si sta lavorando (scritto come SIG/SIG_INFO) - vedi
  // qso_log.h::buildAdifLine() e panel_log.h::fieldLabel()/prefillFromLast().
  bool logActivation = false;

  // v2.1x: credenziali QRZ.com (XML Lookup API, richiede un abbonamento "XML
  // Data" su QRZ.com - senza, ogni ricerca torna un errore di autorizzazione
  // in chiaro) - richiesto esplicitamente dall'utente per scaricare nome e
  // altri dati del corrispondente dal Log. Vedi qrz_lookup.h.
  String qrzUser;
  String qrzPass;

  // Reti WiFi note (stesso schema multi-slot del Cardputer: auto-connessione
  // alla piu' forte visibile tra quelle note, fallback alle altre)
  static const int MAX_WIFI_SLOTS = 4;
  WifiSlot wifi[MAX_WIFI_SLOTS];

  // Tipo di radio collegata (novità v0.90): 0=IC-705 (WiFi o USB, CI-V),
  // 1=QRP Labs QMX (USB, CAT stile Kenwood), 2=RedCorner/(tr)uSDX (stesso
  // CAT Kenwood della QMX - l'utente possiede anche questo, vedi qmx.h).
  // La Cardputer ha un concetto analogo (RT_IC705/RT_XIEGU_G90/
  // RT_XIEGU_X6100/RT_QMX/RT_TRUSDX, 5 valori) ma qui NON e' la stessa
  // numerazione: gli Xiegu non sono stati portati (l'utente non li
  // possiede) - occhio se si copia questo campo a mano da un config.txt
  // della Cardputer, non e' compatibile 1:1 come gli altri campi radio.
  uint8_t radioType = 0;

  // IC-705: stessi campi e stesse chiavi su SD della OLR Suite Cardputer
  // (icom705::Config in radio_icom705.h), cosi' la SD resta intercambiabile.
  // radioMode: 0=AP del 705, 1=Rete di casa/hotspot, 2=USB (cavo, CI-V diretto)
  // Usato solo quando radioType==0 (IC-705) - QMX/RedCorner sono solo USB.
  uint8_t radioMode = 0;
  String radioSsid;     // rete creata dal 705 in modo AP
  String radioWpass;
  String radioIp;       // IP della radio (modo Rete; vuoto = automatico in AP)
  String radioUser;     // Network User1 del 705 (Remote Settings)
  String radioPass;
  uint8_t radioCivAddr = 0xA4; // indirizzo CI-V del 705

  // DX Cluster (telnet) per il pannello Cluster/POTA-SOTA
  String clusterHost;
  uint16_t clusterPort = 7300; // porta telnet tipica (DXSpider/AR-Cluster variano)

  // Backup log automatico (novità v1.5x, "idea per il futuro" scelta il 24/11/2026):
  // URL di un endpoint HTTP/HTTPS scelto dall'utente (es. un servizio casalingo, un
  // webhook, Home Assistant...) a cui ogni QSO viene mandato via POST (corpo = riga
  // ADIF) oltre al log principale - vedi log_backup.h. Vuoto (default) = upload
  // disattivato: resta comunque sempre attiva, senza bisogno di questo campo, la
  // copia ridondante locale su SD in /OLR_TAB5/LOG_BACKUP/ (il Tab5 ha un solo slot
  // SD come la Cardputer, quindi "un'altra SD" fisica non è possibile qui).
  String logBackupUrl;

  // Schermo
  uint8_t brightness = 180; // 0-255
  uint16_t standbySeconds = 120;

  // Rotazione: 0 = Automatica (segue l'IMU/accelerometro del Tab5),
  // 1 = Orizzontale bloccata, 2 = Verticale bloccata.
  uint8_t rotationMode = 0;

  // Fuso orario locale (novità v0.83), offset fisso in minuti da UTC (es.
  // +60 = UTC+1), per l'ora locale nella barra di stato. Nessun cambio
  // automatico ora legale/solare - va aggiornato a mano quando serve.
  int16_t utcOffsetMin = 0;

  // Bluetooth: campo e chiave SD (BTENABLED) rimossi in v1.17 su richiesta
  // dell'utente - il Tab5/ESP32-P4 non ha un controller BT integrato,
  // quindi l'icona/toggle nella barra di stato non controllava nessuna
  // radio vera (vedi status_bar.h). Una SD scritta da una versione
  // precedente (v0.83-v0.96) con una riga BTENABLED=... la conserva
  // comunque intatta come riga "sconosciuta" (vedi unknownLines sotto).

  // Quota stazione in metri sul livello del mare (novità v0.84), usata dal
  // modulo Satelliti (satcore::qthAltM()) per il calcolo di AOS/LOS/
  // elevazione - prima fissa a 0 m (pianura), mai esposta in Settaggi.
  // Non presente come campo dedicato sulla Cardputer (che aggiorna la
  // quota solo da un eventuale GPS, non da un'impostazione manuale) -
  // novità di questo progetto.
  int16_t stationAltM = 0;

  // Modo "Contest" del Light QRP Log (novità v0.95), PORTATO dalla
  // Cardputer (chiavi SD CONTEST/CONTESTSER identiche): quando attivo,
  // il modulo di log aggiunge due campi - scambio ricevuto dall'altra
  // stazione (es. zona/provincia/RST, testo libero) e il progressivo
  // (serial) che si e' inviato - salvati in ADIF come SRX_STRING/STX.
  // contestSerial si incrementa da solo dopo ogni QSO salvato in questo
  // modo (persistito per non ripartire da 1 ad ogni riavvio a meta' gara).
  bool logContest = false;
  int contestSerial = 1;

  // Pairing ESP-NOW di Loop/Rotore (novità v0.81) e calibrazione
  // meccanica del Rotore: stesse chiavi SD della Cardputer (LOOPMAC/
  // ROTORMAC/ROTORTRIM/ROTORELTRIM/ROTORAZREV) - caricate in
  // loopnow::/rotornow:: all'avvio (OLR_Suite_Tab5.ino), cosi' il
  // pairing non va ripetuto ad ogni riavvio.
  bool loopPaired = false;
  uint8_t loopMac[6] = {0, 0, 0, 0, 0, 0};
  bool rotorPaired = false;
  uint8_t rotorMac[6] = {0, 0, 0, 0, 0, 0};
  int16_t rotorTrimDeciDeg = 0;
  int16_t rotorElTrimDeciDeg = 0;
  bool rotorAzReverse = true; // confermato invertito sul rotore dell'utente (Cardputer)

  // v2.04: impostazioni dei pannelli persistite su richiesta esplicita
  // dell'utente ("ogni valore che imposto in qualsiasi schermata deve
  // memorizzarsi e devo ritrovarlo al riavvio") - prima vivevano solo come
  // variabili membro dei pannelli, azzerate ad ogni riavvio del Tab5.

  // CW Trainer (panel_cw.h): modo (0=Caratteri,1=Gruppi-5,2=Nominativi,
  // 3=Koch, stessi valori dell'enum CwMode), livello Koch, velocita'
  // carattere/effettiva (Farnsworth), volume, categorie attive (bit 0..3 =
  // Lettere/Numeri/Punteggiatura/Abbreviazioni), stato e lista dei
  // "caratteri custom" (v2.03).
  uint8_t cwMode = 3;       // default Koch, come prima di questa modifica
  int cwKochLevel = 2;
  int cwCharWpm = 20;
  int cwEffWpm = 10;
  int cwVolume = 200;
  uint8_t cwCatMask = 0x03; // Lettere+Numeri on, come il default precedente
  bool cwCustomOn = false;
  String cwCustomChars;
  // v2.1x: durata sessione a tempo (s), auto-velocita' (streak-based, come
  // la Cardputer), modo keyer paddle (0 iambic B,1 iambic A,2 tasto
  // verticale) e inversione paddle per la nuova scheda TX (Grove G53/G54).
  int cwDurationSec = 60;
  bool cwAutoSpeed = false;
  uint8_t cwKeyMode = 0;
  bool cwKeySwap = false;

  // Cluster/POTA-SOTA (panel_cluster.h): filtro banda/modo correntemente
  // selezionato (indice nell'elenco fisso del pannello).
  int clusterBandFilter = 0;
  int clusterModeFilter = 0;
  // v2.1x: filtro "solo spot POTA/SOTA" (pulsante sulla stessa riga del
  // filtro Modo), richiesto dall'utente (01/12/2026). Indipendente dal
  // filtro Modo/Banda sopra: si applicano tutti insieme.
  bool clusterPotaSotaOnly = false;

  // Satelliti + Radar Satelliti (panel_sat.h/panel_radar.h): "solo
  // preferiti" e' lo stesso filtro logico (stessa lista satelliti/
  // preferiti) mostrato in entrambi i pannelli - un solo valore condiviso,
  // cosi' restano sempre allineati anche se toccato dall'uno o dall'altro.
  bool satFavOnly = false;

  // Loop Magnetica (panel_loop.h): indice del passo di movimento manuale
  // (0..4 -> 1/10/50/200/1000, vedi steps[] nel pannello).
  int loopStepIdx = 2; // default 50, come prima di questa modifica

  // Menu laterale (dashboard.h): se ridotto a icona e se la modalita'
  // doppio pannello e' attiva.
  bool sidebarCollapsed = false;
  bool splitPanelOn = false;

  // Righe non riconosciute: conservate per riscrittura fedele
  std::vector<String> unknownLines;

  bool loadedOk = false;
};

// Carica da /OLR_TAB5/config.txt (fallback: /config.txt in radice SD, come
// sul Cardputer, per poter riusare la stessa SD senza doverla riorganizzare)
bool configLoad(OlrConfig &cfg);

// Salva su SD mantenendo le righe sconosciute (mai sovrascrivere dati di cui
// questo firmware non conosce il significato: potrebbero servire al 705-Sat
// o alla OLR Suite Cardputer se la SD viene scambiata tra i due dispositivi)
bool configSave(const OlrConfig &cfg);
