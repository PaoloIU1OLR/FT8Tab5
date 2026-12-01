// theme.h - palette, layout e costanti comuni per la UI touch 1280x720 del Tab5
// Stesso spirito grafico della OLR Suite su Cardputer (testo, niente icone RLE),
// ma pensato per un touchscreen grande: pannelli affiancati invece di un solo
// schermo alla volta.
#pragma once
#include <M5Unified.h>

namespace Theme {
  // Risoluzione nativa Tab5 (MIPI-DSI 5", lato lungo) - usata solo come
  // riferimento/default. A runtime la UI usa sempre screenW()/screenH()
  // qui sotto, cosi' la rotazione schermo (0/90/180/270) cambia davvero
  // il layout invece di lasciare un'area vuota o tagliata.
  constexpr int SCREEN_W = 1280;
  constexpr int SCREEN_H = 720;

  // Dimensioni correnti del display, dopo l'eventuale M5.Display.setRotation().
  inline int32_t screenW() { return M5.Display.width(); }
  inline int32_t screenH() { return M5.Display.height(); }

  // Barra laterale moduli (tap per cambiare pannello attivo)
  constexpr int SIDEBAR_W = 220;
  // v1.99: larghezza "ridotta a icona", su richiesta dell'utente di poter
  // nascondere/ridurre il menu laterale per recuperare spazio - Dashboard::width()
  // sceglie fra le due in base a Dashboard::collapsed_.
  constexpr int SIDEBAR_W_COLLAPSED = 64;

  // Barra di stato IN ALTO (vedi status_bar.h): ora locale + UTC, scambio
  // dati, WiFi, pallino "CAT" radio collegata (v1.17), scorciatoia
  // Settaggi - sempre visibile, comune a tutti i pannelli. Prima della
  // v0.83 questo spazio era riservato ma disegnato in fondo allo schermo
  // (drawTopBar() nel .ino, nome storico non più corretto dopo lo
  // spostamento). Il Bluetooth, presente in v0.83-v0.96, è stato tolto in
  // v1.17 (il Tab5 non ha un controller BT integrato).
  constexpr int TOPBAR_H = 56;

  // Colori (stile scuro, alto contrasto, leggibile anche con sole diretto in POTA)
  constexpr uint32_t COL_BG         = 0x101418; // sfondo generale
  constexpr uint32_t COL_SIDEBAR_BG = 0x181D22;
  constexpr uint32_t COL_PANEL_BG   = 0x14191E;
  constexpr uint32_t COL_ACCENT     = 0x3FB6FF; // azzurro OLR (coerente coi nominativi DX in CW Assist)
  constexpr uint32_t COL_ACCENT_DIM = 0x1E4A66;
  constexpr uint32_t COL_TEXT       = 0xE8EEF2;
  constexpr uint32_t COL_TEXT_DIM   = 0x7E8A93;
  constexpr uint32_t COL_WARN       = 0xFFB020;
  constexpr uint32_t COL_ERR        = 0xFF4F4F;
  constexpr uint32_t COL_OK         = 0x4FE080;
  constexpr uint32_t COL_RST        = 0x4FE080; // evidenziazione RST (come CW Assist su Cardputer)
  constexpr uint32_t COL_RX         = 0xE8EEF2; // v1.81: testo ricevuto in CW Assist (usato da panel_cw.h ma mai definito: non compilava)

  // v1.37: colori aggiunti per lo stile "a card" (ui_widgets.h), pensato per
  // somigliare alla web app del rotore (http://192.168.4.1/app, vedi
  // ESPNOW_Rotore_HTTP.ino): bordo sottile delle card e varianti "dim" per lo
  // sfondo dei badge pill di stato (equivalente ai rgba(...,0.15) della CSS,
  // qui approssimati con un colore pieno scuro perche' M5GFX non ha alpha
  // blending su fillRoundRect). La palette base (BG/ACCENT/OK/WARN/ERR) qui
  // sopra era già casualmente molto vicina a quella della web app - qui si
  // aggiunge solo quello che mancava.
  constexpr uint32_t COL_BORDER     = 0x263544; // = --border della web app
  constexpr uint32_t COL_PANEL2     = 0x1D2A36; // = --panel2 (bottoni secondari/input)
  constexpr uint32_t COL_OK_DIM     = 0x1C3326;
  constexpr uint32_t COL_WARN_DIM   = 0x3A2E12;
  constexpr uint32_t COL_ERR_DIM    = 0x3A1414;

  // v1.79: accento secondario arancio, ispirato allo stile "Smart Desk
  // Display" (LCD Wizard, VolosProjects) mostrato dall'utente - titoli,
  // valori numerici in evidenza (grandi, es. orologio) e controlli a
  // slider (luminosità). COL_ACCENT (azzurro) resta il colore primario
  // per link/stato/radio; COL_ACCENT2 è il nuovo colore "di richiamo" per
  // intestazioni e cifre importanti, da NON usare per ok/warn/err (quelli
  // restano semantici: verde/arancio-avviso/rosso come già sono).
  constexpr uint32_t COL_ACCENT2     = 0xFF8C3C;
  constexpr uint32_t COL_ACCENT2_DIM = 0x3A2A18;

  // Dimensioni testo (M5GFX setTextSize equivalenti su schermo 1280x720)
  constexpr float TXT_TITLE = 1.6f;
  constexpr float TXT_BODY  = 1.2f;
  constexpr float TXT_SMALL = 0.9f;
  // v1.99: voci del menu laterale ingrandite su richiesta dell'utente, visto che le
  // etichette sono state accorciate (es. "Logbook" invece di "Light QRP Log") e c'e'
  // piu' spazio per voce - prima usavano TXT_BODY come il resto dell'interfaccia.
  constexpr float TXT_SIDEBAR = 1.4f;
  // v2.01: per il campo Nominativo "in grande" del Log (PORTATO dalla Cardputer,
  // che lo disegna a textSize 4 su un display molto piu' piccolo) - stesso fattore
  // gia' usato per i numeri in evidenza di Loop Magnetica (panel_loop.h).
  constexpr float TXT_HUGE = 2.4f;
  // v2.02: valore dei campi nel modulo Log a schermo intero (card invece della
  // lista stretta) - piu' grande di TXT_BODY per sfruttare davvero lo spazio
  // libero sul 5" 1280x720, ma sotto TXT_HUGE che resta riservato al solo
  // Nominativo.
  constexpr float TXT_FIELD = 1.6f;

  // v1.90 - FONT DI BASE (unico punto da cambiare se al primo avvio non
  // piace). Fino alla v1.80 nessun canvas impostava un font, quindi M5GFX
  // usava il suo default fonts::Font0 (6x8 pixel): con i fattori qui sopra
  // il testo sarebbe uscito alto 7-13 pixel, cioe' circa 1 mm sul 5" a
  // 1280x720 (~294 ppi) - illeggibile, e molto piu' piccolo di quanto
  // presuppongono i layout (bottoni alti 44-48 px con il testo a +12,
  // passo di riga 22-44 px, larghezza carattere stimata 11 px in CW
  // Assist). FreeMonoBold9pt7b (inclusa in M5GFX, nessuna libreria nuova):
  // monospazio, quindi le tabelle "a colonne" fatte con gli spazi (Log,
  // Cluster, elenchi passaggi) restano allineate; avanzamento 11 px e riga
  // 18 px a fattore 1.0 -> circa 13x22 px a TXT_BODY, che e' la misura per
  // cui sono stati disegnati i layout. Solo ASCII 0x20-0x7E: per questo il
  // simbolo di grado "\xB0" e il "punto centrale" sono stati tolti dalle
  // stringhe. *** DA VERIFICARE SU SCHERMO VERO ***: se serve piu' grande,
  // FreeMonoBold12pt7b (avanzamento 14 px, riga 24 px) e' il passo dopo.
  inline void applyFont(lgfx::LGFXBase &g) { g.setFont(&fonts::FreeMonoBold9pt7b); }

  // Larghezza (px) di un carattere al fattore di testo gia' impostato sul
  // canvas - il font e' monospazio, quindi vale per qualunque carattere.
  // Da usare al posto delle stime fisse ("* 7", "charW = 11") per tagliare
  // o andare a capo.
  inline int charW(lgfx::LGFXBase &g) { int w = g.textWidth("M"); return w > 0 ? w : 8; }

  // Disegna "s" troncandolo con ".." se supera maxW pixel (al font/fattore
  // correnti). Comodo nelle card strette (doppio pannello, schermo in
  // verticale) dove una riga lunga sconfinerebbe oltre il bordo.
  inline void drawFit(lgfx::LGFXBase &g, const String &s, int x, int y, int maxW) {
    int cw = charW(g);
    int maxChars = maxW / cw;
    if (maxChars < 3) maxChars = 3;
    if ((int) s.length() <= maxChars) { g.drawString(s, x, y); return; }
    g.drawString(s.substring(0, maxChars - 2) + "..", x, y);
  }

  // Target tocco minimo (dita, non stilo): almeno 64px lato
  constexpr int TOUCH_MIN = 64;
}
