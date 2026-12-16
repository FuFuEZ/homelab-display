// Oberfläche nach Design A ("Kacheln"): Startseite mit 6 Kacheln, Status-Anzeige oben rechts,
// Fehlerliste, generische Listen-Unterseiten, Touch-Kalibrierung.
#include "../wol.h"
#include "../guestact.h"
#include "ui.h"
#include "ui_icons.h"
#include "config.h"
#include "../settings.h"
#include "../eventlog.h"
#include "../hal_display.h"
#include "../net.h"
#include "../calendar.h"
#include "../worker.h"
#include "../ha.h"
#include "../deck.h"
#include <lvgl.h>
#include <WiFi.h>
#include <time.h>

LV_FONT_DECLARE(font_de_12);
LV_FONT_DECLARE(font_de_14);
LV_FONT_DECLARE(font_de_18);
LV_FONT_DECLARE(font_de_22);
LV_FONT_DECLARE(font_clock_60);
LV_FONT_DECLARE(font_wx_30);

namespace {

// ---------------- Farben (wie im Design) ----------------
lv_color_t C_BG, C_TILE, C_TILE_PR, C_BORDER, C_TEXT, C_MUTED, C_ACCENT;
lv_color_t C_OK, C_OK_BG, C_WARN, C_WARN_T, C_WARN_BG, C_ERR, C_ERR_T, C_ERR_BG, C_ERR_PILL, C_WARN_PILL;

void initColors() {
  C_BG = lv_color_hex(0x0b0e14);     C_TILE = lv_color_hex(0x131722);   C_TILE_PR = lv_color_hex(0x1d2333);
  C_BORDER = lv_color_hex(0x1e2533); C_TEXT = lv_color_hex(0xe6e9ef);   C_MUTED = lv_color_hex(0x9aa4b2);
  C_ACCENT = lv_color_hex(0x22d3ee);
  C_OK = lv_color_hex(0x34d399);     C_OK_BG = lv_color_hex(0x0f2a20);
  C_WARN = lv_color_hex(0xfbbf24);   C_WARN_T = lv_color_hex(0xfcd34d); C_WARN_BG = lv_color_hex(0x1f1a10);
  C_ERR = lv_color_hex(0xf87171);    C_ERR_T = lv_color_hex(0xfca5a5);  C_ERR_BG = lv_color_hex(0x1f1216);
  C_ERR_PILL = lv_color_hex(0x3a1418); C_WARN_PILL = lv_color_hex(0x3a2e10);
}

bool isProblem(Health h) { return h == Health::Warn || h == Health::Error; }
lv_color_t sevColor(Health h) { return h == Health::Error ? C_ERR : h == Health::Warn ? C_WARN : h == Health::Ok ? C_OK : C_MUTED; }
lv_color_t sevText(Health h)  { return h == Health::Error ? C_ERR_T : h == Health::Warn ? C_WARN_T : C_TEXT; }
lv_color_t sevBg(Health h)    { return h == Health::Error ? C_ERR_BG : h == Health::Warn ? C_WARN_BG : C_TILE; }
Health worse(Health a, Health b) { return (uint8_t)a > (uint8_t)b ? a : b; }

// ---------------- Helfer ----------------
lv_obj_t *box(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *txt) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, txt);
  return l;
}

lv_obj_t *newScreen() {
  lv_obj_t *s = lv_obj_create(nullptr);
  lv_obj_remove_style_all(s);
  lv_obj_set_style_bg_color(s, C_BG, 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(s, C_TEXT, 0);
  lv_obj_set_style_text_font(s, &font_de_14, 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  return s;
}

void card(lv_obj_t *o, lv_color_t bg, lv_color_t border, uint8_t borderW, uint8_t radius) {
  lv_obj_set_style_bg_color(o, bg, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(o, border, 0);
  lv_obj_set_style_border_width(o, borderW, 0);
  lv_obj_set_style_radius(o, radius, 0);
}

String fmtNow(const char *fmt) {
  time_t now = time(nullptr);
  if (now < 1700000000) return "--:--";
  struct tm t; localtime_r(&now, &t);
  char b[24]; strftime(b, sizeof(b), fmt, &t);
  return b;
}

String fmtEpoch(uint32_t epoch, const char *fmt) {
  if (epoch < 1700000000) return "--:--";
  time_t e = epoch; struct tm t; localtime_r(&e, &t);
  char b[24]; strftime(b, sizeof(b), fmt, &t);
  return b;
}

String dateDe() {
  time_t now = time(nullptr);
  if (now < 1700000000) return "";
  static const char *wd[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  struct tm t; localtime_r(&now, &t);
  char b[16]; snprintf(b, sizeof(b), "%s %02d.%02d.", wd[t.tm_wday], t.tm_mday, t.tm_mon + 1);
  return b;
}

String fmtUptime(uint32_t s) {
  if (s >= 86400) return String(s / 86400) + " T " + String((s % 86400) / 3600) + " h";
  if (s >= 3600) return String(s / 3600) + " h " + String((s % 3600) / 60) + " min";
  return String(s / 60) + " min";
}

// "Heute", "Morgen" oder "Mo 02.11."
String dayWord(uint32_t epoch) {
  time_t now = time(nullptr), e = epoch;
  struct tm a, b;
  localtime_r(&now, &a);
  localtime_r(&e, &b);
  a.tm_hour = a.tm_min = a.tm_sec = 0; b.tm_hour = b.tm_min = b.tm_sec = 0;
  long diff = lround(difftime(mktime(&b), mktime(&a)) / 86400.0);
  if (diff <= 0) return "Heute";
  if (diff == 1) return "Morgen";
  static const char *wd[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  char buf[16];
  localtime_r(&e, &b);
  snprintf(buf, sizeof(buf), "%s %02d.%02d.", wd[b.tm_wday], b.tm_mday, b.tm_mon + 1);
  return buf;
}

String hhmmOf(uint32_t epoch) {
  time_t e = epoch; struct tm t; localtime_r(&e, &t);
  char b[8]; strftime(b, sizeof(b), "%H:%M", &t);
  return b;
}

String fmtGB(uint64_t b) {
  char t[16]; snprintf(t, sizeof(t), "%.1f", b / 1e9);
  String s(t); s.replace('.', ',');
  return s;
}

void deComma(char *s) { for (; *s; s++) if (*s == '.') *s = ','; }

String fmtMbit(float v) {
  char t[16];
  snprintf(t, sizeof(t), v < 10 ? "%.1f" : "%.0f", v);
  String s(t); s.replace('.', ',');
  return s;
}

String fmtPct(float v) {
  char t[16];
  snprintf(t, sizeof(t), v >= 99.995f ? "100 %%" : "%.2f %%", v);
  String s(t); s.replace('.', ',');
  return s;
}

String fmtUptimeShort(uint32_t s) {
  if (s >= 86400) return String(s / 86400) + " T";
  if (s >= 3600) return String(s / 3600) + " h";
  return String(s / 60) + " min";
}

int pct(uint64_t a, uint64_t b) { return b ? (int)(a * 100ULL / b) : 0; }

// ---------------- Bildschirme ----------------
lv_obj_t *scrHome = nullptr, *scrList = nullptr, *scrProblems = nullptr, *scrMsg = nullptr, *scrCal = nullptr;
lv_obj_t *scrSaver = nullptr;

// Bildschirmschoner (Design S2)
lv_obj_t *svTime, *svWday, *svDate, *svWxIcon, *svWxTemp, *svWxText, *svBar, *svBarIcon, *svBarText, *svBarRight;
struct SvDay { lv_obj_t *day, *icon, *max, *min; } svDays[3];
lv_obj_t *svCal, *svCalWhen[2], *svCalTitle[2];

// Startseite
lv_obj_t *lblTime, *lblDate, *lblDemo, *pill, *pillLbl;
struct Tile { lv_obj_t *obj, *icon, *dot, *state, *name, *main, *unit, *sub; bool showDot; };
enum TileId { T_PVE = 0, T_GUESTS, T_SERVICES, T_NET, T_EVENTS, T_SYSTEM, T_BAMBU, T_CALTILE, T_WEATHER, T_PC, T_COUNT,
              T_GUEST_DETAIL = 100, T_CALENDAR = 101 };
struct TileDef { const char *key, *icon, *name; bool dot; };
const TileDef tileDefs[T_COUNT] = {
  {"pve", ICON_SERVER, "Proxmox", true},   {"guests", ICON_LAYERS, "Gäste", true},
  {"ha", ICON_HOME, "Zuhause", false},     {"net", ICON_GLOBE, "Internet", true},
  {"events", ICON_LIST, "Ereignisse", false}, {"system", ICON_SLIDERS, "System", false},
  {"bambu", ICON_PRINT, "3D-Drucker", true},  {"calendar", ICON_CALENDAR, "Termine", false},
  {"weather", ICON_CLOUD_SUN, "Wetter", false}, {"pc", ICON_DESKTOP, "PC", true}};
uint32_t detailKey = 0;
Tile tiles[T_COUNT];
lv_obj_t *homeTv = nullptr, *pageDots = nullptr;
String homeSig;
bool calFromSaver = false;

// Listen-Seite
lv_obj_t *listTitle, *listTime, *listBody;
int listKind = -1;

// Fehlerliste
lv_obj_t *probTitle, *probTime, *probBody;

// Meldungen (Boot / WLAN-Einrichtung)
lv_obj_t *msgIcon, *msgTitle, *msgBody;

uint32_t seenRev = 0, seenLogRev = 0, lastClock = 0, lastListRefresh = 0;
std::function<void(uint16_t, GuestAction, const String &)> actionCb;

void openTile(int id);
void openGuest(uint32_t key);
void openDeck(const String &page = "");
String dkWantPage;                  // PC-Deck: gewünschte/zuletzt benutzte Seite

String guestStateText(const GuestInfo &g) {
  if (g.busy.length()) {
    if (g.busy.startsWith("wird neu")) return "Neustart ...";
    if (g.busy.startsWith("startet")) return "startet ...";
    if (g.busy.startsWith("absichtlich")) return "aus";
    return "stoppt ...";
  }
  if (g.health == Health::Unknown && g.problem.length()) return "?";
  if (!g.running) return g.health == Health::Unknown ? "pausiert" : "aus";
  return g.health == Health::Warn ? "gestört" : "läuft";
}
void showProblems();
void rebuildList();
void rebuildProblems();

// ---------- Kopfzeile + Liste für Unterseiten ----------
lv_obj_t *makeSubHeader(lv_obj_t *scr, lv_obj_t **title, lv_obj_t **timeLbl) {
  lv_obj_t *h = box(scr);
  lv_obj_set_size(h, SCREEN_W, 38);

  lv_obj_t *back = box(h);
  lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(back, 96, 38);
  lv_obj_set_style_radius(back, 8, 0);
  lv_obj_set_style_bg_color(back, C_TILE_PR, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(back, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_t *bl = label(back, &font_de_14, C_ACCENT, ICON_CHEV_LEFT " Zurück");
  lv_obj_align(bl, LV_ALIGN_LEFT_MID, 8, 0);
  lv_obj_add_event_cb(back, [](lv_event_t *) {
    if (lv_scr_act() == scrList && listKind == T_GUEST_DETAIL) openTile(T_GUESTS);   // zurück zur Gäste-Liste
    else if (lv_scr_act() == scrList && listKind == T_CALENDAR && calFromSaver && g_settings.saverEnabled) ui::showSaver();
    else ui::showHome();
  }, LV_EVENT_CLICKED, nullptr);

  *title = label(h, &font_de_14, C_TEXT, "");
  lv_obj_align(*title, LV_ALIGN_CENTER, 12, 0);
  *timeLbl = label(h, &font_de_12, C_MUTED, "");
  lv_obj_align(*timeLbl, LV_ALIGN_RIGHT_MID, -10, 0);
  return h;
}

lv_obj_t *makeListBody(lv_obj_t *scr) {
  lv_obj_t *b = lv_obj_create(scr);
  lv_obj_remove_style_all(b);   // bleibt anklickbar, sonst kommen Wischgesten nicht an
  lv_obj_set_pos(b, 0, 38);
  lv_obj_set_size(b, SCREEN_W, SCREEN_H - 38);
  lv_obj_set_style_pad_hor(b, 8, 0);
  lv_obj_set_style_pad_bottom(b, 8, 0);
  lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(b, 6, 0);
  lv_obj_set_scroll_dir(b, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(b, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_set_style_bg_color(b, C_MUTED, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(b, LV_OPA_50, LV_PART_SCROLLBAR);
  lv_obj_set_style_width(b, 3, LV_PART_SCROLLBAR);
  return b;
}

// Zeile: Status | Titel + Untertitel | Wert rechts
lv_obj_t *addRow(lv_obj_t *list, Health h, const String &title, const String &sub, const String &right) {
  lv_obj_t *r = box(list);
  lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
  card(r, sevBg(h), isProblem(h) ? sevColor(h) : C_TILE, isProblem(h) ? 1 : 0, 8);
  lv_obj_set_style_pad_all(r, 7, 0);
  lv_obj_set_style_pad_left(r, 10, 0);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r, 10, 0);

  if (isProblem(h)) {
    label(r, &font_de_12, sevColor(h), h == Health::Error ? ICON_XMARK : ICON_WARN);
  } else if (h != Health::Unknown) {
    lv_obj_t *d = box(r);
    lv_obj_set_size(d, 8, 8);
    lv_obj_set_style_radius(d, 4, 0);
    lv_obj_set_style_bg_color(d, sevColor(h), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
  }

  lv_obj_t *col = box(r);
  lv_obj_set_width(col, 10);          // Breite kommt aus flex_grow
  lv_obj_set_flex_grow(col, 1);
  lv_obj_set_height(col, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(col, 1, 0);
  lv_obj_t *t = label(col, &font_de_14, C_TEXT, title.c_str());
  lv_obj_set_size(t, lv_pct(100), lv_font_get_line_height(&font_de_14));
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  if (sub.length()) {
    lv_obj_t *s = label(col, &font_de_12, isProblem(h) ? sevText(h) : C_MUTED, sub.c_str());
    lv_obj_set_size(s, lv_pct(100), lv_font_get_line_height(&font_de_12));
    lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
  }
  if (right.length()) label(r, &font_de_14, isProblem(h) ? sevText(h) : C_TEXT, right.c_str());
  return r;
}

void addBarRow(lv_obj_t *list, const char *name, int percent, const String &value) {
  lv_obj_t *r = box(list);
  lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
  card(r, C_TILE, C_TILE, 0, 8);
  lv_obj_set_style_pad_all(r, 8, 0);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(r, 5, 0);
  lv_obj_t *top = box(r);
  lv_obj_set_size(top, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_t *n = label(top, &font_de_12, C_MUTED, name);
  lv_obj_align(n, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t *v = label(top, &font_de_12, C_TEXT, value.c_str());
  lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_t *bar = lv_bar_create(r);
  lv_obj_remove_style_all(bar);
  lv_obj_set_size(bar, lv_pct(100), 6);
  lv_obj_set_style_bg_color(bar, C_BORDER, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(bar, 3, LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar, percent >= 90 ? C_WARN : C_ACCENT, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_radius(bar, 3, LV_PART_INDICATOR);
  lv_bar_set_range(bar, 0, 100);
  lv_bar_set_value(bar, constrain(percent, 0, 100), LV_ANIM_OFF);
}

// Latenz der letzten 60 min als Liniendiagramm, Ausfälle als rote Punkte
void addLatencyChart(lv_obj_t *list, const InternetInfo &n) {
  lv_obj_t *c = box(list);
  lv_obj_set_size(c, lv_pct(100), LV_SIZE_CONTENT);
  card(c, C_TILE, C_TILE, 0, 8);
  lv_obj_set_style_pad_all(c, 8, 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(c, 4, 0);

  int vmax = 0, vmin = 9999, cnt = 0; long sum = 0;
  for (auto v : n.history) if (v >= 0) { vmax = max<int>(vmax, v); vmin = min<int>(vmin, v); sum += v; cnt++; }
  lv_obj_t *top = box(c);
  lv_obj_set_size(top, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_t *t1 = label(top, &font_de_12, C_MUTED, "Latenz, letzte 60 min");
  lv_obj_align(t1, LV_ALIGN_LEFT_MID, 0, 0);
  String stats = cnt ? String("min ") + vmin + " · Ø " + (int)(sum / cnt) + " · max " + vmax + " ms" : String("noch keine Daten");
  lv_obj_t *t2 = label(top, &font_de_12, C_TEXT, stats.c_str());
  lv_obj_align(t2, LV_ALIGN_RIGHT_MID, 0, 0);

  int ymax = vmax < 40 ? 50 : vmax < 80 ? 100 : vmax < 180 ? 200 : ((vmax / 100) + 1) * 100;
  lv_obj_t *ch = lv_chart_create(c);
  lv_obj_set_size(ch, lv_pct(100), 70);
  lv_obj_set_style_bg_opa(ch, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ch, 0, 0);
  lv_obj_set_style_pad_all(ch, 2, 0);
  lv_obj_set_style_line_color(ch, C_BORDER, LV_PART_MAIN);
  lv_obj_set_style_line_width(ch, 2, LV_PART_ITEMS);
  lv_obj_set_style_size(ch, 2, LV_PART_INDICATOR);   // einzelne Ausfälle als Punkt sichtbar
  lv_obj_clear_flag(ch, LV_OBJ_FLAG_CLICKABLE);
  lv_chart_set_type(ch, LV_CHART_TYPE_LINE);
  lv_chart_set_div_line_count(ch, 3, 0);
  lv_chart_set_point_count(ch, n.history.size() ? n.history.size() : 1);
  lv_chart_set_range(ch, LV_CHART_AXIS_PRIMARY_Y, 0, ymax);
  lv_chart_series_t *ser = lv_chart_add_series(ch, C_ACCENT, LV_CHART_AXIS_PRIMARY_Y);
  lv_chart_series_t *lost = lv_chart_add_series(ch, C_ERR, LV_CHART_AXIS_PRIMARY_Y);
  for (size_t i = 0; i < n.history.size(); i++) {
    int16_t v = n.history[i];
    lv_chart_set_value_by_id(ch, ser, i, v >= 0 ? min<int>(v, ymax) : LV_CHART_POINT_NONE);
    lv_chart_set_value_by_id(ch, lost, i, v == -1 ? ymax / 20 : LV_CHART_POINT_NONE);
  }
  lv_chart_refresh(ch);

  String scale = String(ymax) + " ms";
  lv_obj_t *t3 = label(c, &font_de_12, C_MUTED, (String("Skala 0–") + scale + " · rot = Ausfall").c_str());
  (void)t3;
}

// ---------- Home Assistant ----------
void styleMsgbox(lv_obj_t *mb);
int pendingHaIdx = -1;

const char *haIcon(const HaEntity &e) {
  if (e.icon.length()) {   // in der Weboberfläche gewähltes Symbol
    const String &i = e.icon;
    if (i == "light") return ICON_BULB;
    if (i == "plug") return ICON_PLUG;
    if (i == "switch") return ICON_TOGGLE;
    if (i == "fan") return ICON_FAN;
    if (i == "heat") return ICON_FIRE;
    if (i == "thermo") return ICON_THERMO;
    if (i == "ac") return ICON_SNOW;
    if (i == "tv") return ICON_TV;
    if (i == "pc") return ICON_DESKTOP;
    if (i == "music") return ICON_MUSIC;
    if (i == "coffee") return ICON_MUG;
    if (i == "water") return ICON_DROPLET;
    if (i == "door") return ICON_DOOR;
    if (i == "garage") return ICON_GARAGE;
    if (i == "blinds") return ICON_BLINDS;
    if (i == "lock") return e.state == "locked" ? ICON_LOCK : ICON_UNLOCK;
    if (i == "scene") return ICON_MAGIC;
    if (i == "power") return ICON_POWER;
    if (i == "server") return ICON_SERVER;
  }
  const String &d = e.domain;
  if (d == "light") return ICON_BULB;
  if (d == "switch" || d == "input_boolean") return ICON_PLUG;
  if (d == "fan") return ICON_FAN;
  if (d == "scene") return ICON_MAGIC;
  if (d == "script" || d == "automation") return ICON_RUN;
  if (d == "button" || d == "input_button") return ICON_POINTER;
  if (d == "cover") return e.id.indexOf("garage") >= 0 || e.name.indexOf("Garage") >= 0 ? ICON_GARAGE : ICON_BLINDS;
  if (d == "lock") return e.state == "locked" ? ICON_LOCK : ICON_UNLOCK;
  if (d == "climate") return e.hvacAction == "heating" ? ICON_FIRE : e.hvacAction == "cooling" ? ICON_SNOW :
                             e.state == "fan_only" ? ICON_FAN : ICON_THERMO;
  return ICON_TOGGLE;
}

String fmtTemp(float v) {
  if (isnan(v)) return "–";
  float r = roundf(v * 10) / 10;
  String s = String(r, fabsf(r - roundf(r)) < 0.05f ? 0 : 1);
  s.replace('.', ',');
  return s + "°";
}

String climateModeName(const String &m) {
  if (m == "off") return "Aus";
  if (m == "heat") return "Heizen";
  if (m == "cool") return "Kühlen";
  if (m == "auto") return "Auto";
  if (m == "heat_cool") return "Auto";
  if (m == "dry") return "Trocknen";
  if (m == "fan_only") return "Lüften";
  return m;
}

String haStateText(const HaEntity &e) {
  const String &s = e.state;
  if (e.domain == "climate" && s != "unavailable" && s != "unknown") {
    if (s == "off") return "Aus · " + fmtTemp(e.curTemp);
    String t = fmtTemp(e.curTemp);
    if (!isnan(e.target)) t += " » " + fmtTemp(e.target);
    return t;
  }
  if (s == "unavailable" || s == "unknown") return e.domain == "scene" || e.domain == "script" || e.domain == "button" ? String("Starten") : String("nicht verfügbar");
  if (e.domain == "scene" || e.domain == "script" || e.domain == "button" || e.domain == "input_button") return "Starten";
  if (s == "on") return "An";
  if (s == "off") return "Aus";
  if (s == "open") return "Offen";
  if (s == "closed") return "Zu";
  if (s == "opening") return "Öffnet ...";
  if (s == "closing") return "Schließt ...";
  if (s == "locked") return "Abgeschlossen";
  if (s == "unlocked") return "Offen";
  return s;
}

bool haIsActive(const HaEntity &e) {
  if (e.domain == "climate") return e.hvacAction == "heating" || e.hvacAction == "cooling" || e.hvacAction == "drying" || e.hvacAction == "fan";
  return e.state == "on" || e.state == "open" || e.state == "opening" || e.state == "unlocked";
}

void haDo(int idx) {
  if (idx < 0 || idx >= (int)g_state.ha.entities.size()) return;
  const HaEntity &e = g_state.ha.entities[idx];
  ha::action(e.id, ha::defaultService(e.domain, e.state));
  worker::wake();
}

void haMsgboxEvent(lv_event_t *ev) {
  lv_obj_t *mb = lv_event_get_current_target(ev);
  const char *t = lv_msgbox_get_active_btn_text(mb);
  bool yes = t && strcmp(t, "Ja") == 0;
  lv_msgbox_close_async(mb);
  if (yes) haDo(pendingHaIdx);
}

// ---------- Thermostat-Bedienfeld ----------
struct {
  lv_obj_t *bg = nullptr, *target = nullptr, *info = nullptr, *icon = nullptr, *modes = nullptr;
  String id, shownModes, shownMode;
  float value = NAN;          // Soll-Temperatur, wie sie gerade angezeigt wird
  uint32_t touched = 0;       // letzte Änderung per +/−
  lv_timer_t *timer = nullptr;
} clim;

HaEntity *climEntity() {
  for (auto &e : g_state.ha.entities) if (e.id == clim.id) return &e;
  return nullptr;
}

void climSend(lv_timer_t *);
void climClose() {
  if (clim.timer) climSend(nullptr);   // nichts verlieren, wenn direkt geschlossen wird
  if (clim.bg) { lv_obj_del(clim.bg); clim.bg = nullptr; }
  clim.id = "";
}

void climSend(lv_timer_t *) {
  if (clim.timer) { lv_timer_del(clim.timer); clim.timer = nullptr; }
  HaEntity *e = climEntity();
  if (!e || isnan(clim.value)) return;
  ha::action(e->id, "climate.set_temperature", "\"temperature\":" + String(clim.value, 1));
  e->target = clim.value;
  worker::wake();
}

void climRefresh();

void climStep(lv_event_t *ev) {
  int dir = (int)(intptr_t)lv_event_get_user_data(ev);
  HaEntity *e = climEntity();
  if (!e) return;
  float st = e->step > 0.01f ? e->step : 0.5f;
  float v = isnan(clim.value) ? (isnan(e->target) ? 20 : e->target) : clim.value;
  v = roundf((v + dir * st) / st) * st;
  if (v < e->tmin) v = e->tmin;
  if (v > e->tmax) v = e->tmax;
  clim.value = v;
  clim.touched = millis();
  // erst senden, wenn kurz nicht mehr gedrückt wurde
  if (clim.timer) lv_timer_reset(clim.timer);
  else { clim.timer = lv_timer_create(climSend, 1200, nullptr); lv_timer_set_repeat_count(clim.timer, 1); }
  climRefresh();
}

void climMode(lv_event_t *ev) {
  lv_obj_t *b = lv_event_get_current_target(ev);
  const char *mode = (const char *)lv_obj_get_user_data(b);
  HaEntity *e = climEntity();
  if (!e || !mode) return;
  if (clim.timer) climSend(nullptr);   // offene Temperatur-Änderung zuerst schicken
  ha::action(e->id, "climate.set_hvac_mode", String("\"hvac_mode\":\"") + mode + "\"");
  e->state = mode;
  if (e->state == "off") e->hvacAction = "off";
  worker::wake();
  g_state.revision++;
}

void climBgClicked(lv_event_t *ev) {
  if (lv_event_get_target(ev) == clim.bg) climClose();   // Tippen neben das Feld schließt
}

lv_obj_t *roundBtn(lv_obj_t *parent, const char *icon, lv_event_cb_t cb, int dir) {
  lv_obj_t *b = box(parent);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(b, 58, 58);
  card(b, C_TILE, C_BORDER, 1, LV_RADIUS_CIRCLE);
  lv_obj_set_style_bg_color(b, C_TILE_PR, LV_STATE_PRESSED);
  lv_obj_set_style_border_color(b, C_ACCENT, LV_STATE_PRESSED);
  lv_obj_set_ext_click_area(b, 8);
  lv_obj_t *l = label(b, &font_de_22, C_TEXT, icon);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)dir);
  return b;
}

void climRefresh() {
  if (!clim.bg) return;
  HaEntity *e = climEntity();
  if (!e) { climClose(); return; }
  // eigene Eingabe hat Vorrang, bis HA sie bestätigt hat (bzw. 6 s nach dem letzten Tippen)
  bool own = clim.timer || (clim.touched && millis() - clim.touched < 6000);
  if (!own) clim.value = e->target;
  bool off = e->state == "off";
  bool unav = e->state == "unavailable" || e->state == "unknown";
  lv_label_set_text(clim.target, fmtTemp(clim.value).c_str());
  lv_obj_set_style_text_color(clim.target, off || unav ? C_MUTED : C_TEXT, 0);
  String info = "Ist " + fmtTemp(e->curTemp);
  if (unav) info = "nicht verfügbar";
  else if (e->hvacAction == "heating") info += " · heizt";
  else if (e->hvacAction == "cooling") info += " · kühlt";
  else if (e->hvacAction == "drying") info += " · trocknet";
  else if (e->hvacAction == "fan") info += " · lüftet";
  else if (off) info += " · aus";
  else if (e->hvacAction == "idle") info += " · Soll erreicht";
  if (e->pending || clim.timer) info += " ...";
  lv_label_set_text(clim.info, info.c_str());
  lv_label_set_text(clim.icon, haIcon(*e));
  lv_obj_set_style_text_color(clim.icon, e->hvacAction == "heating" ? C_WARN : haIsActive(*e) ? C_ACCENT : C_MUTED, 0);

  // Modus-Knöpfe (max. 4, in sinnvoller Reihenfolge)
  if (clim.shownModes != e->modes || clim.shownMode != e->state) {
    clim.shownModes = e->modes;
    clim.shownMode = e->state;
    lv_obj_clean(clim.modes);
    static const char *order[] = {"off", "heat", "cool", "auto", "heat_cool", "dry", "fan_only"};
    int n = 0;
    String seen = ",";
    for (const char *m : order) {
      if (n >= 4) break;
      String name = climateModeName(m);
      if (("," + e->modes + ",").indexOf(String(",") + m + ",") < 0 || seen.indexOf("," + name + ",") >= 0) continue;
      seen += name + ",";
      bool cur = e->state == m;
      lv_obj_t *b = box(clim.modes);
      lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_height(b, 34);
      lv_obj_set_flex_grow(b, 1);
      card(b, cur ? lv_color_hex(0x0d2a33) : C_TILE, cur ? C_ACCENT : C_BORDER, 1, 8);
      lv_obj_set_style_bg_color(b, C_TILE_PR, LV_STATE_PRESSED);
      lv_obj_set_user_data(b, (void *)m);
      lv_obj_add_event_cb(b, climMode, LV_EVENT_CLICKED, nullptr);
      lv_obj_t *l = label(b, &font_de_12, cur ? C_ACCENT : C_TEXT, name.c_str());
      lv_obj_center(l);
      n++;
    }
  }
}

void openClimate(const String &id) {
  climClose();
  clim.id = id;
  clim.value = NAN;
  clim.touched = 0;
  clim.shownModes = clim.shownMode = "~";
  HaEntity *e = climEntity();
  if (!e) return;
  clim.bg = box(lv_layer_top());
  lv_obj_set_size(clim.bg, SCREEN_W, SCREEN_H);
  lv_obj_set_style_bg_color(clim.bg, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(clim.bg, LV_OPA_60, 0);
  lv_obj_add_flag(clim.bg, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(clim.bg, climBgClicked, LV_EVENT_CLICKED, nullptr);

  lv_obj_t *p = box(clim.bg);
  lv_obj_set_size(p, 304, 224);
  lv_obj_center(p);
  card(p, C_BG, C_BORDER, 1, 12);
  lv_obj_set_style_pad_all(p, 10, 0);
  lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);   // Tippen ins Feld schließt nicht

  clim.icon = label(p, &font_de_18, C_MUTED, ICON_THERMO);
  lv_obj_set_pos(clim.icon, 0, 2);
  lv_obj_t *nm = label(p, &font_de_18, C_TEXT, e->name.c_str());
  lv_obj_set_pos(nm, 28, 2);
  lv_obj_set_width(nm, 210);
  lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
  lv_obj_t *x = box(p);
  lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(x, 36, 30);
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 4, -4);
  lv_obj_set_ext_click_area(x, 8);
  lv_obj_t *xl = label(x, &font_de_18, C_MUTED, ICON_XMARK);
  lv_obj_center(xl);
  lv_obj_add_event_cb(x, [](lv_event_t *) { climClose(); }, LV_EVENT_CLICKED, nullptr);

  roundBtn(p, ICON_MINUS, climStep, -1);
  lv_obj_align(lv_obj_get_child(p, -1), LV_ALIGN_LEFT_MID, 2, -12);
  roundBtn(p, ICON_PLUS, climStep, 1);
  lv_obj_align(lv_obj_get_child(p, -1), LV_ALIGN_RIGHT_MID, -2, -12);
  clim.target = label(p, &font_clock_60, C_TEXT, "");
  lv_obj_align(clim.target, LV_ALIGN_CENTER, 0, -20);
  clim.info = label(p, &font_de_12, C_MUTED, "");
  lv_obj_set_width(clim.info, 160);
  lv_obj_set_style_text_align(clim.info, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(clim.info, LV_ALIGN_CENTER, 0, 22);

  clim.modes = box(p);
  lv_obj_set_size(clim.modes, lv_pct(100), 34);
  lv_obj_align(clim.modes, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_flex_flow(clim.modes, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(clim.modes, 6, 0);
  climRefresh();
}

void haTileClicked(lv_event_t *ev) {
  int idx = (int)(uintptr_t)lv_event_get_user_data(ev);
  if (idx < 0 || idx >= (int)g_state.ha.entities.size()) return;
  const HaEntity &e = g_state.ha.entities[idx];
  if (e.domain == "climate") { openClimate(e.id); return; }
  if (ha::needsConfirm(e.domain)) {
    pendingHaIdx = idx;
    String svc = ha::defaultService(e.domain, e.state);
    String what = svc.endsWith("open_cover") ? " öffnen?" : svc.endsWith("close_cover") ? " schließen?" :
                  svc.endsWith(".unlock") ? " aufschließen?" : svc.endsWith(".lock") ? " abschließen?" : " schalten?";
    static const char *btns[] = {"Abbrechen", "Ja", ""};
    lv_obj_t *mb = lv_msgbox_create(nullptr, "Sicherheitsabfrage", (e.name + what).c_str(), btns, false);
    styleMsgbox(mb);
    lv_obj_add_event_cb(mb, haMsgboxEvent, LV_EVENT_VALUE_CHANGED, nullptr);
    return;
  }
  haDo(idx);
}

void buildHaGrid(lv_obj_t *list, const HaInfo &h) {
  lv_obj_t *grid = box(list);
  lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_row(grid, 6, 0);
  lv_obj_set_style_pad_column(grid, 6, 0);
  for (size_t i = 0; i < h.entities.size(); i++) {
    const HaEntity &e = h.entities[i];
    bool active = haIsActive(e);
    bool unavail = e.state == "unavailable" && !(e.domain == "scene" || e.domain == "script");
    lv_obj_t *t = box(grid);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(t, 149, 54);
    card(t, active ? lv_color_hex(0x0d2a33) : C_TILE, active ? C_ACCENT : C_BORDER, 1, 10);
    lv_obj_set_style_bg_color(t, C_TILE_PR, LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(t, 8, 0);
    lv_obj_add_event_cb(t, haTileClicked, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    lv_obj_set_style_pad_all(t, 6, 0);
    lv_obj_t *ic = label(t, &font_de_18, unavail ? C_MUTED : e.hvacAction == "heating" ? C_WARN : active ? C_ACCENT : C_MUTED, haIcon(e));
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 2, 0);
    lv_obj_t *nm = label(t, &font_de_14, unavail ? C_MUTED : C_TEXT, e.name.c_str());
    lv_obj_set_pos(nm, 30, 2);
    lv_obj_set_size(nm, 105, lv_font_get_line_height(&font_de_14));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    String stt = haStateText(e) + (e.pending ? " ..." : "");
    lv_obj_t *st = label(t, &font_de_12, active ? C_ACCENT : C_MUTED, stt.c_str());
    lv_obj_set_pos(st, 30, 22);
    lv_obj_set_size(st, 105, lv_font_get_line_height(&font_de_12));
    lv_label_set_long_mode(st, LV_LABEL_LONG_DOT);
  }
}

lv_obj_t *addButton(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *ud = nullptr) {
  lv_obj_t *b = box(parent);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(b, LV_SIZE_CONTENT, 40);
  lv_obj_set_style_pad_hor(b, 12, 0);
  lv_obj_set_style_radius(b, 8, 0);
  if (primary) {
    lv_obj_set_style_bg_color(b, C_ACCENT, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  } else {
    lv_obj_set_style_border_color(b, C_ACCENT, 0);
    lv_obj_set_style_border_width(b, 1, 0);
  }
  lv_obj_set_style_bg_color(b, C_TILE_PR, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_t *l = label(b, &font_de_14, primary ? C_BG : C_ACCENT, text);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
  return b;
}

// ---------- Bestätigungsdialog für Aktionen ----------
uint16_t pendingVmid = 0;
GuestAction pendingAction = GuestAction::None;
String pendingName;
bool pendingIsReboot = false;   // true = Gerät neu starten (System-Seite)
bool pendingNetReset = false;   // true = feste IP löschen + Neustart

void styleMsgbox(lv_obj_t *mb) {
  lv_obj_set_width(mb, 270);
  lv_obj_center(mb);
  lv_obj_set_style_bg_color(mb, C_TILE, 0);
  lv_obj_set_style_border_color(mb, C_ACCENT, 0);
  lv_obj_set_style_border_width(mb, 1, 0);
  lv_obj_set_style_text_color(mb, C_TEXT, 0);
  lv_obj_set_style_text_font(mb, &font_de_14, 0);
  lv_obj_t *btns = lv_msgbox_get_btns(mb);
  lv_obj_set_size(btns, lv_pct(100), 44);
  lv_obj_set_style_bg_color(btns, C_TILE_PR, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(btns, C_ACCENT, LV_PART_ITEMS | LV_STATE_PRESSED);
  lv_obj_set_style_text_font(btns, &font_de_14, 0);
}

void msgboxEvent(lv_event_t *e) {
  lv_obj_t *mb = lv_event_get_current_target(e);
  const char *t = lv_msgbox_get_active_btn_text(mb);
  bool yes = t && strcmp(t, "Ja") == 0;
  lv_msgbox_close_async(mb);
  if (!yes) return;
  if (pendingNetReset) {
    g_settings.staticIp = "";
    settings::save();
    ui::toast("Feste IP entfernt, Neustart ...");
    lv_refr_now(nullptr);
    delay(800);
    ESP.restart();
  }
  if (pendingIsReboot) {
    ui::toast("Neustart ...");
    lv_refr_now(nullptr);
    delay(300);
    ESP.restart();
  }
  if (actionCb) actionCb(pendingVmid, pendingAction, pendingName);
}

void confirm(const char *title, const String &text) {
  static const char *btns[] = {"Abbrechen", "Ja", ""};
  lv_obj_t *mb = lv_msgbox_create(nullptr, title, text.c_str(), btns, false);
  styleMsgbox(mb);
  lv_obj_add_event_cb(mb, msgboxEvent, LV_EVENT_VALUE_CHANGED, nullptr);
}

void actionClicked(lv_event_t *e) {
  uint32_t ud = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
  pendingVmid = ud >> 8;
  pendingAction = (GuestAction)(ud & 0xff);
 pendingIsReboot = false;
  pendingNetReset = false;
  pendingName = "VM " + String(pendingVmid);
  for (auto &g : g_state.guests) if (g.vmid == pendingVmid) pendingName = g.name;
  static const char *titles[] = {"", "Starten", "Neustart", "Herunterfahren", "Hart stoppen"};
  String q = pendingName + " (" + String(pendingVmid) + ") jetzt " + guestact::verb(pendingAction) + "?";
  if (pendingAction == GuestAction::Stop) q += "\nWie Stecker ziehen – nur wenn Herunterfahren nicht klappt.";
  confirm(titles[(int)pendingAction], q);
}

// ---------- Startseite ----------
void makeTile(lv_obj_t *grid, int id, const char *icon, const char *name, bool showDot) {
  Tile &t = tiles[id];
  t.showDot = showDot;
  t.obj = box(grid);
  lv_obj_add_flag(t.obj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(t.obj, 97, 94);
  card(t.obj, C_TILE, C_BORDER, 1, 10);
  lv_obj_set_style_bg_color(t.obj, C_TILE_PR, LV_STATE_PRESSED);
  lv_obj_set_style_pad_all(t.obj, 8, 0);
  lv_obj_add_event_cb(t.obj, [](lv_event_t *e) {
    int id = (int)(uintptr_t)lv_event_get_user_data(e);
    if (id == T_CALTILE) { calFromSaver = false; id = T_CALENDAR; }
    openTile(id);
  }, LV_EVENT_CLICKED, (void *)(uintptr_t)id);

  t.icon = label(t.obj, &font_de_18, C_ACCENT, icon);
  lv_obj_set_pos(t.icon, 0, 0);
  t.dot = box(t.obj);
  lv_obj_set_size(t.dot, 8, 8);
  lv_obj_set_style_radius(t.dot, 4, 0);
  lv_obj_set_style_bg_color(t.dot, C_OK, 0);
  lv_obj_set_style_bg_opa(t.dot, LV_OPA_COVER, 0);
  lv_obj_align(t.dot, LV_ALIGN_TOP_RIGHT, 0, 5);
  if (!showDot) lv_obj_add_flag(t.dot, LV_OBJ_FLAG_HIDDEN);
  t.state = label(t.obj, &font_de_14, C_ERR, "");
  lv_obj_align(t.state, LV_ALIGN_TOP_RIGHT, 0, 1);
  lv_obj_add_flag(t.state, LV_OBJ_FLAG_HIDDEN);
  t.name = label(t.obj, &font_de_14, C_TEXT, name);
  lv_obj_set_pos(t.name, 0, 23);
  lv_obj_set_size(t.name, 81, lv_font_get_line_height(&font_de_14));
  lv_label_set_long_mode(t.name, LV_LABEL_LONG_DOT);
  t.main = label(t.obj, &font_de_18, C_TEXT, "–");
  lv_obj_set_pos(t.main, 0, 41);
  t.unit = label(t.obj, &font_de_12, C_MUTED, "");
  lv_obj_align_to(t.unit, t.main, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -2);
  t.sub = label(t.obj, &font_de_12, C_MUTED, "");
  lv_obj_set_pos(t.sub, 0, 62);
  lv_obj_set_width(t.sub, 81);
  lv_label_set_long_mode(t.sub, LV_LABEL_LONG_DOT);
}

void setTile(int id, Health h, const String &main, const String &sub, const char *unit = "") {
  Tile &t = tiles[id];
  if (!t.obj) return;   // Kachel ist auf keiner Seite
  lv_label_set_text(t.unit, unit);
  bool p = isProblem(h);
  card(t.obj, p ? sevBg(h) : C_TILE, p ? sevColor(h) : C_BORDER, p ? 2 : 1, 10);
  if (p) {
    lv_obj_add_flag(t.dot, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(t.state, h == Health::Error ? ICON_XMARK : ICON_WARN);
    lv_obj_set_style_text_color(t.state, sevColor(h), 0);
    lv_obj_clear_flag(t.state, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(t.state, LV_OBJ_FLAG_HIDDEN);
    if (t.showDot) {
      lv_obj_clear_flag(t.dot, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_style_bg_color(t.dot, h == Health::Ok ? C_OK : C_MUTED, 0);
    }
  }
  lv_label_set_text(t.main, main.c_str());
  lv_obj_set_style_text_color(t.main, p ? sevText(h) : C_TEXT, 0);
  lv_label_set_text(t.sub, sub.c_str());
  lv_obj_set_style_text_color(t.sub, p ? sevText(h) : C_MUTED, 0);
  lv_obj_align_to(t.unit, t.main, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -3);
}

void updateHome();
void updatePageDots() {
  if (!homeTv || !pageDots) return;
  lv_obj_t *act = lv_tileview_get_tile_act(homeTv);
  uint32_t n = lv_obj_get_child_cnt(homeTv);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(pageDots); i++) {
    bool cur = i < n && lv_obj_get_child(homeTv, i) == act;
    lv_obj_t *d = lv_obj_get_child(pageDots, i);
    lv_obj_set_style_bg_color(d, cur ? C_ACCENT : C_BORDER, 0);
    lv_obj_set_width(d, cur ? 14 : 5);
  }
}

// Kachel-Seiten nach Konfiguration (home.pages) aufbauen; nur wenn sich etwas geändert hat
void rebuildHomePages() {
  String sig = g_settings.bambuName + "|" + g_settings.deckPcName + "|";
  for (auto &p : g_settings.homePages) { for (auto &k : p) sig += k + ","; sig += ";"; }
  if (homeTv && sig == homeSig) return;
  homeSig = sig;
  int keepPage = 0;
  if (homeTv) {
    lv_obj_t *act = lv_tileview_get_tile_act(homeTv);
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(homeTv); i++) if (lv_obj_get_child(homeTv, i) == act) keepPage = i;
    lv_obj_del(homeTv);
  }
  for (auto &tl : tiles) tl = Tile{};

  homeTv = lv_tileview_create(scrHome);
  lv_obj_set_pos(homeTv, 0, 34);
  lv_obj_set_size(homeTv, SCREEN_W, SCREEN_H - 34);
  lv_obj_set_style_bg_opa(homeTv, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(homeTv, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(homeTv, [](lv_event_t *) { updatePageDots(); }, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_move_background(homeTv);

  int n = g_settings.homePages.size();
  lv_obj_clean(pageDots);
  for (int i = 0; i < n; i++) {
    lv_dir_t dir = (lv_dir_t)((i > 0 ? LV_DIR_LEFT : 0) | (i < n - 1 ? LV_DIR_RIGHT : 0));
    lv_obj_t *pg = lv_tileview_add_tile(homeTv, i, 0, dir);
    lv_obj_set_style_pad_hor(pg, 8, 0);
    lv_obj_set_style_pad_bottom(pg, 8, 0);
    lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(pg, 6, 0);
    lv_obj_set_style_pad_column(pg, 6, 0);
    lv_obj_set_scrollbar_mode(pg, LV_SCROLLBAR_MODE_OFF);
    for (auto &k : g_settings.homePages[i])
      for (int id = 0; id < T_COUNT; id++)
        if (k == tileDefs[id].key && !tiles[id].obj)
          makeTile(pg, id, tileDefs[id].icon, id == T_BAMBU ? g_settings.bambuName.c_str() : id == T_PC && g_settings.deckPcName.length() ? g_settings.deckPcName.c_str() : tileDefs[id].name, tileDefs[id].dot);
    if (n > 1) {
      lv_obj_t *d = box(pageDots);
      lv_obj_set_size(d, 5, 5);
      lv_obj_set_style_radius(d, 3, 0);
      lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    }
  }
  if (keepPage >= n) keepPage = 0;
  lv_obj_set_tile_id(homeTv, keepPage, 0, LV_ANIM_OFF);
  updatePageDots();
}

void buildHome() {
  scrHome = newScreen();
  lblTime = label(scrHome, &font_de_18, C_TEXT, "--:--");
  lv_obj_set_pos(lblTime, 10, 7);
  lblDate = label(scrHome, &font_de_12, C_MUTED, "");
  lblDemo = label(scrHome, &font_de_12, C_WARN, "DEMO");
  lv_obj_add_flag(lblDemo, LV_OBJ_FLAG_HIDDEN);

  pill = box(scrHome);
  lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(pill, LV_SIZE_CONTENT, 26);
  lv_obj_set_style_pad_hor(pill, 10, 0);
  lv_obj_set_style_radius(pill, 13, 0);
  lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
  lv_obj_set_ext_click_area(pill, 8);
  lv_obj_align(pill, LV_ALIGN_TOP_RIGHT, -8, 4);
  pillLbl = label(pill, &font_de_12, C_OK, "");
  lv_obj_center(pillLbl);
  lv_obj_add_event_cb(pill, [](lv_event_t *) { showProblems(); }, LV_EVENT_CLICKED, nullptr);

  // Sperr-Knopf oben in der Mitte: sofort zum Bildschirmschoner
  lv_obj_t *lock = box(scrHome);
  lv_obj_add_flag(lock, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(lock, 40, 26);
  lv_obj_align(lock, LV_ALIGN_TOP_MID, 18, 4);
  lv_obj_set_style_radius(lock, 13, 0);
  lv_obj_set_style_bg_color(lock, C_TILE, 0);
  lv_obj_set_style_bg_opa(lock, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(lock, C_TILE_PR, LV_STATE_PRESSED);
  lv_obj_set_style_border_color(lock, C_BORDER, 0);
  lv_obj_set_style_border_width(lock, 1, 0);
  lv_obj_set_ext_click_area(lock, 6);
  lv_obj_t *ll = label(lock, &font_de_14, C_MUTED, ICON_LOCK);
  lv_obj_center(ll);
  lv_obj_add_event_cb(lock, [](lv_event_t *) { ui::showSaver(); }, LV_EVENT_CLICKED, nullptr);

  pageDots = box(scrHome);
  lv_obj_set_size(pageDots, SCREEN_W, 6);
  lv_obj_set_pos(pageDots, 0, SCREEN_H - 7);
  lv_obj_set_flex_flow(pageDots, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(pageDots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(pageDots, 6, 0);
  lv_obj_clear_flag(pageDots, LV_OBJ_FLAG_CLICKABLE);
  rebuildHomePages();
}

void updateSaverClock();
void updateClock() {
  updateSaverClock();
  String t = fmtNow("%H:%M");
  lv_label_set_text(lblTime, t.c_str());
  lv_label_set_text(lblDate, dateDe().c_str());
  lv_obj_align_to(lblDate, lblTime, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -2);
  lv_obj_align_to(lblDemo, lblDate, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, 0);
  if (scrList) lv_label_set_text(listTime, t.c_str());
  if (scrProblems) lv_label_set_text(probTime, t.c_str());
}

void updateSaver();
void updateHome() {
  updateSaver();
  const AppState &s = g_state;
  if (s.demo) lv_obj_clear_flag(lblDemo, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(lblDemo, LV_OBJ_FLAG_HIDDEN);

  // Status-Anzeige oben rechts
  size_t n = s.problems.size();
  Health ov = s.overall();
  bool haveData = !s.nodes.empty() || s.demo || !s.problems.empty();
  if (!haveData) {
    lv_obj_set_style_bg_color(pill, C_TILE, 0);
    lv_obj_set_style_border_width(pill, 0, 0);
    lv_obj_set_style_text_color(pillLbl, C_MUTED, 0);
    lv_label_set_text(pillLbl, "Warte auf Daten");
  } else if (n == 0) {
    lv_obj_set_style_bg_color(pill, C_OK_BG, 0);
    lv_obj_set_style_border_width(pill, 0, 0);
    lv_obj_set_style_text_color(pillLbl, C_OK, 0);
    lv_label_set_text(pillLbl, ICON_CHECK " Alles OK");
  } else {
    lv_obj_set_style_bg_color(pill, ov == Health::Error ? C_ERR_PILL : C_WARN_PILL, 0);
    lv_obj_set_style_border_color(pill, sevColor(ov), 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_text_color(pillLbl, sevText(ov), 0);
    String txt = String(ICON_WARN " ") + n + (n == 1 ? " Problem " : " Probleme ") + ICON_CHEV_RIGHT;
    lv_label_set_text(pillLbl, txt.c_str());
  }

  // Proxmox
  if (s.nodes.empty()) {
    setTile(T_PVE, Health::Unknown, "–", "keine Daten");
  } else {
    float cpu = 0; uint64_t mu = 0, mt = 0; int off = 0;
    for (auto &nd : s.nodes) { cpu += nd.cpu; mu += nd.memUsed; mt += nd.memTotal; if (!nd.online) off++; }
    cpu /= s.nodes.size();
    String sub = s.nodes.size() > 1 ? String(s.nodes.size()) + " Nodes · RAM " : String("RAM ");
    if (off == (int)s.nodes.size()) setTile(T_PVE, Health::Error, "offline", "getrennt");
    else setTile(T_PVE, off ? Health::Error : Health::Ok, String((int)(cpu * 100 + 0.5f)) + " %",
                 off ? String(off) + " Node offline" : sub + pct(mu, mt) + " %", "CPU");
  }

  // Gäste
  {
    int ok = 0, warn = 0, err = 0, running = 0, unknown = 0;
    Health h = s.guests.empty() ? Health::Unknown : Health::Ok;
    for (auto &g : s.guests) {
      if (g.health == Health::Error) err++; else if (g.health == Health::Warn) warn++; else ok++;
      if (g.running) running++;
      if (g.health == Health::Unknown && g.problem.length()) unknown++;
      if (g.health != Health::Unknown) h = worse(h, g.health);
    }
    int extraBad = 0;   // Dienste ohne eigenen Gast (z. B. externer Check)
    for (auto &x : s.services) if (!x.vmid && (x.health == Health::Warn || x.health == Health::Error)) { extraBad++; h = worse(h, x.health); }
    warn += extraBad;
    int paused = (int)s.guests.size() - running - err;
    String sub = err ? String(err) + " aus" : warn ? String(warn) + " gestört"
               : paused > 0 ? String(paused) + " pausiert" : String("aktiv");
    if (s.guests.empty()) setTile(T_GUESTS, Health::Unknown, "–", "keine Daten");
    else if (unknown == (int)s.guests.size()) setTile(T_GUESTS, Health::Unknown, "?", "unbekannt");
    else setTile(T_GUESTS, h, String(running) + "/" + s.guests.size(), sub);
  }

  // Home Assistant
  {
    const HaInfo &h = s.ha;
    if (!h.configured) setTile(T_SERVICES, Health::Unknown, "–", "einrichten");
    else if (!h.ok && h.error.length()) setTile(T_SERVICES, Health::Warn, "offline", "nicht erreichbar");
    else {
      int on = 0, toggles = 0;
      for (auto &e : h.entities) {
        bool sw = e.domain == "light" || e.domain == "switch" || e.domain == "fan" || e.domain == "input_boolean";
        if (sw) { toggles++; if (e.state == "on") on++; }
      }
      if (toggles) setTile(T_SERVICES, Health::Unknown, String(on) + " an", String("von ") + toggles);
      else setTile(T_SERVICES, Health::Unknown, String(h.entities.size()), "Steuerungen");
    }
  }

  // Internet
  if (!g_settings.netEnabled) setTile(T_NET, Health::Unknown, "aus", "deaktiviert");
  else if (s.net.health == Health::Unknown) setTile(T_NET, Health::Unknown, "–", s.demo ? "keine Daten" : "wird gemessen");
  else if (!s.net.online) setTile(T_NET, Health::Error, "offline", "getrennt");
  else setTile(T_NET, s.net.health, String((int)(s.net.latencyMs + 0.5f)) + " ms",
               s.net.fritzOk ? String(ICON_ARROW_DOWN " ") + fmtMbit(s.net.downMbit) + " Mbit/s"
                             : String("Verlust ") + (int)(s.net.lossPct + 0.5f) + " %");

  // Ereignisse
  uint16_t today = eventlog::countToday();
  setTile(T_EVENTS, Health::Unknown, String(today), "heute");

  // 3D-Drucker
  {
    const BambuInfo &b = s.bambu;
    if (!b.configured) setTile(T_BAMBU, Health::Unknown, "–", "einrichten");
    else if (!b.ok) setTile(T_BAMBU, Health::Unknown, "aus", b.error.length() ? b.error : String("keine Daten"));
    else {
      bool hint = b.printError || b.hms;
      String left = b.remainingMin >= 60 ? String(b.remainingMin / 60) + ":" + (b.remainingMin % 60 < 10 ? "0" : "") + String(b.remainingMin % 60) + " h"
                                         : String(b.remainingMin) + " min";
      if (b.state == "RUNNING") setTile(T_BAMBU, hint ? Health::Warn : Health::Ok, String(b.progress), hint ? String("Hinweis am Drucker") : "noch " + left, "%");
      else if (b.state == "PREPARE") setTile(T_BAMBU, Health::Ok, "...", "Vorbereitung");
      else if (b.state == "PAUSE") setTile(T_BAMBU, Health::Warn, String(b.progress), "pausiert", "%");
      else if (b.state == "FINISH") setTile(T_BAMBU, Health::Ok, "Fertig", b.file.length() ? b.file : String("Druck fertig"));
      else if (b.state == "FAILED") setTile(T_BAMBU, Health::Warn, "Abbruch", b.file.length() ? b.file : String("Druck abgebrochen"));
      else setTile(T_BAMBU, hint ? Health::Warn : Health::Unknown, "Bereit", hint ? String("Hinweis am Drucker") : "Düse " + fmtTemp(b.nozzle));
    }
  }

  // Termine
  if (g_settings.calendarUrls.empty()) setTile(T_CALTILE, Health::Unknown, "–", "einrichten");
  else {
    const CalEvent *next = nullptr;
    time_t now = time(nullptr);
    for (auto &e : s.calendar.events) if ((time_t)e.end > now) { next = &e; break; }
    if (!next) setTile(T_CALTILE, Health::Unknown, "–", "keine Termine");
    else {
      String d = dayWord(next->start);
      String main = d == "Heute" ? (next->allDay ? String("Heute") : hhmmOf(next->start)) : d.substring(0, d.indexOf(' ') > 0 ? d.indexOf(' ') : d.length());
      setTile(T_CALTILE, Health::Unknown, main, next->title);
    }
  }

  // Wetter
  if (!s.weather.ok) setTile(T_WEATHER, Health::Unknown, "–", s.weather.error.length() ? s.weather.error : String("wird geladen"));
  else setTile(T_WEATHER, Health::Unknown, fmtTemp(s.weather.temp), s.weather.text);

  // PC-Deck
  {
    deck::Status d = deck::status();
    if (!g_settings.deckEnabled) setTile(T_PC, Health::Unknown, "aus", "deaktiviert");
    else if (!g_settings.deckKey.length()) setTile(T_PC, Health::Unknown, "–", "einrichten");
    else if (d.connected) {
      String sub = "verbunden";
      auto &pg = deck::pages();
      for (auto &p : pg) if (p.id == dkWantPage) sub = p.title;
      setTile(T_PC, Health::Ok, "an", sub);
    } else setTile(T_PC, Health::Unknown, "aus", g_settings.deckPcMac.length() == 17 ? String("antippen zum Wecken") : String("nicht verbunden"));
  }

  // System
  if (net::connected()) setTile(T_SYSTEM, Health::Unknown, String(net::rssi()) + " dBm", "WLAN");
  else setTile(T_SYSTEM, Health::Warn, "offline", "WLAN getrennt");
}

// ---------- Listen-Seiten ----------
void sysCalibrate(lv_event_t *) { ui::startCalibration(); }
void calRefresh(lv_event_t *) {
  calendar::refresh();
  worker::wake();
  ui::toast("Kalender wird aktualisiert ...");
}
void sysNetReset(lv_event_t *) {
  pendingIsReboot = false;
  pendingNetReset = true;
  confirm("Netzwerk", "Feste IP entfernen und wieder automatisch (DHCP) eine IP holen?");
}
void sysReboot(lv_event_t *) {
  pendingNetReset = false;
  pendingIsReboot = true;
  confirm("Neustart", "Display jetzt neu starten?");
}

void buildListContent(int kind) {
  const AppState &s = g_state;
  lv_obj_t *L = listBody;
  switch (kind) {
    case T_PVE:
      lv_label_set_text(listTitle, "Proxmox");
      if (s.nodes.empty()) addRow(L, Health::Unknown, "Keine Daten", "Server nicht erreichbar oder noch keine Antwort", "");
      for (auto &n : s.nodes) {
        addRow(L, n.online ? Health::Ok : Health::Error, n.name,
               "Proxmox " + n.version + " · up " + fmtUptime(n.uptimeS), n.online ? "online" : "offline");
        addBarRow(L, "CPU", (int)(n.cpu * 100 + 0.5f), String((int)(n.cpu * 100 + 0.5f)) + " %");
        addBarRow(L, "RAM", pct(n.memUsed, n.memTotal), fmtGB(n.memUsed) + " / " + fmtGB(n.memTotal) + " GB");
        addBarRow(L, "Speicher (root)", pct(n.diskUsed, n.diskTotal), fmtGB(n.diskUsed) + " / " + fmtGB(n.diskTotal) + " GB");
      }
      {   // Server-Start per Wake-on-LAN
        wol::Status ws = wol::status();
        if (ws.mac.length() || g_settings.wolEnabled) {
          String st = ws.reachable == 1 ? String("Server an") : ws.reachable == 0 ? String("Server aus / nicht erreichbar") : String("wird geprüft");
          String sub = (g_settings.wolEnabled ? "automatisch nach " + String(g_settings.wolAfterMin) + " min" : String("nur von Hand")) +
                       (ws.lastSentEpoch ? " · zuletzt gesendet " + fmtEpoch(ws.lastSentEpoch, "%H:%M") : String(""));
          addRow(L, ws.reachable == 0 ? Health::Error : ws.reachable == 1 ? Health::Ok : Health::Unknown, "Wake-on-LAN · " + st, sub, "");
          if (ws.mac.length() && ws.reachable != 1) {
            lv_obj_t *r = box(L);
            lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
            addButton(r, ICON_POWER " Server aufwecken", true, [](lv_event_t *) {
              static const char *btns[] = {"Abbrechen", "Ja", ""};
              lv_obj_t *mb = lv_msgbox_create(nullptr, "Wake-on-LAN", "Weck-Signal an den Server senden?", btns, false);
              styleMsgbox(mb);
              lv_obj_add_event_cb(mb, [](lv_event_t *e) {
                lv_obj_t *m = lv_event_get_current_target(e);
                const char *t = lv_msgbox_get_active_btn_text(m);
                bool yes = t && strcmp(t, "Ja") == 0;
                lv_msgbox_close_async(m);
                if (yes) ui::toast(wol::wakeNow() ? "Weck-Signal gesendet – Start dauert 1–3 min" : "Senden fehlgeschlagen");
              }, LV_EVENT_VALUE_CHANGED, nullptr);
            });
          }
        }
      }
      break;

    case T_GUESTS:
      lv_label_set_text(listTitle, "Gäste");
      if (s.guests.empty()) { addRow(L, Health::Unknown, "Keine Daten", "", ""); break; }
      for (auto &g : s.guests) {
        String title = g.name + "  " + (g.isLxc ? "LXC " : "VM ") + g.vmid;
        String sub = g.problem.length() ? g.ip + " · " + g.problem
                   : g.ports.length() ? g.ip + "  " + g.ports
                   : g.ip + (g.running ? " · RAM " + String(pct(g.memUsed, g.memMax)) + " %" : String(""));
        lv_obj_t *row = addRow(L, g.health, title, sub, guestStateText(g));
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, C_TILE_PR, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, [](lv_event_t *e) { openGuest((uint32_t)(uintptr_t)lv_event_get_user_data(e)); },
                            LV_EVENT_CLICKED, (void *)(uintptr_t)(((uint32_t)g.hostIdx << 16) | g.vmid));
      }
      {
        bool header = false;
        for (auto &x : s.services) {
          if (x.vmid) continue;
          if (!header) {
            header = true;
            lv_obj_t *hd = label(L, &font_de_12, C_ACCENT, "Weitere Dienste");
            lv_obj_set_style_pad_top(hd, 4, 0);
          }
          String sub = x.problem.length() ? x.target + " · " + x.problem
                     : x.extra.length() ? x.target + " · " + x.extra : x.target;
          addRow(L, x.health, x.name, sub, x.responseMs && x.health == Health::Ok ? String(x.responseMs) + " ms" : String("–"));
        }
      }
      break;

    case T_SERVICES: {   // Home Assistant
      lv_label_set_text(listTitle, "Zuhause");
      const HaInfo &h = s.ha;
      if (!g_settings.haToken.length() || g_settings.haEntities.empty()) {
        addRow(L, Health::Unknown, "Noch nicht eingerichtet", "Weboberfläche > Home Assistant: Token + Geräte", "");
        break;
      }
      if (!h.ok && h.error.length()) addRow(L, Health::Warn, "Home Assistant", h.error, "");
      else if (h.error.length()) addRow(L, Health::Warn, "Hinweis", h.error, "");
      buildHaGrid(L, h);
      break;
    }

    case T_NET: {
      lv_label_set_text(listTitle, "Internet");
      const InternetInfo &n = s.net;
      if (n.health == Health::Unknown && !s.demo) { addRow(L, Health::Unknown, "Messung läuft ...", "erste Werte nach ca. 10 s", ""); break; }
      String statusSub = n.online ? n.diag : n.diag + (n.offlineSince ? " · seit " + fmtEpoch(n.offlineSince, "%H:%M") : String(""));
      addRow(L, n.health, n.online ? "Online" : "Offline", statusSub,
             n.wanUptimeS ? "seit " + fmtUptimeShort(n.wanUptimeS) : String(""));
      addLatencyChart(L, n);
      char b[40];
      for (size_t i = 0; i < n.targets.size(); i++) {
        const PingTarget &t = n.targets[i];
        snprintf(b, sizeof(b), "%.0f ms", t.ms);
        addRow(L, t.ok ? Health::Ok : Health::Error, i == 0 ? "FritzBox / Gateway" : String("Ping ") + t.host,
               i == 0 ? t.host : String(""), t.ok ? String(b) : String("keine Antwort"));
      }
      snprintf(b, sizeof(b), "%.1f ms", n.jitterMs); deComma(b);
      addRow(L, Health::Unknown, "Jitter", "Schwankung der Latenz", b);
      snprintf(b, sizeof(b), "%.1f %%", n.lossPct); deComma(b);
      addRow(L, n.lossPct >= g_settings.warnLossPct ? Health::Warn : Health::Unknown, "Paketverlust", "letzte Minute", b);
      addRow(L, n.dnsOk ? Health::Ok : Health::Warn, "DNS", g_settings.dnsTestName, n.dnsOk ? "OK" : "Fehler");
      if (n.fritzOk) {
        addRow(L, Health::Unknown, ICON_ARROW_DOWN " Download", "Leitung max. " + fmtMbit(n.syncDownMbit) + " Mbit/s",
               fmtMbit(n.downMbit) + " Mbit/s");
        addRow(L, Health::Unknown, ICON_ARROW_UP " Upload", "Leitung max. " + fmtMbit(n.syncUpMbit) + " Mbit/s",
               fmtMbit(n.upMbit) + " Mbit/s");
        addRow(L, Health::Unknown, "Externe IP", n.extIp.length() ? n.extIp : String("–"), "");
      } else if (g_settings.fritzbox.length()) {
        addRow(L, Health::Unknown, "FritzBox-Daten fehlen",
               "In der FritzBox \"Statusinformationen über UPnP\" aktivieren", "");
      }
      String av = (n.avail24h >= 0 ? fmtPct(n.avail24h) : String("–")) + " / " + (n.avail7d >= 0 ? fmtPct(n.avail7d) : String("–"));
      addRow(L, Health::Unknown, "Verfügbarkeit 24 h / 7 Tage", String("Ausfälle heute: ") + n.outagesToday, av);
      break;
    }

    case T_EVENTS: {
      lv_label_set_text(listTitle, "Ereignisse");
      auto &ev = eventlog::recent();
      if (ev.empty()) { addRow(L, Health::Unknown, "Noch keine Ereignisse", "", ""); break; }
      for (auto &e : ev) {
        String when = e.epoch ? fmtEpoch(e.epoch, "%d.%m. %H:%M") : "nach " + fmtUptime(e.uptimeS);
        addRow(L, e.severity, e.text, when, "");
      }
      break;
    }

    case T_GUEST_DETAIL: {
      const GuestInfo *g = nullptr;
      for (auto &x : s.guests) if ((((uint32_t)x.hostIdx << 16) | x.vmid) == detailKey) g = &x;
      if (!g) { lv_label_set_text(listTitle, "Gast"); addRow(L, Health::Unknown, "Gast nicht mehr vorhanden", "", ""); break; }
      lv_label_set_text(listTitle, g->name.c_str());
      addRow(L, g->health, String(g->isLxc ? "LXC " : "VM ") + g->vmid + " auf " + g->node,
             g->problem.length() ? g->problem : String(g->running ? "läuft seit " + fmtUptime(g->uptimeS) : String("gestoppt")),
             guestStateText(*g));
      addRow(L, Health::Unknown, "IP-Adresse", g->ip.length() ? g->ip : String("unbekannt (Guest Agent / ipOverrides)"), "");
      if (g->running) {
        addBarRow(L, "CPU", (int)(g->cpu * 100 + 0.5f), String((int)(g->cpu * 100 + 0.5f)) + " %");
        addBarRow(L, "RAM", pct(g->memUsed, g->memMax), fmtGB(g->memUsed) + " / " + fmtGB(g->memMax) + " GB");
      }
      int n = 0;
      for (auto &x : s.services) {
        if (x.vmid != g->vmid) continue;
        n++;
        String sub = x.problem.length() ? x.problem : x.extra.length() ? x.extra : String(x.type);
        sub.toUpperCase();
        if (x.problem.length() || x.extra.length()) sub = x.problem.length() ? x.problem : x.extra;
        addRow(L, x.health, String(":") + x.port + "  " + x.name, sub,
               x.responseMs && x.health == Health::Ok ? String(x.responseMs) + " ms" : String("–"));
      }
      if (!n) addRow(L, Health::Unknown, "Keine Ports eingetragen", "Weboberfläche > Dienste & Ports", "");
      if (g_settings.bridgeUrl.length() && !(g->health == Health::Unknown && g->problem.length())) {   // Aktionen (nicht, wenn der Host weg ist)
        lv_obj_t *row = box(L);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(row, 8, 0);
        lv_obj_set_style_pad_column(row, 8, 0);
        lv_obj_set_style_pad_top(row, 4, 0);
        auto ud = [&](GuestAction a) { return (void *)(uintptr_t)(((uint32_t)g->vmid << 8) | (uint8_t)a); };
        auto warn = [](lv_obj_t *b) {
          lv_obj_set_style_border_color(b, C_WARN, 0);
          lv_obj_set_style_text_color(lv_obj_get_child(b, 0), C_WARN_T, 0);
        };
        if (!g->running) addButton(row, ICON_PLAY " Starten", true, actionClicked, ud(GuestAction::Start));
        else {
          warn(addButton(row, ICON_REBOOT " Neustart", false, actionClicked, ud(GuestAction::Reboot)));
          warn(addButton(row, ICON_POWER " Herunterfahren", false, actionClicked, ud(GuestAction::Shutdown)));
          lv_obj_t *st = addButton(row, ICON_XMARK " Stoppen", false, actionClicked, ud(GuestAction::Stop));
          lv_obj_set_style_border_color(st, C_ERR, 0);
          lv_obj_set_style_text_color(lv_obj_get_child(st, 0), C_ERR_T, 0);
        }
      }
      break;
    }

    case T_CALENDAR: {
      lv_label_set_text(listTitle, "Termine");
      const CalendarInfo &c = s.calendar;
      if (g_settings.calendarUrls.empty()) {
        addRow(L, Health::Unknown, "Kein Kalender eingetragen", "Weboberfläche > Kalender", "");
        break;
      }
      {
        lv_obj_t *top = box(L);
        lv_obj_set_size(top, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        String stand = c.fetchedEpoch ? "Stand " + fmtEpoch(c.fetchedEpoch, "%H:%M") : String("noch nicht geladen");
        label(top, &font_de_12, C_MUTED, stand.c_str());
        addButton(top, ICON_REBOOT " Jetzt aktualisieren", false, calRefresh);
      }
      if (c.events.empty()) {
        addRow(L, c.error.length() ? Health::Warn : Health::Unknown,
               c.error.length() ? c.error : String("Keine Termine"), String("nächste ") + g_settings.calendarDays + " Tage", "");
        break;
      }
      String lastDay;
      for (auto &e : c.events) {
        String d = dayWord(e.start);
        if (d != lastDay) {   // Tages-Überschrift
          lastDay = d;
          lv_obj_t *h = label(L, &font_de_12, C_ACCENT, d.c_str());
          lv_obj_set_style_pad_top(h, 4, 0);
        }
        String when = e.allDay ? String("ganztägig") : hhmmOf(e.start) + " – " + hhmmOf(e.end);
        time_t now = time(nullptr);
        bool running = !e.allDay && (time_t)e.start <= now && now < (time_t)e.end;
        addRow(L, running ? Health::Ok : Health::Unknown, e.title, running ? when + " · läuft gerade" : when, "");
      }
      if (c.error.length()) addRow(L, Health::Warn, "Hinweis", c.error, "");
      break;
    }

    case T_BAMBU: {
      const BambuInfo &b = s.bambu;
      lv_label_set_text(listTitle, g_settings.bambuName.c_str());
      if (!b.configured) { addRow(L, Health::Unknown, "Nicht eingerichtet", "Weboberfläche > 3D-Drucker", ""); break; }
      if (!b.ok) { addRow(L, Health::Unknown, "Keine Verbindung", b.error.length() ? b.error : String("warte auf Daten"), ""); break; }
      bool printing = b.state == "RUNNING" || b.state == "PAUSE" || b.state == "PREPARE";
      Health hs = b.state == "PAUSE" || b.state == "FAILED" ? Health::Warn : printing || b.state == "FINISH" ? Health::Ok : Health::Unknown;
      addRow(L, hs, b.stateText.length() ? b.stateText : b.state, b.file.length() ? b.file : String("kein Druckauftrag"), "");
      if (printing || b.state == "FINISH") {
        addBarRow(L, "Fortschritt", b.progress, String(b.progress) + " %" + (b.layers ? " · Schicht " + String(b.layer) + "/" + String(b.layers) : String("")));
        if (printing && b.remainingMin) {
          time_t end = time(nullptr) + b.remainingMin * 60;
          String left = b.remainingMin >= 60 ? String(b.remainingMin / 60) + " h " + String(b.remainingMin % 60) + " min" : String(b.remainingMin) + " min";
          addRow(L, Health::Unknown, "Restzeit", left, "fertig " + hhmmOf(end));
        }
      }
      addRow(L, Health::Unknown, "Düse", b.nozzleTarget > 0 ? "Ziel " + fmtTemp(b.nozzleTarget) : String("aus"), fmtTemp(b.nozzle));
      addRow(L, Health::Unknown, "Druckbett", b.bedTarget > 0 ? "Ziel " + fmtTemp(b.bedTarget) : String("aus"), fmtTemp(b.bed));
      if (printing) {
        static const char *spd[] = {"", "Leise", "Normal", "Sport", "Ludicrous"};
        addRow(L, Health::Unknown, "Geschwindigkeit", spd[b.speed <= 4 ? b.speed : 2], "");
      }
      if (b.printError) addRow(L, Health::Warn, "Fehler am Drucker", "Code " + String(b.printError, HEX) + " – Details am Drucker / in der App", "");
      if (b.hms) addRow(L, Health::Warn, "Hinweise", String(b.hms) + " Meldung(en) – Details am Drucker / in der App", "");
      break;
    }

    case T_WEATHER: {
      const WeatherInfo &w = s.weather;
      lv_label_set_text(listTitle, ("Wetter " + g_settings.weatherName).c_str());
      if (!w.ok) { addRow(L, Health::Unknown, "Keine Daten", w.error.length() ? w.error : String("wird geladen"), ""); break; }
      addRow(L, Health::Unknown, "Jetzt", w.text, fmtTemp(w.temp));
      for (size_t i = 0; i < w.days.size(); i++) {
        const WeatherDay &d = w.days[i];
        String nm = i == 0 ? String("Heute") : i == 1 ? String("Morgen") : d.day;
        addRow(L, Health::Unknown, nm, String("Regen ") + d.rain + " %", fmtTemp(d.tmin) + " / " + fmtTemp(d.tmax));
      }
      break;
    }

    case T_SYSTEM: {
      lv_label_set_text(listTitle, "System");
      addRow(L, net::connected() ? Health::Ok : Health::Warn, "WLAN",
             net::connected() ? WiFi.SSID() : String("getrennt"), String(net::rssi()) + " dBm");
      addRow(L, Health::Unknown, "Web-Oberfläche", "http://" + g_settings.hostname + ".local", "");
      addRow(L, Health::Unknown, "IP-Adresse", net::ip(),
             g_settings.staticIp.length() ? "fest" : "DHCP");
      addRow(L, Health::Unknown, "Gateway / Subnetz",
             WiFi.gatewayIP().toString() + " / " + WiFi.subnetMask().toString(), "");
      addRow(L, Health::Unknown, "Helligkeit", g_settings.autoDim ? "automatisch (Lichtsensor)" : "fest",
             String(hal_display::brightness() * 100 / 255) + " %");
      addRow(L, Health::Unknown, "Lichtsensor", "Rohwert (für Feineinstellung)", String(hal_display::ldrRaw()));
      if (settings::sdMounted())
        addRow(L, Health::Ok, "SD-Karte", String((uint32_t)settings::sdUsedMB()) + " von " +
               String((uint32_t)settings::sdTotalMB()) + " MB belegt", "");
      else
        addRow(L, Health::Warn, "SD-Karte", "nicht gefunden (FAT32, max. 32 GB)", "");
      addRow(L, Health::Unknown, "Datenquelle", s.demo ? "Testdaten (Demo)" : "Proxmox-API",
             s.lastCheckEpoch ? fmtEpoch(s.lastCheckEpoch, "%H:%M:%S") : String(""));
      addRow(L, Health::Unknown, "Firmware", FW_VERSION, "");
      addRow(L, ESP.getMaxAllocHeap() < 30000 ? Health::Warn : Health::Unknown, "Freier RAM",
             String(ESP.getFreeHeap() / 1024) + " KB frei · Block " + String(ESP.getMaxAllocHeap() / 1024) +
             " KB · min " + String(ESP.getMinFreeHeap() / 1024) + " KB", "");
      addRow(L, Health::Unknown, "Laufzeit", fmtUptime(millis() / 1000), "");
      lv_obj_t *btnRow = box(L);
      lv_obj_set_size(btnRow, lv_pct(100), LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(btnRow, LV_FLEX_FLOW_ROW_WRAP);
      lv_obj_set_style_pad_row(btnRow, 8, 0);
      lv_obj_set_style_pad_column(btnRow, 8, 0);
      lv_obj_set_style_pad_top(btnRow, 4, 0);
      addButton(btnRow, "Touch kalibrieren", false, sysCalibrate);
      addButton(btnRow, ICON_POWER " Neustart", false, sysReboot);
      if (g_settings.staticIp.length()) {
        lv_obj_t *r2 = box(L);
        lv_obj_set_size(r2, lv_pct(100), LV_SIZE_CONTENT);
        addButton(r2, ICON_WIFI " Feste IP aus (DHCP)", false, sysNetReset);
      }
      break;
    }
  }
}

void rebuildList() {
  if (!scrList || listKind < 0) return;
  lv_coord_t y = lv_obj_get_scroll_y(listBody);
  lv_obj_clean(listBody);
  buildListContent(listKind);
  lv_obj_update_layout(listBody);
  lv_obj_scroll_to_y(listBody, y, LV_ANIM_OFF);
  lastListRefresh = millis();
}

void openTile(int id) {
  if (id == T_PC) { openDeck(); return; }
  if (!scrList) {
    scrList = newScreen();
    makeSubHeader(scrList, &listTitle, &listTime);
    listBody = makeListBody(scrList);
  }
  listKind = id;
  lv_obj_clean(listBody);
  buildListContent(id);
  lv_obj_scroll_to_y(listBody, 0, LV_ANIM_OFF);
  lv_label_set_text(listTime, fmtNow("%H:%M").c_str());
  lv_scr_load(scrList);
  lastListRefresh = millis();
}

void openGuest(uint32_t key) {
  detailKey = key;
  openTile(T_GUEST_DETAIL);
}

// ---------- Fehlerliste ----------
void addProblemCard(lv_obj_t *list, const Problem &p) {
  lv_obj_t *c = box(list);
  lv_obj_set_size(c, lv_pct(100), LV_SIZE_CONTENT);
  card(c, sevBg(p.severity), sevColor(p.severity), 2, 10);
  lv_obj_set_style_pad_all(c, 8, 0);
  lv_obj_set_style_pad_left(c, 10, 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(c, 8, 0);

  lv_obj_t *col = box(c);
  lv_obj_set_width(col, 10);
  lv_obj_set_flex_grow(col, 1);
  lv_obj_set_height(col, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(col, 3, 0);

  lv_obj_t *head = box(col);
  lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(head, 6, 0);
  label(head, &font_de_14, sevColor(p.severity), p.severity == Health::Error ? ICON_XCIRCLE : ICON_WARN);
  label(head, &font_de_14, C_TEXT, p.title.c_str());
  label(head, &font_de_12, C_MUTED, p.kind.c_str());

  lv_obj_t *m = label(col, &font_de_12, sevText(p.severity), p.message.c_str());
  lv_obj_set_width(m, lv_pct(100));
  lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
  if (p.detail.length()) {
    lv_obj_t *d = label(col, &font_de_12, C_MUTED, p.detail.c_str());
    lv_obj_set_width(d, lv_pct(100));
    lv_label_set_long_mode(d, LV_LABEL_LONG_DOT);
  }

  if (p.action != GuestAction::None && p.vmid) {
    void *ud = (void *)(uintptr_t)(((uint32_t)p.vmid << 8) | (uint8_t)p.action);
    bool start = p.action == GuestAction::Start;
    lv_obj_t *b = addButton(c, start ? "Starten" : "Neustart", start, actionClicked, ud);
    if (!start) {
      lv_obj_set_style_border_color(b, C_WARN, 0);
      lv_obj_set_style_text_color(lv_obj_get_child(b, 0), C_WARN_T, 0);
    }
  }
}

void rebuildProblems() {
  if (!scrProblems) return;
  const AppState &s = g_state;
  lv_coord_t y = lv_obj_get_scroll_y(probBody);
  lv_obj_clean(probBody);
  size_t n = s.problems.size();
  String title = n == 0 ? String("Keine Probleme") : String(n) + (n == 1 ? " Problem" : " Probleme");
  lv_label_set_text(probTitle, title.c_str());
  lv_obj_set_style_text_color(probTitle, n ? sevText(s.overall()) : C_TEXT, 0);
  if (n == 0) {
    lv_obj_t *ok = label(probBody, &font_de_14, C_OK, ICON_CHECK "  Alles läuft");
    lv_obj_set_style_pad_top(ok, 40, 0);
    lv_obj_set_width(ok, lv_pct(100));
    lv_obj_set_style_text_align(ok, LV_TEXT_ALIGN_CENTER, 0);
  }
  for (auto &p : s.problems) addProblemCard(probBody, p);
  String foot = "Geprüft " + fmtEpoch(s.lastCheckEpoch, "%H:%M:%S") + " · alle " + String(g_settings.pollIntervalS) + " s";
  lv_obj_t *f = label(probBody, &font_de_12, C_MUTED, foot.c_str());
  lv_obj_set_width(f, lv_pct(100));
  lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_update_layout(probBody);
  lv_obj_scroll_to_y(probBody, y, LV_ANIM_OFF);
}

void showProblems() {
  if (!scrProblems) {
    scrProblems = newScreen();
    makeSubHeader(scrProblems, &probTitle, &probTime);
    probBody = makeListBody(scrProblems);
  }
  lv_label_set_text(probTime, fmtNow("%H:%M").c_str());
  rebuildProblems();
  lv_obj_scroll_to_y(probBody, 0, LV_ANIM_OFF);
  lv_scr_load(scrProblems);
}

// ---------- Meldungsbildschirm ----------
void ensureMsg() {
  if (scrMsg) return;
  scrMsg = newScreen();
  msgIcon = label(scrMsg, &font_de_22, C_ACCENT, ICON_SERVER);
  lv_obj_align(msgIcon, LV_ALIGN_TOP_MID, 0, 30);
  msgTitle = label(scrMsg, &font_de_22, C_TEXT, FW_NAME);
  lv_obj_align(msgTitle, LV_ALIGN_TOP_MID, 0, 64);
  msgBody = label(scrMsg, &font_de_14, C_MUTED, "");
  lv_obj_set_width(msgBody, 290);
  lv_obj_set_style_text_align(msgBody, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_line_space(msgBody, 4, 0);
  lv_obj_align(msgBody, LV_ALIGN_TOP_MID, 0, 104);
  lv_obj_t *ver = label(scrMsg, &font_de_12, C_MUTED, "Firmware " FW_VERSION);
  lv_obj_align(ver, LV_ALIGN_BOTTOM_MID, 0, -8);
}

// ---------- Bildschirmschoner ----------
const char *wxIcon(int code, bool day) {
  if (code == 0 || code == 1) return day ? ICON_SUN : ICON_MOON;
  if (code == 2) return day ? ICON_CLOUD_SUN : ICON_CLOUD_MOON;
  if (code == 3) return ICON_CLOUD;
  if (code == 45 || code == 48) return ICON_FOG;
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return ICON_SNOW;
  if (code >= 95) return ICON_BOLT;
  if (code == 65 || code == 82) return ICON_SHOWERS;
  if (code >= 51) return ICON_RAIN;
  return ICON_CLOUD;
}

void saverTap(lv_event_t *) { ui::showHome(); }
void saverBarTap(lv_event_t *e) {
  lv_event_stop_bubbling(e);
  if (!g_state.problems.empty()) showProblems(); else ui::showHome();
}

void buildSaver() {
  scrSaver = newScreen();
  lv_obj_set_style_bg_color(scrSaver, lv_color_hex(0x05070b), 0);
  lv_obj_add_flag(scrSaver, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scrSaver, saverTap, LV_EVENT_CLICKED, nullptr);

  // Uhr + Datum links
  svTime = label(scrSaver, &font_clock_60, C_TEXT, "--:--");
  lv_obj_set_pos(svTime, 14, 46);
  svWday = label(scrSaver, &font_de_14, C_MUTED, "");
  lv_obj_set_pos(svWday, 16, 118);
  svDate = label(scrSaver, &font_de_14, C_MUTED, "");
  lv_obj_set_pos(svDate, 16, 138);

  // nächste Termine unter dem Datum
  svCal = box(scrSaver);
  lv_obj_add_flag(svCal, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_pos(svCal, 10, 140);
  lv_obj_set_size(svCal, 174, 58);
  lv_obj_set_style_radius(svCal, 8, 0);
  lv_obj_set_style_bg_color(svCal, C_TILE, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(svCal, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_add_event_cb(svCal, [](lv_event_t *e) { lv_event_stop_bubbling(e); calFromSaver = true; openTile(T_CALENDAR); }, LV_EVENT_CLICKED, nullptr);
  for (int i = 0; i < 2; i++) {
    lv_obj_t *row = box(svCal);
    lv_obj_set_pos(row, 6, 8 + i * 22);
    lv_obj_set_size(row, 164, lv_font_get_line_height(&font_de_12));
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 6, 0);
    svCalWhen[i] = label(row, &font_de_12, C_MUTED, "");
    svCalTitle[i] = label(row, &font_de_12, C_TEXT, "");
    lv_obj_set_flex_grow(svCalTitle[i], 1);
    lv_obj_set_height(svCalTitle[i], lv_font_get_line_height(&font_de_12));
    lv_label_set_long_mode(svCalTitle[i], LV_LABEL_LONG_DOT);
  }

  // Wetterkarte rechts
  lv_obj_t *c = box(scrSaver);
  lv_obj_set_pos(c, 190, 14);
  lv_obj_set_size(c, 120, 182);
  card(c, lv_color_hex(0x0e121a), lv_color_hex(0x0e121a), 0, 12);
  lv_obj_set_style_pad_all(c, 10, 0);
  svWxIcon = label(c, &font_wx_30, C_ACCENT, ICON_CLOUD);
  lv_obj_set_pos(svWxIcon, 0, 0);
  svWxTemp = label(c, &font_de_22, C_TEXT, "–");
  lv_obj_set_pos(svWxTemp, 42, 4);
  svWxText = label(c, &font_de_12, C_MUTED, "");
  lv_obj_set_pos(svWxText, 0, 38);
  lv_obj_set_size(svWxText, 100, 2 * lv_font_get_line_height(&font_de_12) + 2);   // max. 2 Zeilen
  lv_label_set_long_mode(svWxText, LV_LABEL_LONG_DOT);
  for (int i = 0; i < 3; i++) {
    int y = 76 + i * 30;
    svDays[i].day = label(c, &font_de_12, C_MUTED, "");
    lv_obj_set_pos(svDays[i].day, 0, y + 2);
    svDays[i].icon = label(c, &font_de_14, C_ACCENT, "");
    lv_obj_set_pos(svDays[i].icon, 26, y);
    svDays[i].max = label(c, &font_de_14, C_TEXT, "");
    lv_obj_align(svDays[i].max, LV_ALIGN_TOP_RIGHT, -28, y);
    svDays[i].min = label(c, &font_de_12, lv_color_hex(0x6b7a8c), "");
    lv_obj_align(svDays[i].min, LV_ALIGN_TOP_RIGHT, 0, y + 2);
  }

  // Statusbalken unten
  svBar = box(scrSaver);
  lv_obj_add_flag(svBar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_pos(svBar, 0, SCREEN_H - 30);
  lv_obj_set_size(svBar, SCREEN_W, 30);
  lv_obj_set_style_bg_opa(svBar, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_hor(svBar, 12, 0);
  lv_obj_set_flex_flow(svBar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(svBar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(svBar, 7, 0);
  lv_obj_add_event_cb(svBar, saverBarTap, LV_EVENT_CLICKED, nullptr);
  svBarIcon = label(svBar, &font_de_12, C_OK, ICON_CHECK);
  svBarText = label(svBar, &font_de_12, C_OK, "");
  lv_obj_set_flex_grow(svBarText, 1);
  lv_label_set_long_mode(svBarText, LV_LABEL_LONG_DOT);
  svBarRight = label(svBar, &font_de_12, lv_color_hex(0x6b7a8c), "");
}

void updateSaverClock() {
  if (!scrSaver) return;
  lv_label_set_text(svTime, fmtNow("%H:%M").c_str());
  time_t now = time(nullptr);
  if (now > 1700000000) {
    static const char *wd[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
    static const char *mo[] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August",
                               "September", "Oktober", "November", "Dezember"};
    struct tm t; localtime_r(&now, &t);
    lv_label_set_text(svWday, wd[t.tm_wday]);
    lv_label_set_text(svDate, (String(t.tm_mday) + ". " + mo[t.tm_mon]).c_str());
  }
}

void updateSaver() {
  if (!scrSaver) return;
  const AppState &s = g_state;
  const WeatherInfo &w = s.weather;
  if (w.ok) {
    lv_label_set_text(svWxIcon, wxIcon(w.code, w.isDay));
    lv_label_set_text(svWxTemp, (String((int)lroundf(w.temp)) + "°").c_str());
    lv_label_set_text(svWxText, (w.text + "\n" + g_settings.weatherName).c_str());
    for (int i = 0; i < 3; i++) {
      size_t k = i + 1;   // [0] = heute, Vorschau ab morgen
      bool have = k < w.days.size();
      lv_label_set_text(svDays[i].day, have ? w.days[k].day.c_str() : "");
      lv_label_set_text(svDays[i].icon, have ? wxIcon(w.days[k].code, true) : "");
      lv_label_set_text(svDays[i].max, have ? (String(w.days[k].tmax) + "°").c_str() : "");
      lv_label_set_text(svDays[i].min, have ? (String(w.days[k].tmin) + "°").c_str() : "");
    }
  } else {
    lv_label_set_text(svWxIcon, ICON_CLOUD);
    lv_obj_set_style_text_color(svWxIcon, C_MUTED, 0);
    lv_label_set_text(svWxTemp, "–");
    String why = g_settings.bridgeUrl.length() ? (w.error.length() ? w.error : String("Wetter wird geladen ...")) : String("Wetter braucht die Bridge");
    lv_label_set_text(svWxText, why.c_str());
    for (int i = 0; i < 3; i++) {
      lv_label_set_text(svDays[i].day, ""); lv_label_set_text(svDays[i].icon, "");
      lv_label_set_text(svDays[i].max, ""); lv_label_set_text(svDays[i].min, "");
    }
  }
  if (w.ok) lv_obj_set_style_text_color(svWxIcon, C_ACCENT, 0);

  // Termine (mit Kalender rückt die Uhr etwas nach oben)
  bool withCal = !g_settings.calendarUrls.empty();
  lv_obj_set_pos(svTime, 14, withCal ? 22 : 46);
  lv_obj_set_pos(svWday, 16, withCal ? 92 : 118);
  lv_obj_set_pos(svDate, 16, withCal ? 112 : 138);
  if (!withCal) {
    lv_obj_add_flag(svCal, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(svCal, LV_OBJ_FLAG_HIDDEN);
    const auto &ev = s.calendar.events;
    for (int i = 0; i < 2; i++) {
      String when, title;
      if (i < (int)ev.size()) {
        const CalEvent &e = ev[i];
        when = String(ICON_CALENDAR " ") + dayWord(e.start);
        if (!e.allDay) when += " " + hhmmOf(e.start);
        title = e.title;
      } else if (i == 0) {
        when = ICON_CALENDAR;
        title = s.calendar.error.length() && !s.calendar.ok ? s.calendar.error : String("Keine Termine");
      }
      lv_label_set_text(svCalWhen[i], when.c_str());
      lv_label_set_text(svCalTitle[i], title.c_str());
      lv_obj_set_style_text_color(svCalTitle[i], i < (int)ev.size() ? C_TEXT : C_MUTED, 0);
    }
  }

  size_t n = s.problems.size();
  Health ov = s.overall();
  bool haveData = !s.nodes.empty() || s.demo || n;
  if (n) {
    lv_obj_set_style_bg_color(svBar, ov == Health::Error ? C_ERR_PILL : C_WARN_PILL, 0);
    lv_obj_set_style_border_side(svBar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(svBar, 2, 0);
    lv_obj_set_style_border_color(svBar, sevColor(ov), 0);
    lv_label_set_text(svBarIcon, ICON_WARN);
    lv_obj_set_style_text_color(svBarIcon, sevText(ov), 0);
    String names;
    for (size_t i = 0; i < n && i < 3; i++) { if (i) names += ", "; names += s.problems[i].title; }
    String t = String(n) + (n == 1 ? " Problem: " : " Probleme: ") + names;
    lv_label_set_text(svBarText, t.c_str());
    lv_obj_set_style_text_color(svBarText, sevText(ov), 0);
    lv_label_set_text(svBarRight, ICON_CHEV_RIGHT);
    lv_obj_set_style_text_color(svBarRight, sevText(ov), 0);
  } else {
    lv_obj_set_style_bg_color(svBar, haveData ? C_OK_BG : C_TILE, 0);
    lv_obj_set_style_border_width(svBar, 0, 0);
    lv_label_set_text(svBarIcon, haveData ? ICON_CHECK : ICON_CLOCK);
    lv_obj_set_style_text_color(svBarIcon, haveData ? C_OK : C_MUTED, 0);
    lv_label_set_text(svBarText, haveData ? "Alles läuft" : "Warte auf Daten ...");
    lv_obj_set_style_text_color(svBarText, haveData ? C_OK : C_MUTED, 0);
    int running = 0;
    for (auto &g : s.guests) if (g.running) running++;
    String right = s.guests.empty() ? String("") : String(running) + " Gäste";
    if (s.net.health != Health::Unknown) right += String(right.length() ? " · " : "") + (int)(s.net.latencyMs + 0.5f) + " ms";
    lv_label_set_text(svBarRight, right.c_str());
    lv_obj_set_style_text_color(svBarRight, lv_color_hex(0x6b7a8c), 0);
  }
}

bool modalOpen() {
  lv_obj_t *top = lv_layer_top();
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(top); i++)
    if (!lv_obj_check_type(lv_obj_get_child(top, i), &lv_label_class)) return true;   // Dialog offen (Toasts sind Labels)
  return false;
}

// ---------- Touch-Kalibrierung ----------
struct {
  int step = 0;
  uint32_t accX = 0, accY = 0, n = 0;
  bool pressed = false;
  int32_t rx[3], ry[3];
  lv_obj_t *cross = nullptr, *lbl = nullptr;
  lv_timer_t *timer = nullptr;
  std::function<void()> done;
} cal;
const int CAL_PT[3][2] = {{30, 30}, {290, 30}, {30, 210}};

void calShowStep() {
  lv_obj_set_pos(cal.cross, CAL_PT[cal.step][0] - 12, CAL_PT[cal.step][1] - 12);
  String t = "Touch kalibrieren\nTippe genau auf das Kreuz (" + String(cal.step + 1) + "/3)";
  lv_label_set_text(cal.lbl, t.c_str());
}

bool calCompute() {
  int32_t dX = abs(cal.rx[1] - cal.rx[0]), dY = abs(cal.ry[1] - cal.ry[0]);
  bool swap = dY > dX;
  auto A = [&](int i) { return (float)(swap ? cal.ry[i] : cal.rx[i]); };
  auto B = [&](int i) { return (float)(swap ? cal.rx[i] : cal.ry[i]); };
  float sx = (A(1) - A(0)) / (CAL_PT[1][0] - CAL_PT[0][0]);
  float sy = (B(2) - B(0)) / (CAL_PT[2][1] - CAL_PT[0][1]);
  if (fabsf(sx) < 2 || fabsf(sy) < 2) return false;   // unplausibel
  g_settings.touchSwapXY = swap;
  g_settings.touchX0 = (int16_t)(A(0) - CAL_PT[0][0] * sx);
  g_settings.touchX1 = (int16_t)(A(0) + (SCREEN_W - CAL_PT[0][0]) * sx);
  g_settings.touchY0 = (int16_t)(B(0) - CAL_PT[0][1] * sy);
  g_settings.touchY1 = (int16_t)(B(0) + (SCREEN_H - CAL_PT[0][1]) * sy);
  g_settings.touchCalibrated = true;
  return true;
}

void calTimer(lv_timer_t *) {
  uint16_t x, y;
  if (hal_display::readRaw(x, y)) {
    cal.accX += x; cal.accY += y; cal.n++;
    cal.pressed = true;
    return;
  }
  if (!cal.pressed) return;
  cal.pressed = false;
  if (cal.n < 4) { cal.accX = cal.accY = cal.n = 0; return; }   // zu kurz, nochmal
  cal.rx[cal.step] = cal.accX / cal.n;
  cal.ry[cal.step] = cal.accY / cal.n;
  cal.accX = cal.accY = cal.n = 0;
  cal.step++;
  if (cal.step < 3) { calShowStep(); return; }

  lv_timer_del(cal.timer);
  cal.timer = nullptr;
  if (!calCompute()) {
    ui::toast("Kalibrierung unplausibel – bitte wiederholen");
    ui::startCalibration(cal.done);
    return;
  }
  settings::save();
  Serial.printf("[touch] swap=%d x0=%d x1=%d y0=%d y1=%d\n", g_settings.touchSwapXY,
                g_settings.touchX0, g_settings.touchX1, g_settings.touchY0, g_settings.touchY1);
  auto done = cal.done;
  if (done) done(); else ui::showHome();
  ui::toast(ICON_CHECK " Touch kalibriert");
}

#include "ui_deck_impl.h"

} // namespace

// =====================================================================
namespace ui {

void begin() {
  initColors();
  lv_disp_t *d = lv_disp_get_default();
  lv_theme_t *th = lv_theme_default_init(d, C_ACCENT, C_WARN, true, &font_de_14);
  lv_disp_set_theme(d, th);
  buildHome();
  buildSaver();
}

void showBoot(const char *status) {
  ensureMsg();
  lv_label_set_text(msgIcon, ICON_SERVER);
  lv_label_set_text(msgTitle, FW_NAME);
  lv_label_set_text(msgBody, status);
  if (lv_scr_act() != scrMsg) lv_scr_load(scrMsg);
  lv_refr_now(nullptr);
}

void showWifiSetup() {
  ensureMsg();
  lv_label_set_text(msgIcon, ICON_WIFI);
  lv_label_set_text(msgTitle, "WLAN einrichten");
  lv_label_set_text(msgBody,
    "1. Mit dem WLAN \"" SETUP_AP_NAME "\" verbinden\n"
    "2. Im Browser 192.168.4.1 öffnen\n"
    "3. Heimnetz wählen, Passwort eingeben");
  if (lv_scr_act() != scrMsg) lv_scr_load(scrMsg);
  lv_refr_now(nullptr);
}

void showSaver() {
  updateSaverClock();
  updateSaver();
  lv_scr_load(scrSaver);
}

void showStart() {
  if (g_settings.saverEnabled) showSaver(); else showHome();
}

void showHome() {
  updateClock();
  updateHome();
  lv_scr_load(scrHome);
}

void rebuildHome() {
  if (!scrHome) return;
  rebuildHomePages();
  updateHome();
}

void update() {
  uint32_t now = millis();
  if (now - lastClock >= 1000) {
    lastClock = now;
    updateClock();
  }
  bool changed = g_state.revision != seenRev || eventlog::revision() != seenLogRev;
  if (changed) {
    seenRev = g_state.revision;
    seenLogRev = eventlog::revision();
    updateHome();
    lv_obj_t *act = lv_scr_act();
    if (act == scrList) rebuildList();
    if (act == scrProblems) rebuildProblems();
    climRefresh();
  } else if (lv_scr_act() == scrList && listKind == T_SYSTEM && now - lastListRefresh > 3000) {
    rebuildList();   // System-Werte (Helligkeit, RAM, Lichtsensor) laufend aktualisieren
  }
  deckUpdate();
  // ohne Berührung zurück zum Bildschirmschoner
  if (clim.bg && lv_disp_get_inactive_time(nullptr) > 45000) climClose();
  lv_obj_t *act = lv_scr_act();
  if (act != scrSaver && act != scrCal && act != scrMsg && !modalOpen() &&
      lv_disp_get_inactive_time(nullptr) > g_settings.saverTimeoutS * 1000UL) {
    if (deckAuto()) { if (act != scrDeck) openDeck(dkWantPage); }   // PC an → zurück zum PC-Deck
    else if (g_settings.saverEnabled && !deckKeepAwake()) showSaver();
  }
  static uint32_t lastHome = 0;
  if (now - lastHome > 5000) { lastHome = now; updateHome(); }   // z. B. WLAN-Signal
}

void startCalibration(std::function<void()> done) {
  if (cal.timer) { lv_timer_del(cal.timer); cal.timer = nullptr; }
  if (!scrCal) {
    scrCal = newScreen();
    lv_obj_set_style_bg_color(scrCal, lv_color_black(), 0);
    cal.lbl = label(scrCal, &font_de_14, C_TEXT, "");
    lv_obj_set_style_text_align(cal.lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(cal.lbl, LV_ALIGN_CENTER, 0, 0);
    cal.cross = box(scrCal);
    lv_obj_set_size(cal.cross, 25, 25);
    lv_obj_t *h = box(cal.cross); lv_obj_set_size(h, 25, 3); lv_obj_align(h, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *v = box(cal.cross); lv_obj_set_size(v, 3, 25); lv_obj_align(v, LV_ALIGN_CENTER, 0, 0);
    for (lv_obj_t *o : {h, v}) {
      lv_obj_set_style_bg_color(o, C_ACCENT, 0);
      lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    }
  }
  cal.step = 0; cal.accX = cal.accY = cal.n = 0; cal.pressed = false;
  cal.done = done;
  calShowStep();
  lv_scr_load(scrCal);
  cal.timer = lv_timer_create(calTimer, 25, nullptr);
}

void toast(const String &text) {
  lv_obj_t *l = label(lv_layer_top(), &font_de_12, C_TEXT, text.c_str());
  lv_obj_set_style_bg_color(l, C_TILE_PR, 0);
  lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(l, C_ACCENT, 0);
  lv_obj_set_style_border_width(l, 1, 0);
  lv_obj_set_style_radius(l, 8, 0);
  lv_obj_set_style_pad_all(l, 8, 0);
  lv_obj_set_style_max_width(l, 290, 0);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -10);
  lv_timer_t *t = lv_timer_create([](lv_timer_t *tm) { lv_obj_del((lv_obj_t *)tm->user_data); }, 2800, l);
  lv_timer_set_repeat_count(t, 1);
}

void onGuestAction(std::function<void(uint16_t, GuestAction, const String &)> cb) { actionCb = cb; }

} // namespace ui
