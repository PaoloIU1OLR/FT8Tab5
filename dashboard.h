// dashboard.h - home screen: sidebar moduli (sempre visibile, ma dalla v1.99
// comprimibile) + area con widget affiancati quando non e' selezionato nessun
// pannello. Dal 20/11/2026 la sidebar supporta anche l'evidenziazione di DUE
// pannelli attivi insieme (modalita' doppio pannello, es. Log + Cluster
// affiancati), e in fondo ha due pulsanti: Ruota schermo e Doppio pannello on/off.
//
// Novità v0.83: la barra di stato (status_bar.h) e' ora IN ALTO (prima
// era in fondo, nonostante il nome storico "TOPBAR_H" in theme.h), quindi
// sidebar/footer/widget partono tutti da y = Theme::TOPBAR_H in giu'
// invece che da y = 0. Orologio UTC e WiFi sono stati tolti dai widget
// della home: li mostra ora la barra in alto, su ogni schermata, non solo
// qui.
//
// v1.99: su richiesta esplicita dell'utente, la sidebar puo' ridursi a una
// striscia "a icona" (collapsed_, maniglia in alto "<< Chiudi"/">>"): niente
// piu' larghezza fissa Theme::SIDEBAR_W ovunque nel progetto, ora si passa
// sempre da width() (qui) cosi' .ino e questo file restano d'accordo su
// quanto spazio la sidebar occupa davvero in un dato momento. Da compressa,
// ogni voce mostra solo le prime lettere dell'etichetta (shortLabel()) invece
// del testo intero - niente icone vere disegnate (nessuna libreria icone nel
// progetto, stesso vincolo "solo testo" di sempre, vedi theme.h).
#pragma once
#include <M5GFX.h>
#include <ctype.h>   // v1.99: toupper() per shortLabel()
#include "theme.h"

struct SidebarItem {
  const char *label;
  int panelIndex;
};

class Dashboard {
public:
  // v1.99: larghezza "vera" della sidebar in questo momento (espansa o
  // compressa) - unico punto da cui .ino deve leggerla, al posto del vecchio
  // Theme::SIDEBAR_W usato direttamente ovunque.
  int width() const { return collapsed_ ? Theme::SIDEBAR_W_COLLAPSED : Theme::SIDEBAR_W; }
  bool collapsed() const { return collapsed_; }
  void toggleCollapsed() { collapsed_ = !collapsed_; }
  // v2.04: per ripristinare lo stato salvato in OlrConfig all'avvio (setup()
  // nel .ino), senza passare da toggleCollapsed() (che inverte soltanto).
  void setCollapsed(bool c) { collapsed_ = c; }

  // selA/selB: indici (in sidebarItems, non in panels[]) dei pannelli
  // attivi nello slot A e nello slot B. -1 se lo slot e' vuoto. Se
  // selA==selB==-1 siamo sulla home.
  void draw(M5Canvas &canvas, const SidebarItem *items, int count, int selA, int selB,
             uint8_t rotationMode = 0) {
    int sw = Theme::screenW();
    int sh = Theme::screenH();
    int top = Theme::TOPBAR_H;   // v0.83: la barra di stato ora sta sopra a tutto questo
    int sbw = width();
    canvas.fillScreen(Theme::COL_BG);

    // --- Sidebar ---
    canvas.fillRect(0, top, sbw, sh - top, Theme::COL_SIDEBAR_BG);

    // --- Maniglia apri/chiudi (v1.99) ---
    canvas.fillRect(0, top, sbw, kToggleH, Theme::COL_PANEL2);
    canvas.setTextColor(Theme::COL_TEXT_DIM);
    canvas.setTextSize(Theme::TXT_SMALL);
    if (collapsed_) {
      int tw = canvas.textWidth(">>");
      canvas.drawString(">>", (sbw - tw) / 2, top + 10);
    } else {
      canvas.drawString("<< Chiudi menu", 14, top + 10);
    }

    int step = rowStep(count, sh);   // v1.06: passo dinamico, non piu' fisso a 64 -
                                      // con 8 voci si comportava gia' esattamente come
                                      // prima (passo=64); con la 9a (Spettro IC-705)
                                      // un passo fisso avrebbe sovrapposto l'ultima
                                      // voce ai pulsanti in fondo (vedi rowStep()/
                                      // hitTestSidebar(), che deve restare in accordo)
    int y = top + kToggleH + 18;
    for (int i = 0; i < count; i++) {
      bool isA = (i == selA);
      bool isB = (i == selB);
      int rowH = (step - 8 < 56) ? step - 8 : 56;
      if (isA || isB) {
        canvas.fillRect(0, y - 8, sbw, rowH,
                         isA ? Theme::COL_ACCENT_DIM : 0x2A2A1E);
      }
      canvas.setTextColor((isA || isB) ? Theme::COL_ACCENT : Theme::COL_TEXT);
      canvas.setTextSize(Theme::TXT_SIDEBAR);   // v1.99: ingrandito (prima TXT_BODY) - c'e'
                                                  // piu' spazio con le etichette accorciate
      if (collapsed_) {
        String abbr = shortLabel(items[i].label);
        int tw = canvas.textWidth(abbr);
        canvas.drawString(abbr, (sbw - tw) / 2, y);
      } else {
        canvas.drawString(items[i].label, 24, y);
        if (isA) canvas.drawString("A", sbw - 30, y);
        if (isB) canvas.drawString("B", sbw - 30, y);
      }
      y += step;
    }

    // --- Pulsanti in fondo alla sidebar ---
    int footerTop = footerY(sh);
    canvas.fillRect(0, footerTop, sbw, 56, Theme::COL_PANEL_BG);
    canvas.setTextColor(Theme::COL_TEXT_DIM);
    canvas.setTextSize(Theme::TXT_SMALL);
    const char *rotLabels[3] = {"Auto (sensore)", "Bloccata: Orizz.", "Bloccata: Vert."};
    if (collapsed_) {
      canvas.drawString("ROT", 14, footerTop + 20);
    } else {
      canvas.drawString("Rotazione:", 16, footerTop + 6);
      canvas.setTextColor(Theme::COL_TEXT);
      canvas.drawString(rotLabels[rotationMode % 3], 16, footerTop + 30);
    }

    canvas.fillRect(0, footerTop + 60, sbw, 56,
                     splitMode_ ? Theme::COL_ACCENT_DIM : Theme::COL_PANEL_BG);
    canvas.setTextColor(splitMode_ ? Theme::COL_ACCENT : Theme::COL_TEXT_DIM);
    if (collapsed_) {
      canvas.drawString(splitMode_ ? "2:ON" : "2:OFF", 10, footerTop + 60 + 18);
    } else {
      canvas.drawString(splitMode_ ? "Doppio: ON" : "Doppio: OFF", 16, footerTop + 60 + 18);
    }

    // --- Widget di stato (dashboard vera e propria, quando home) ---
    // Orologio UTC/locale e WiFi non sono piu' qui dalla v0.83: li mostra
    // la barra di stato in alto, su ogni schermata (status_bar.h).
    // v1.90: i due widget non sono piu' segnaposto "(da portare)" - il
    // contenuto lo prepara il .ino (homeSat_/homeSpots_, vedi setHomeInfo()),
    // che ha accesso a satcore:: e alla lista spot del Cluster; qui solo disegno.
    if (selA < 0 && selB < 0) {
      int areaW = sw - sbw - 40;
      bool stacked = areaW < 760;   // schermo in verticale: uno sotto l'altro
      int colW = stacked ? areaW : (areaW - 10) / 2;
      int x1 = sbw + 20, y1 = top + 20;
      int x2 = stacked ? x1 : x1 + colW + 10, y2 = stacked ? y1 + 250 : y1;
      drawWidget(canvas, x1, y1, colW, 230, "Prossimo satellite", homeSat_, homeSatCount_);
      drawWidget(canvas, x2, y2, colW, 230, "Ultimi spot Cluster/POTA", homeSpots_, homeSpotCount_);
    }
  }

  // v1.90: righe dei due widget della home (max HOME_LINES ciascuno).
  static constexpr int HOME_LINES = 6;
  void setHomeInfo(const String *sat, int satCount, const String *spots, int spotCount) {
    homeSatCount_ = satCount < HOME_LINES ? satCount : HOME_LINES;
    homeSpotCount_ = spotCount < HOME_LINES ? spotCount : HOME_LINES;
    for (int i = 0; i < homeSatCount_; i++) homeSat_[i] = sat[i];
    for (int i = 0; i < homeSpotCount_; i++) homeSpots_[i] = spots[i];
  }

  void setSplitMode(bool on) { splitMode_ = on; }
  bool splitMode() const { return splitMode_; }

  // v1.99: tocco sulla maniglia apri/chiudi in alto alla sidebar (striscia
  // alta kToggleH, su tutta la larghezza attuale di width()) - va controllato
  // PRIMA di hitTestSidebar() dal chiamante, altrimenti ci finirebbe dentro
  // come se fosse la voce 0.
  bool hitTestToggle(int x, int y) {
    if (x >= width()) return false;
    if (y < Theme::TOPBAR_H || y >= Theme::TOPBAR_H + kToggleH) return false;
    return true;
  }

  // Ritorna l'indice della voce sidebar toccata, o -1 se il tocco non e'
  // sulla sidebar (quindi va passato al pannello attivo o ai pulsanti).
  int hitTestSidebar(int x, int y, int count) {
    if (x >= width()) return -1;
    if (y < Theme::TOPBAR_H + kToggleH) return -1;   // sotto maniglia+barra di stato, non sopra
    if (y >= footerY(Theme::screenH())) return -1;
    int row = (y - Theme::TOPBAR_H - kToggleH - 10) / rowStep(count, Theme::screenH());
    if (row < 0 || row >= count) return -1;
    return row;
  }

  // 0 = pulsante "Ruota schermo", 1 = pulsante "Doppio pannello", -1 = no hit
  int hitTestFooter(int x, int y) {
    if (x >= width()) return -1;
    int top = footerY(Theme::screenH());
    if (y < top) return -1;
    if (y < top + 56) return 0;
    if (y < top + 116) return 1;
    return -1;
  }

private:
  bool splitMode_ = false;
  bool collapsed_ = false;   // v1.99
  String homeSat_[HOME_LINES], homeSpots_[HOME_LINES];
  int homeSatCount_ = 0, homeSpotCount_ = 0;

  static constexpr int kToggleH = 40;   // v1.99: altezza della maniglia apri/chiudi

  // Dalla v0.83 la barra di stato e' in alto, non più in fondo: qui sotto
  // non c'e' più nulla da cui stare lontani, quindi il footer della
  // sidebar arriva fino quasi al bordo inferiore vero dello schermo.
  int footerY(int sh) { return sh - 130; }

  // Passo verticale di ogni voce della sidebar (v1.06): 64px come sempre
  // finche' le voci ci stanno, si restringe solo se servono di piu' - cosi'
  // draw() e hitTestSidebar() restano sempre d'accordo su dove cade ogni riga.
  // v1.99: parte da kToggleH invece che da un margine fisso di 20, per via
  // della nuova maniglia apri/chiudi in cima alla sidebar.
  int rowStep(int count, int sh) {
    int avail = footerY(sh) - (Theme::TOPBAR_H + kToggleH + 10);
    int step = (count > 0) ? avail / count : 64;
    if (step > 64) step = 64;
    if (step < 40) step = 40;   // non scendere sotto una misura ancora toccabile col dito
    return step;
  }

  // v1.99: abbreviazione automatica di un'etichetta per la sidebar compressa -
  // prime lettere fino al primo spazio/slash o a 3 caratteri, maiuscole. Niente
  // icone vere disegnate (il progetto non ha una libreria di icone, solo testo).
  static String shortLabel(const char *label) {
    String s;
    for (int i = 0; label[i] && s.length() < 3; i++) {
      char c = label[i];
      if (c == ' ' || c == '/') break;
      s += (char) toupper(c);
    }
    if (s.length() == 0) s = "?";
    return s;
  }

  void drawWidget(M5Canvas &canvas, int x, int y, int w, int h, const char *title, const String *lines, int n) {
    canvas.fillRoundRect(x, y, w, h, 12, Theme::COL_PANEL_BG);
    canvas.drawRoundRect(x, y, w, h, 12, Theme::COL_BORDER);
    canvas.setTextColor(Theme::COL_ACCENT2);
    canvas.setTextSize(Theme::TXT_SMALL);
    canvas.drawString(title, x + 20, y + 16);
    if (n <= 0) {
      canvas.setTextColor(Theme::COL_TEXT_DIM);
      canvas.drawString("(nessun dato)", x + 20, y + 52);
      return;
    }
    // prima riga in evidenza, le altre normali
    for (int i = 0; i < n; i++) {
      canvas.setTextColor(i == 0 ? Theme::COL_TEXT : Theme::COL_TEXT_DIM);
      canvas.setTextSize(i == 0 ? Theme::TXT_BODY : Theme::TXT_SMALL);
      Theme::drawFit(canvas, lines[i], x + 20, y + 52 + (i == 0 ? 0 : 14 + i * 26), w - 40);
    }
  }
};
