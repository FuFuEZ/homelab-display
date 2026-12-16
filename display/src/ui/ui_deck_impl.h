#pragma once
// ---------- PC-Deck ----------
// Wird in ui.cpp innerhalb des anonymen Namensraums eingebunden (nutzt dessen Helfer und Farben).
// Das Display zeichnet nur, was der Deck-Agent schickt; es wird immer nur die aktuelle Seite aufgebaut.

lv_obj_t *scrDeck = nullptr, *dkTitle, *dkSub, *dkDots, *dkBody, *dkConn, *dkWarn, *dkWarnLbl;
size_t dkSeenProblems = (size_t)-1;
int dkPage = -1;                    // Index in deck::pages()
uint32_t dkSeenLay = 0, dkSeenVal = 0;
bool dkSeenConn = false;

struct DkObj {
  int idx;                          // Index des Widgets in der Seite
  lv_obj_t *card = nullptr, *icon = nullptr, *lbl = nullptr, *sub = nullptr, *val = nullptr, *slider = nullptr, *sw = nullptr, *bar = nullptr, *lp = nullptr;
  uint32_t rev = 0, lastSend = 0, holdUntil = 0;
  bool dragging = false;
};
std::vector<DkObj> dkObjs;

const char *dkIcon(const String &n, bool on) {
  struct M { const char *n, *g; };
  static const M map[] = {
    {"volume", ICON_VOLUME}, {"mute", ICON_VOL_MUTE}, {"mic", ICON_MIC}, {"micoff", ICON_MIC_OFF}, {"headphones", ICON_HEADPHONES},
    {"gamepad", ICON_GAMEPAD}, {"chat", ICON_COMMENT}, {"music", ICON_MUSIC}, {"play", ICON_PLAY}, {"pause", ICON_PAUSE},
    {"prev", ICON_PREV}, {"next", ICON_NEXT}, {"stop", ICON_STOP}, {"record", ICON_RECORD}, {"lock", ICON_LOCK},
    {"moon", ICON_MOON}, {"power", ICON_POWER}, {"monitor", ICON_MONITOR}, {"microchip", ICON_CHIP}, {"gpu", ICON_FAN},
    {"memory", ICON_MEMORY}, {"temp", ICON_THERMO}, {"globe", ICON_GLOBE}, {"folder", ICON_FOLDER}, {"keyboard", ICON_KEYBOARD},
    {"cube", ICON_CUBE}, {"bolt", ICON_BOLT}, {"plus", ICON_PLUS}, {"home", ICON_HOME}, {"gear", ICON_GEAR}, {"star", ICON_STAR},
    {"terminal", ICON_TERMINAL}, {"camera", ICON_CAMERA}, {"rotate", ICON_ROTATE}, {"light", ICON_BULB}, {"bell", ICON_BELL},
    {"film", ICON_FILM}, {"code", ICON_CODE}, {"check", ICON_CHECK}, {"xmark", ICON_XMARK}, {"download", ICON_DOWNLOAD},
    {"upload", ICON_UPLOAD}, {"wifi", ICON_WIFI}, {"print", ICON_PRINT}, {"heart", ICON_HEART}, {"user", ICON_USER},
    {"cart", ICON_CART}, {"fan", ICON_FAN}, {"plug", ICON_PLUG}, {"tv", ICON_TV}, {"fire", ICON_FIRE}, {"desktop", ICON_DESKTOP}};
  if (on && n == "volume") return ICON_VOL_MUTE;
  if (on && n == "mic") return ICON_MIC_OFF;
  for (auto &m : map) if (n == m.n) return m.g;
  return "";
}

bool dkVisible(const DeckPage &p) { return !p.hidden; }

void dkSetPage(int idx, bool report);
void dkBuild();

void dkUpdateHeader() {
  auto &pg = deck::pages();
  lv_obj_clean(dkDots);
  if (dkPage < 0 || dkPage >= (int)pg.size()) {
    lv_label_set_text(dkTitle, g_settings.deckPcName.length() ? g_settings.deckPcName.c_str() : "PC");
    lv_label_set_text(dkSub, "");
    return;
  }
  const DeckPage &p = pg[dkPage];
  lv_label_set_text(dkTitle, p.title.c_str());
  lv_label_set_text(dkSub, p.sub.c_str());
  lv_obj_align_to(dkSub, dkTitle, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -1);
  int vis = 0;
  for (auto &x : pg) if (dkVisible(x)) vis++;
  if (vis < 2) return;
  for (size_t i = 0; i < pg.size(); i++) {
    if (!dkVisible(pg[i])) continue;
    lv_obj_t *d = box(dkDots);
    bool cur = (int)i == dkPage;
    lv_obj_set_size(d, cur ? 12 : 5, 5);
    lv_obj_set_style_radius(d, 3, 0);
    lv_obj_set_style_bg_color(d, cur ? C_ACCENT : C_BORDER, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
  }
}

// nächste/vorige sichtbare Seite
void dkStep(int dir) {
  auto &pg = deck::pages();
  int n = pg.size();
  if (!n) return;
  int i = dkPage < 0 ? 0 : dkPage;
  for (int k = 0; k < n; k++) {
    i = (i + dir + n) % n;
    if (dkVisible(pg[i])) { dkSetPage(i, true); return; }
  }
}

lv_color_t dkColor(const DeckWidget &w) { return w.hasColor ? lv_color_hex(w.color) : C_ACCENT; }

void dkStyleSlider(lv_obj_t *s, lv_color_t c) {
  lv_obj_set_style_bg_color(s, C_BG, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(s, 6, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s, c, LV_PART_INDICATOR);
  lv_obj_set_style_radius(s, 6, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
  lv_obj_set_style_pad_all(s, 2, LV_PART_KNOB);
  lv_obj_set_style_shadow_width(s, 0, LV_PART_KNOB);
  lv_obj_set_ext_click_area(s, 10);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);   // Ziehen am Regler soll nicht die Seite wechseln
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLL_CHAIN);
}

// Werte eines Widgets in die Objekte schreiben
void dkRefresh(DkObj &o) {
  auto &pg = deck::pages();
  if (dkPage < 0 || dkPage >= (int)pg.size() || o.idx >= (int)pg[dkPage].w.size()) return;
  const DeckWidget &w = pg[dkPage].w[o.idx];
  o.rev = w.rev;
  lv_color_t c = dkColor(w);
  bool active = w.on && (w.kind == 'b' || w.kind == 't');
  if (o.card) {
    if (w.al) card(o.card, C_ERR_BG, C_ERR, 2, 9);   // z. B. Mikro stumm → rot
    else card(o.card, active ? lv_color_mix(c, C_TILE, 40) : C_TILE, active ? c : C_BORDER, active ? 2 : 1, 9);
    lv_obj_set_style_opa(o.card, w.dis ? LV_OPA_50 : LV_OPA_COVER, 0);
  }
  if (o.icon) {
    lv_label_set_text(o.icon, dkIcon(w.icon, w.on));
    lv_obj_set_style_text_color(o.icon, w.al || ((w.kind == 'v' || w.kind == 'h') && w.on) ? C_ERR : c, 0);
  }
  if (o.lbl) lv_label_set_text(o.lbl, w.label.c_str());
  if (o.sub) lv_label_set_text(o.sub, w.kind == 'a' ? w.s2.c_str() : w.sub.c_str());
  if (o.val) {
    lv_label_set_text(o.val, w.vt.length() ? w.vt.c_str() : (w.hasV ? String(w.v).c_str() : ""));
    if (w.kind != 'a') lv_obj_set_style_text_color(o.val, w.al ? C_ERR_T : C_MUTED, 0);
  }
  if (o.sub && w.kind != 'a') lv_obj_set_style_text_color(o.sub, w.al ? C_ERR_T : C_MUTED, 0);
  if (o.slider && !o.dragging && millis() > o.holdUntil) {
    lv_slider_set_value(o.slider, w.v, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(o.slider, w.al ? C_ERR : w.on ? C_MUTED : c, LV_PART_INDICATOR);
    if (w.dis) lv_obj_add_state(o.slider, LV_STATE_DISABLED); else lv_obj_clear_state(o.slider, LV_STATE_DISABLED);
  }
  if (o.sw) {
    lv_obj_set_style_bg_color(o.sw, w.al ? C_ERR : w.on ? c : C_BORDER, 0);
    lv_obj_t *k = lv_obj_get_child(o.sw, 0);
    lv_obj_align(k, w.on ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, w.on ? -2 : 2, 0);
  }
  if (o.bar) {
    int v = constrain((int)w.v, 0, 100);
    lv_bar_set_value(o.bar, v, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(o.bar, w.kind == 'a' && v >= 90 ? C_ERR : w.kind == 'a' && v >= 75 ? C_WARN : c, LV_PART_INDICATOR);
  }
}

DkObj *dkFind(lv_event_t *e) {
  size_t i = (size_t)(uintptr_t)lv_event_get_user_data(e);
  return i < dkObjs.size() ? &dkObjs[i] : nullptr;
}

const DeckWidget *dkWidget(const DkObj &o) {
  auto &pg = deck::pages();
  if (dkPage < 0 || dkPage >= (int)pg.size() || o.idx >= (int)pg[dkPage].w.size()) return nullptr;
  return &pg[dkPage].w[o.idx];
}

void dkTap(lv_event_t *e) {
  DkObj *o = dkFind(e);
  const DeckWidget *w = o ? dkWidget(*o) : nullptr;
  if (!w || (w->dis && w->kind != 'b')) return;
  deck::sendInput(w->id, "tap");
}

void dkLong(lv_event_t *e) {
  DkObj *o = dkFind(e);
  const DeckWidget *w = o ? dkWidget(*o) : nullptr;
  if (!w) return;
  deck::sendInput(w->id, "long");
  lv_obj_t *t = lv_event_get_target(e);
  lv_obj_set_style_border_color(t, C_ACCENT, 0);
}

void dkSlider(lv_event_t *e) {
  DkObj *o = dkFind(e);
  const DeckWidget *w = o ? dkWidget(*o) : nullptr;
  if (!w) return;
  lv_event_code_t code = lv_event_get_code(e);
  int v = lv_slider_get_value(o->slider);
  if (code == LV_EVENT_PRESSED) { o->dragging = true; return; }
  if (code == LV_EVENT_VALUE_CHANGED) {
    // Anzeige sofort mitziehen
    if (o->val) {
      String t = w->min < 0 ? (v < -2 ? "Spiel " + String(-v) + "%" : v > 2 ? "Chat " + String(v) + "%" : String("Mitte")) : String(v);
      lv_label_set_text(o->val, t.c_str());
    }
    if (millis() - o->lastSend >= 90) { o->lastSend = millis(); deck::sendInput(w->id, "chg", v); }
    return;
  }
  if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    o->dragging = false;
    o->holdUntil = millis() + 1200;
    deck::sendInput(w->id, "rel", v);
  }
}

void dkMakeWidget(lv_obj_t *parent, int idx, const DeckWidget &w, lv_coord_t x, lv_coord_t y, lv_coord_t cw, lv_coord_t ch) {
  dkObjs.push_back(DkObj{});
  size_t oi = dkObjs.size() - 1;
  DkObj &o = dkObjs[oi];
  o.idx = idx;
  void *ud = (void *)(uintptr_t)oi;
  lv_color_t c = dkColor(w);

  o.card = box(parent);
  lv_obj_set_pos(o.card, x, y);
  lv_obj_set_size(o.card, cw, ch);
  card(o.card, C_TILE, C_BORDER, 1, 9);
  lv_obj_set_style_pad_all(o.card, 0, 0);
  lv_obj_set_style_bg_color(o.card, C_TILE_PR, LV_STATE_PRESSED);
  bool small = ch < 52;

  if (w.kind == 'v') {
    o.lbl = label(o.card, &font_de_12, C_TEXT, "");
    lv_obj_set_width(o.lbl, cw - 4);
    lv_label_set_long_mode(o.lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(o.lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(o.lbl, LV_ALIGN_TOP_MID, 0, 3);
    o.val = label(o.card, &font_de_12, C_MUTED, "");
    lv_obj_align(o.val, LV_ALIGN_TOP_MID, 0, 17);
    // Symbol unten = Stumm-Knopf
    lv_obj_t *ib = box(o.card);
    lv_obj_add_flag(ib, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(ib, cw, 26);
    lv_obj_align(ib, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_radius(ib, 8, 0);
    lv_obj_set_style_bg_color(ib, C_TILE_PR, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ib, LV_OPA_COVER, LV_STATE_PRESSED);
    o.icon = label(ib, &font_de_14, c, "");
    lv_obj_center(o.icon);
    lv_obj_add_event_cb(ib, dkTap, LV_EVENT_SHORT_CLICKED, ud);
    lv_obj_add_event_cb(ib, dkLong, LV_EVENT_LONG_PRESSED, ud);
    o.slider = lv_slider_create(o.card);
    lv_coord_t sw = cw >= 44 ? 20 : cw - 18;
    lv_obj_set_size(o.slider, sw, ch - 42 - 32);
    lv_obj_align(o.slider, LV_ALIGN_TOP_MID, 0, 42);
  } else if (w.kind == 'h') {
    o.icon = label(o.card, &font_de_14, c, "");
    lv_obj_set_pos(o.icon, 8, 5);
    o.lbl = label(o.card, &font_de_14, C_TEXT, "");
    lv_obj_set_pos(o.lbl, w.icon.length() ? 30 : 10, 5);
    lv_obj_set_size(o.lbl, cw / 2 - 20, lv_font_get_line_height(&font_de_14));
    lv_label_set_long_mode(o.lbl, LV_LABEL_LONG_DOT);
    o.val = label(o.card, &font_de_12, C_MUTED, "");
    lv_obj_align(o.val, LV_ALIGN_TOP_RIGHT, -8, 7);
    o.slider = lv_slider_create(o.card);
    lv_obj_set_size(o.slider, cw - 28, small ? 12 : 16);
    lv_obj_align(o.slider, LV_ALIGN_BOTTOM_MID, 0, small ? -6 : -10);
    lv_obj_add_flag(o.card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o.card, dkLong, LV_EVENT_LONG_PRESSED, ud);
  } else if (w.kind == 'a') {
    o.icon = label(o.card, &font_de_12, c, "");
    lv_obj_set_pos(o.icon, 7, 5);
    o.lbl = label(o.card, &font_de_12, C_MUTED, "");
    lv_obj_set_pos(o.lbl, 24, 5);
    lv_obj_set_width(o.lbl, cw - 28);
    lv_label_set_long_mode(o.lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_height(o.lbl, lv_font_get_line_height(&font_de_12));
    o.val = label(o.card, ch >= 70 ? &font_de_22 : &font_de_18, C_TEXT, "");
    lv_obj_set_pos(o.val, 7, ch >= 70 ? 24 : 20);
    if (ch >= 70) {
      o.sub = label(o.card, &font_de_12, C_MUTED, "");
      lv_obj_set_pos(o.sub, 7, 50);
      lv_obj_set_width(o.sub, cw - 12);
      lv_label_set_long_mode(o.sub, LV_LABEL_LONG_DOT);
      lv_obj_set_height(o.sub, lv_font_get_line_height(&font_de_12));
    }
    if (w.hasV && ch >= 56) {
      o.bar = lv_bar_create(o.card);
      lv_obj_set_size(o.bar, cw - 14, 5);
      lv_obj_align(o.bar, LV_ALIGN_BOTTOM_MID, 0, -7);
      lv_bar_set_range(o.bar, 0, 100);
      lv_obj_set_style_bg_color(o.bar, C_BG, LV_PART_MAIN);
      lv_obj_set_style_bg_opa(o.bar, LV_OPA_COVER, LV_PART_MAIN);
    }
    lv_obj_add_flag(o.card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o.card, dkTap, LV_EVENT_SHORT_CLICKED, ud);
    lv_obj_add_event_cb(o.card, dkLong, LV_EVENT_LONG_PRESSED, ud);
  } else {   // Taste / Schalter
    lv_obj_add_flag(o.card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o.card, dkTap, LV_EVENT_SHORT_CLICKED, ud);
    lv_obj_add_event_cb(o.card, dkLong, LV_EVENT_LONG_PRESSED, ud);
    bool wide = cw > ch * 1.6f;
    o.icon = label(o.card, small ? &font_de_14 : &font_de_18, c, "");
    o.lbl = label(o.card, small ? &font_de_12 : &font_de_14, C_TEXT, "");
    lv_label_set_long_mode(o.lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_height(o.lbl, lv_font_get_line_height(small ? &font_de_12 : &font_de_14));
    if (small && !wide && cw < 90) {   // schmal + niedrig: Symbol oben, Text darunter
      lv_obj_set_style_text_font(o.icon, &font_de_14, 0);
      lv_obj_align(o.icon, LV_ALIGN_TOP_MID, 0, 5);
      lv_obj_set_width(o.lbl, cw - 8);
      lv_obj_set_style_text_align(o.lbl, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_align(o.lbl, LV_ALIGN_BOTTOM_MID, 0, -4);
    } else if (small || wide) {   // Symbol links, Text daneben
      lv_obj_align(o.icon, LV_ALIGN_LEFT_MID, 8, 0);
      lv_obj_set_width(o.lbl, cw - 38 - (w.kind == 't' ? 28 : 0));
      lv_obj_align(o.lbl, LV_ALIGN_LEFT_MID, 32, (!small && w.sub.length()) ? -8 : 0);
      if (!small && w.sub.length()) {
        o.sub = label(o.card, &font_de_12, C_MUTED, "");
        lv_obj_set_width(o.sub, cw - 38);
        lv_label_set_long_mode(o.sub, LV_LABEL_LONG_DOT);
        lv_obj_set_height(o.sub, lv_font_get_line_height(&font_de_12));
        lv_obj_align(o.sub, LV_ALIGN_LEFT_MID, 32, 9);
      }
    } else {
      lv_obj_set_pos(o.icon, 8, 7);
      lv_obj_set_width(o.lbl, cw - 14);
      bool sub = w.sub.length() && ch >= 60;
      lv_obj_align(o.lbl, LV_ALIGN_BOTTOM_LEFT, 7, sub ? -18 : -6);
      if (sub) {
        o.sub = label(o.card, &font_de_12, C_MUTED, "");
        lv_obj_set_width(o.sub, cw - 14);
        lv_label_set_long_mode(o.sub, LV_LABEL_LONG_DOT);
        lv_obj_set_height(o.sub, lv_font_get_line_height(&font_de_12));
        lv_obj_align(o.sub, LV_ALIGN_BOTTOM_LEFT, 7, -4);
      }
    }
    if (w.kind == 't') {
      o.sw = box(o.card);
      lv_obj_set_size(o.sw, 26, 14);
      lv_obj_set_style_radius(o.sw, 7, 0);
      lv_obj_set_style_bg_opa(o.sw, LV_OPA_COVER, 0);
      lv_obj_align(o.sw, small || wide ? LV_ALIGN_RIGHT_MID : LV_ALIGN_TOP_RIGHT, -7, small || wide ? 0 : 9);
      lv_obj_t *k = box(o.sw);
      lv_obj_set_size(k, 10, 10);
      lv_obj_set_style_radius(k, 5, 0);
      lv_obj_set_style_bg_color(k, lv_color_white(), 0);
      lv_obj_set_style_bg_opa(k, LV_OPA_COVER, 0);
    }
  }
  if (o.slider) {
    lv_slider_set_range(o.slider, w.min, w.max);
    dkStyleSlider(o.slider, c);
    lv_obj_add_event_cb(o.slider, dkSlider, LV_EVENT_ALL, ud);
  }
  if (w.lp && w.kind != 'v') {   // kleiner Punkt: hat eine Aktion für langes Drücken
    o.lp = box(o.card);
    lv_obj_set_size(o.lp, 4, 4);
    lv_obj_set_style_radius(o.lp, 2, 0);
    lv_obj_set_style_bg_color(o.lp, C_MUTED, 0);
    lv_obj_set_style_bg_opa(o.lp, LV_OPA_COVER, 0);
    lv_obj_align(o.lp, LV_ALIGN_BOTTOM_RIGHT, -4, -4);
  }
  dkRefresh(o);
}

void dkWakeClicked(lv_event_t *) {
  if (deck::wakePc()) ui::toast("Weck-Signal an den PC gesendet");
  else ui::toast("MAC-Adresse des PCs unbekannt – Agent einmal verbinden");
}

void dkShowOffline() {
  deck::Status s = deck::status();
  lv_obj_t *c = box(dkBody);
  lv_obj_set_size(c, SCREEN_W - 16, SCREEN_H - 34 - 12);
  lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 2);
  card(c, C_TILE, C_BORDER, 1, 10);
  lv_obj_t *ic = label(c, &font_de_22, C_MUTED, ICON_DESKTOP);
  lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 14);
  String name = g_settings.deckPcName.length() ? g_settings.deckPcName : String("PC");
  lv_obj_t *t = label(c, &font_de_18, C_TEXT, (name + " nicht verbunden").c_str());
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 46);
  String hint;
  if (!g_settings.deckEnabled) hint = "PC-Deck ist im Webinterface ausgeschaltet.";
  else if (!g_settings.deckKey.length()) hint = "Im Webinterface unter PC-Deck einen Schlüssel eintragen.";
  else if (s.lastError.length()) hint = s.lastError;
  else hint = "PC aus oder HomelabDeck.exe läuft nicht.";
  lv_obj_t *h = label(c, &font_de_12, C_MUTED, hint.c_str());
  lv_obj_set_width(h, SCREEN_W - 40);
  lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 72);
  if (g_settings.deckPcMac.length() == 17) {
    lv_obj_t *b = box(c);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(b, 170, 40);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -14);
    card(b, C_ACCENT, C_ACCENT, 0, 10);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x0e7490), LV_STATE_PRESSED);
    lv_obj_t *bl = label(b, &font_de_14, C_BG, ICON_POWER "  PC einschalten");
    lv_obj_center(bl);
    lv_obj_add_event_cb(b, dkWakeClicked, LV_EVENT_CLICKED, nullptr);
  }
}

void dkBuild() {
  lv_obj_clean(dkBody);
  dkObjs.clear();
  auto &pg = deck::pages();
  deck::Status s = deck::status();
  dkSeenConn = s.connected;
  dkSeenLay = deck::layoutRev();
  dkSeenVal = deck::valueRev();
  lv_obj_set_style_bg_color(dkConn, s.connected ? C_OK : C_ERR, 0);
  if (!s.connected || pg.empty()) {
    dkPage = -1;
    dkUpdateHeader();
    if (!s.connected) dkShowOffline();
    else {
      lv_obj_t *l = label(dkBody, &font_de_14, C_MUTED, "Warte auf Seiten vom PC ...");
      lv_obj_center(l);
    }
    return;
  }
  int want = dkWantPage.length() ? deck::pageIndex(dkWantPage) : -1;
  if (want < 0) want = dkPage >= 0 && dkPage < (int)pg.size() ? dkPage : -1;
  if (want < 0) for (size_t i = 0; i < pg.size(); i++) if (dkVisible(pg[i])) { want = i; break; }
  if (want < 0) want = 0;
  dkPage = want;
  const DeckPage &p = pg[dkPage];
  dkWantPage = p.id;
  dkUpdateHeader();
  const lv_coord_t gap = 5, pad = 6;
  lv_coord_t W = SCREEN_W - 2 * pad, H = SCREEN_H - 34 - pad - 2;
  float cw = (W - gap * (p.cols - 1)) / (float)p.cols, ch = (H - gap * (p.rows - 1)) / (float)p.rows;
  dkObjs.reserve(p.w.size());
  for (size_t i = 0; i < p.w.size(); i++) {
    const DeckWidget &w = p.w[i];
    lv_coord_t x = pad + lroundf(w.x * (cw + gap)), y = 2 + lroundf(w.y * (ch + gap));
    lv_coord_t ww = lroundf(w.w * cw + (w.w - 1) * gap), hh = lroundf(w.h * ch + (w.h - 1) * gap);
    dkMakeWidget(dkBody, i, w, x, y, ww, hh);
  }
}

void dkSetPage(int idx, bool report) {
  auto &pg = deck::pages();
  if (idx < 0 || idx >= (int)pg.size()) return;
  dkWantPage = pg[idx].id;
  dkPage = idx;
  if (report) deck::sendPage(dkWantPage); else deck::setCurrentPage(dkWantPage);
  if (scrDeck) dkBuild();
}

void dkEnsure() {
  if (scrDeck) return;
  scrDeck = newScreen();
  lv_obj_t *h = box(scrDeck);
  lv_obj_set_size(h, SCREEN_W, 34);
  lv_obj_t *back = box(h);
  lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(back, 40, 34);
  lv_obj_set_style_radius(back, 8, 0);
  lv_obj_set_style_bg_color(back, C_TILE_PR, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(back, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_t *bl = label(back, &font_de_14, C_ACCENT, ICON_CHEV_LEFT);
  lv_obj_center(bl);
  lv_obj_add_event_cb(back, [](lv_event_t *) { ui::showHome(); }, LV_EVENT_CLICKED, nullptr);
  dkConn = box(h);
  lv_obj_set_size(dkConn, 7, 7);
  lv_obj_set_style_radius(dkConn, 4, 0);
  lv_obj_set_style_bg_opa(dkConn, LV_OPA_COVER, 0);
  lv_obj_align(dkConn, LV_ALIGN_LEFT_MID, 40, 0);
  dkTitle = label(h, &font_de_14, C_TEXT, "");
  lv_obj_align(dkTitle, LV_ALIGN_LEFT_MID, 54, 0);
  dkSub = label(h, &font_de_12, C_MUTED, "");
  // Seitenwechsel: Pfeile rechts oben + Wischen
  for (int dir : {-1, 1}) {
    lv_obj_t *a = box(h);
    lv_obj_add_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(a, 34, 30);
    lv_obj_align(a, LV_ALIGN_RIGHT_MID, dir < 0 ? -40 : -4, 0);
    lv_obj_set_style_radius(a, 8, 0);
    lv_obj_set_style_bg_color(a, C_TILE, 0);
    lv_obj_set_style_bg_opa(a, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(a, C_TILE_PR, LV_STATE_PRESSED);
    lv_obj_t *al = label(a, &font_de_12, C_MUTED, dir < 0 ? ICON_CHEV_LEFT : ICON_CHEV_RIGHT);
    lv_obj_center(al);
    lv_obj_add_event_cb(a, [](lv_event_t *e) { dkStep((int)(intptr_t)lv_event_get_user_data(e)); }, LV_EVENT_CLICKED, (void *)(intptr_t)dir);
  }
  // Homelab-Probleme auch im Deck sichtbar (antippen → Fehlerliste)
  dkWarn = box(h);
  lv_obj_add_flag(dkWarn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(dkWarn, LV_SIZE_CONTENT, 24);
  lv_obj_set_style_pad_hor(dkWarn, 6, 0);
  lv_obj_set_style_radius(dkWarn, 12, 0);
  lv_obj_set_style_bg_color(dkWarn, C_ERR_PILL, 0);
  lv_obj_set_style_bg_opa(dkWarn, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(dkWarn, C_ERR, 0);
  lv_obj_set_style_border_width(dkWarn, 1, 0);
  lv_obj_align(dkWarn, LV_ALIGN_RIGHT_MID, -124, 0);
  lv_obj_set_ext_click_area(dkWarn, 6);
  dkWarnLbl = label(dkWarn, &font_de_12, C_ERR_T, "");
  lv_obj_center(dkWarnLbl);
  lv_obj_add_flag(dkWarn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(dkWarn, [](lv_event_t *) { showProblems(); }, LV_EVENT_CLICKED, nullptr);

  dkDots = box(h);
  lv_obj_set_size(dkDots, 70, 6);
  lv_obj_align(dkDots, LV_ALIGN_RIGHT_MID, -80, 0);
  lv_obj_set_flex_flow(dkDots, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(dkDots, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(dkDots, 4, 0);

  dkBody = box(scrDeck);
  lv_obj_set_pos(dkBody, 0, 34);
  lv_obj_set_size(dkBody, SCREEN_W, SCREEN_H - 34);
  lv_obj_add_flag(dkBody, LV_OBJ_FLAG_CLICKABLE);   // für Wischgesten
  lv_obj_add_event_cb(scrDeck, [](lv_event_t *) {
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_get_act());
    if (d == LV_DIR_LEFT) dkStep(1);
    else if (d == LV_DIR_RIGHT) dkStep(-1);
  }, LV_EVENT_GESTURE, nullptr);
}

void openDeck(const String &page) {
  dkEnsure();
  if (page.length()) dkWantPage = page;
  dkBuild();
  if (dkPage >= 0) deck::sendPage(deck::pages()[dkPage].id);
  lv_scr_load(scrDeck);
}

void dkUpdateWarn() {
  if (!scrDeck) return;
  size_t n = g_state.problems.size();
  if (n == dkSeenProblems) return;
  dkSeenProblems = n;
  if (!n) { lv_obj_add_flag(dkWarn, LV_OBJ_FLAG_HIDDEN); return; }
  lv_label_set_text(dkWarnLbl, (String(ICON_WARN " ") + n).c_str());
  lv_obj_set_style_bg_color(dkWarn, g_state.overall() == Health::Error ? C_ERR_PILL : C_WARN_PILL, 0);
  lv_obj_set_style_border_color(dkWarn, sevColor(g_state.overall()), 0);
  lv_obj_set_style_text_color(dkWarnLbl, sevText(g_state.overall()), 0);
  lv_obj_clear_flag(dkWarn, LV_OBJ_FLAG_HIDDEN);
}

bool deckAuto() { return g_settings.deckEnabled && g_settings.deckAutoShow && deck::status().connected; }

// regelmäßig aus ui::update()
void deckUpdate() {
  // PC eben angegangen (Agent verbunden) → Deck zeigen
  static bool wasConn = false;
  bool conn = deck::status().connected;
  if (conn && !wasConn && g_settings.deckAutoShow) {
    lv_obj_t *act = lv_scr_act();
    if (act != scrDeck && act != scrCal && act != scrMsg && !modalOpen()) openDeck(dkWantPage);
  }
  wasConn = conn;
  dkUpdateWarn();
  String page, msg;
  bool open = false;
  if (deck::takeShow(page, open) && deck::pageIndex(page) >= 0) {
    lv_obj_t *act = lv_scr_act();
    if (act == scrDeck && scrDeck) dkSetPage(deck::pageIndex(page), false);
    else if (open && act != scrCal && act != scrMsg && !modalOpen()) { hal_display::boost(5); openDeck(page); }
    else { dkWantPage = page; deck::setCurrentPage(page); }
  }
  if (deck::takeToast(msg)) ui::toast(msg);
  if (!scrDeck || lv_scr_act() != scrDeck) return;
  deck::Status s = deck::status();
  if (s.connected != dkSeenConn || deck::layoutRev() != dkSeenLay) { dkBuild(); return; }
  if (deck::valueRev() != dkSeenVal) {
    dkSeenVal = deck::valueRev();
    auto &pg = deck::pages();
    if (dkPage < 0 || dkPage >= (int)pg.size()) return;
    for (auto &o : dkObjs)
      if (o.idx < (int)pg[dkPage].w.size() && pg[dkPage].w[o.idx].rev != o.rev) dkRefresh(o);
  }
  // nach dem Loslassen eines Reglers den letzten Stand vom PC übernehmen
  for (auto &o : dkObjs)
    if (o.slider && !o.dragging && o.holdUntil && millis() > o.holdUntil) { o.holdUntil = 0; dkRefresh(o); }
}

bool deckKeepAwake() { return scrDeck && lv_scr_act() == scrDeck && deck::status().connected; }
