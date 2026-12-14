#pragma once

// Card-style dashboard, context menu and HUD for 200x200 mono e-ink panels (e.g. LilyGO T-Echo).
// Pure drawing code: the caller fills DashData, so the same code can be rendered on a host.
// Requires DisplayDriver::setNativeMode() (1:1 pixel coordinates).

#include <stdio.h>
#include <string.h>
#include <math.h>
#include "DisplayDriver.h"
#include "DashIcons.h"

#define DASH_MAX_SENDERS  3
#define DASH_MAX_NEAR     5
#define DASH_MENU_MAX     12

enum DashGps : uint8_t { DASH_GPS_NONE, DASH_GPS_OFF, DASH_GPS_SEARCH, DASH_GPS_FIX };
enum DashWx  : uint8_t { DASH_WX_SUN, DASH_WX_PARTLY, DASH_WX_CLOUD, DASH_WX_RAIN, DASH_WX_STORM };

struct DashNode {
  char name[24];
  float dist_m;
  float bearing;   // degrees from north
  uint8_t type;    // ADV_TYPE_*
};

enum { DASH_LIGHT_NONE = 0, DASH_LIGHT_TIMED, DASH_LIGHT_HOLD, DASH_LIGHT_ON, DASH_LIGHT_OFF };

struct DashData {
  char name[32];
  int batt_pct;
  bool charging;
  bool ble_on, phone;
  int8_t light;                    // DASH_LIGHT_*: backlight state for the status bar
  int light_secs;                  // timed mode duration
  DashGps gps;
  int sats;
  char time_str[6];                // "" if clock not valid
  char date_str[12];               // "Mon 14 Dec", "" if clock not valid
  int unread;
  char senders[DASH_MAX_SENDERS][24];
  int n_senders;                   // distinct senders, most recent first
  char preview[100];               // newest unread message text, latinized
  char last_from[24];              // sender of the newest message (read or not)
  int last_age;                    // its age in seconds, -1 unknown
  int alerts;                      // @mentions of this node
  bool has_env;                    // BME280 or similar present
  float temp_c, hum, press_hpa;
  int8_t press_trend;              // -1 falling, 0 steady, 1 rising (3h)
  DashWx wx;
  float last_snr; int last_rssi;   // signal tile when no env sensor
  int heard_secs;                  // since the last received packet, -1 = never
  float freq, bw;
  uint8_t sf;
  int contacts, active;            // total / heard in last 24h
  bool has_pos;
  double lat, lon;
  DashNode nodes[DASH_MAX_NEAR];   // nearest first
  int n_nodes;
  float range_m;                   // radar outer ring
  bool has_heading;                // heading known (GPS course while moving)
  float heading;                   // degrees from north the device faces
  bool has_spot;                   // saved spot to return to
  float spot_m, spot_brg;
  bool sos;                        // own SOS is being repeated
  int page, n_pages;
};

struct DashMenu {
  const char* title;
  const char* label[DASH_MENU_MAX];
  const char* value[DASH_MENU_MAX];   // state text, may be NULL
  int n, sel;
  bool controls;                      // settings: control tiles instead of the action grid
  bool edit;                          // settings: selected tile is being changed
  uint8_t icon[DASH_MENU_MAX];        // DashIcon
  uint8_t ctl[DASH_MENU_MAX];         // DashCtl, controls only
  uint8_t seg_n[DASH_MENU_MAX], seg_i[DASH_MENU_MAX];   // segments / switch state (seg_i 1 = on)
};

enum DashIcon : uint8_t { DI_NONE, DI_CHECK, DI_BUZZ, DI_ADVERT, DI_BT, DI_PAIR, DI_QR, DI_GEAR, DI_REFRESH,
                          DI_SLEEP, DI_MAIL, DI_LIGHT, DI_NAV, DI_GPS, DI_SOUND, DI_ZOOM, DI_CHAT, DI_SCAN,
                          DI_SOS, DI_FLAG, DI_PEOPLE, DI_ALARM, DI_BATT };
enum DashCtl : uint8_t { DC_NONE, DC_SWITCH, DC_SEG };

namespace dash {

static const int MX = 8;   // outer margin

// ---- small trig helpers: table based, avoids pulling ~10 KB of libm sin/cos/atan2 into flash
inline float fsin(float deg) {
  static const int16_t T[] = {   // sin(0..90 deg step 6) * 32767
    0, 3425, 6813, 10126, 13328, 16384, 19260, 21925, 24351, 26509, 28378, 29935, 31164, 32052, 32588, 32767 };
  while (deg < 0) deg += 360;
  while (deg >= 360) deg -= 360;
  float sign = 1;
  if (deg >= 180) { deg -= 180; sign = -1; }
  if (deg > 90) deg = 180 - deg;
  float f = deg / 6.0f;
  int i = (int)f;
  float v = (i >= 15) ? T[15] : T[i] + (T[i + 1] - T[i]) * (f - i);
  return sign * v / 32767.0f;
}
inline float fcos(float deg) { return fsin(deg + 90); }
// atan2 in degrees (0 = +y axis / north, clockwise), error < 0.3 deg
inline float fbearing(float east, float north) {
  float ax = east < 0 ? -east : east, ay = north < 0 ? -north : north;
  if (ax == 0 && ay == 0) return 0;
  float a = ax < ay ? ax / ay : ay / ax;
  float r = a * (45.0f - (a - 1) * (14.0f + 3.83f * a));   // atan(a) in degrees
  if (ax > ay) r = 90 - r;          // angle from north towards east
  if (north < 0) r = 180 - r;
  if (east < 0) r = 360 - r;
  return r >= 360 ? r - 360 : r;
}
inline int rnd(float f) { return (int)(f + (f >= 0 ? 0.5f : -0.5f)); }
inline int polarX(int cx, float r, float deg) { return cx + rnd(fsin(deg) * r); }
inline int polarY(int cy, float r, float deg) { return cy - rnd(fcos(deg) * r); }

// name of a known MeshCore preset, else a region label for the band
inline const char* regionLabel(float f, float bw, int sf) {
  struct P { float f, bw; uint8_t sf; const char* name; };
  static const P presets[] = {
    { 869.618f, 62.5f,  8, "EU Narrow" },
    { 869.525f, 250.0f, 11, "EU Long" },
    { 869.525f, 250.0f, 10, "EU Medium" },
    { 910.525f, 62.5f,  7, "US/Canada" },
    { 915.800f, 250.0f, 10, "Australia" },
    { 917.375f, 250.0f, 11, "N. Zealand" },
    { 433.650f, 250.0f, 11, "EU 433" },
  };
  for (auto& p : presets) {
    if (fabsf(p.f - f) < 0.002f && fabsf(p.bw - bw) < 0.1f && p.sf == sf) return p.name;
  }
  if (f < 440) return "EU 433";
  if (f < 500) return "CN 470";
  if (f >= 865 && f < 868) return "India";
  if (f < 880) return "Europe";
  if (f < 915) return "Americas";
  if (f < 921) return "AU/NZ";
  return "Asia 923";
}

inline void fmtDist(char* buf, size_t sz, float m) {
  if (m < 1000) snprintf(buf, sz, "%d m", (int)(m + 0.5f));
  else if (m < 10000 && ((int)m % 1000) != 0) snprintf(buf, sz, "%.1f km", m / 1000);
  else snprintf(buf, sz, "%d km", (int)(m / 1000 + 0.5f));
}

inline void ink(DisplayDriver& d)   { d.setColor(UIColor::primary_txt); }
inline void paper(DisplayDriver& d) { d.setColor(UIColor::window_bkg); }

inline int textW(DisplayDriver& d, int size, const char* s) { d.setTextSize(size); return d.getTextWidth(s); }
inline void text(DisplayDriver& d, int size, int x, int y, const char* s) { d.setTextSize(size); d.setCursor(x, y); d.print(s); }
inline void textR(DisplayDriver& d, int size, int rx, int y, const char* s) { text(d, size, rx - textW(d, size, s), y, s); }
inline void textC(DisplayDriver& d, int size, int cx, int y, const char* s) { text(d, size, cx - textW(d, size, s) / 2, y, s); }
inline void textFit(DisplayDriver& d, int size, int x, int y, int w, const char* s) { d.setTextSize(size); d.drawTextEllipsized(x, y, w, s); }

inline void thickLine(DisplayDriver& d, int x0, int y0, int x1, int y1) {
  d.drawLine(x0, y0, x1, y1); d.drawLine(x0 + 1, y0, x1 + 1, y1); d.drawLine(x0, y0 + 1, x1, y1 + 1);
}

// "off" state: diagonal stroke with a halo in the background colour
inline void strike(DisplayDriver& d, int x, int y, int w, int h) {
  paper(d);
  d.drawLine(x - 1, y + h, x + w - 1, y); d.drawLine(x + 1, y + h, x + w + 1, y);
  ink(d);
  d.drawLine(x, y + h, x + w, y);
}

inline void degree(DisplayDriver& d, int x, int y, int r) { d.drawCircle(x + r, y + r, r); d.drawCircle(x + r, y + r, r - 1); }

// arrow pointing to bearing (degrees), centred at cx,cy
inline void arrow(DisplayDriver& d, int cx, int cy, int len, float bearing) {
  int tx = polarX(cx, len, bearing), ty = polarY(cy, len, bearing);
  thickLine(d, polarX(cx, -len, bearing), polarY(cy, -len, bearing), tx, ty);
  for (int s = -1; s <= 1; s += 2) {
    float h = bearing + 180 + s * 34;
    thickLine(d, tx, ty, polarX(tx, len * 0.7f, h), polarY(ty, len * 0.7f, h));
  }
}

// ------------------------------------------------------------- shared chrome
// true while the panel is parked (auto-off without blanking): the clock would be stale,
// so its slot shows a small sleeping ghost instead. Nothing else on the page is covered.
inline bool& resting() { static bool r = false; return r; }

inline void miniGhost(DisplayDriver& d, int x, int y) {   // 9x11, top-left at (x, y)
  ink(d);
  d.fillCircle(x + 4, y + 4, 4);
  d.fillRect(x, y + 4, 9, 5);
  d.fillRect(x, y + 9, 2, 2); d.fillRect(x + 4, y + 9, 1, 2); d.fillRect(x + 7, y + 9, 2, 2);
  paper(d);                                   // closed eyes
  d.fillRect(x + 2, y + 5, 2, 1); d.fillRect(x + 5, y + 5, 2, 1);
  ink(d);
}

// "now", "5m", "3h", "2d"
inline void fmtAge(char* out, size_t sz, int secs) {
  if (secs < 60) snprintf(out, sz, "now");
  else if (secs < 3600) snprintf(out, sz, "%dm", secs / 60);
  else if (secs < 86400) snprintf(out, sz, "%dh", secs / 3600);
  else snprintf(out, sz, "%dd", secs / 86400);
}

// greedy word wrap in TEXT_SIZE_S; returns line count (<= max_lines)
inline int wrapS(DisplayDriver& d, const char* s, int width, int* st, int* ln, int max_lines, int size = TEXT_SIZE_S) {
  d.setTextSize(size);
  int n = 0, len = strlen(s), i = 0;
  char buf[48];
  while (i < len && n < max_lines) {
    while (s[i] == ' ') i++;
    int best = -1, j = i;
    while (j < len) {
      int k = j; while (k < len && s[k] != ' ') k++;
      int w = k - i; if (w > 47) w = 47;
      memcpy(buf, s + i, w); buf[w] = 0;
      if (d.getTextWidth(buf) > width) break;
      best = k; j = k; while (j < len && s[j] == ' ') j++;
    }
    if (best < 0) best = i + 1 < len ? i + 1 : len;   // overlong word: let the caller ellipsize
    st[n] = i; ln[n] = best - i; n++;
    i = best;
  }
  return n;
}

// map pin, 7x10, top-left at (x, y); hollow = outline only (GPS searching)
inline void locPin(DisplayDriver& d, int x, int y, bool hollow) {
  ink(d);
  d.fillCircle(x + 3, y + 3, 3);
  d.fillRect(x + 1, y + 6, 5, 1);
  d.fillRect(x + 2, y + 7, 3, 2);
  d.fillRect(x + 3, y + 9, 1, 1);
  paper(d);
  if (hollow) d.fillRect(x + 2, y + 2, 3, 3);
  else d.drawPixel(x + 3, y + 3);
  ink(d);
}

inline void padlock(DisplayDriver& d, int x, int y) {   // 7x9
  d.drawRoundRect(x + 1, y, 5, 6, 2);
  d.fillRect(x, y + 4, 7, 5);
  paper(d); d.drawPixel(x + 3, y + 6); ink(d);
}

// light indicator after the clock: bulb (filled = lit) + mode mark
//   timed "5s", hold = press glyph, locked on = padlock, locked off = struck bulb + padlock
inline void lightBadge(DisplayDriver& d, int x, int y, int mode, int secs) {
  ink(d);
  bool lit = mode != DASH_LIGHT_OFF;
  if (lit) d.fillCircle(x + 4, y + 4, 4); else d.drawCircle(x + 4, y + 4, 4);
  d.fillRect(x + 2, y + 9, 5, 2);
  d.fillRect(x + 3, y + 12, 3, 1);
  if (lit) { d.drawPixel(x - 2, y + 1); d.drawPixel(x + 10, y + 1); d.drawPixel(x - 2, y + 6); d.drawPixel(x + 10, y + 6); }
  else d.drawLine(x - 1, y + 12, x + 9, y - 1);
  int tx = x + 13;
  if (mode == DASH_LIGHT_ON || mode == DASH_LIGHT_OFF) padlock(d, tx, y + 2);
  else if (mode == DASH_LIGHT_HOLD) {   // "press" glyph: arrow down onto a bar
    d.fillRect(tx + 3, y + 1, 1, 6);
    d.fillRect(tx + 1, y + 5, 5, 1); d.fillRect(tx + 2, y + 6, 3, 1);
    d.fillRect(tx, y + 9, 7, 2);
  } else {
    char b[8];
    snprintf(b, sizeof(b), "%ds", secs);
    text(d, TEXT_SIZE_S, tx, y + 3, b);
  }
}

// 0 nothing heard, 1 faint .. 4 strong (SNR of the last packet)
inline int signalLevel(const DashData& s) {
  if (s.heard_secs < 0) return 0;
  return s.last_snr >= 5 ? 4 : s.last_snr >= -2 ? 3 : s.last_snr >= -8 ? 2 : 1;
}

// centred tiny label (TEXT_SIZE_T caps are 7 px tall): used inside 11 px markers
inline void tinyC(DisplayDriver& d, int cx, int cy, const char* t) {
  text(d, TEXT_SIZE_T, cx - textW(d, TEXT_SIZE_T, t) / 2, cy - 3, t);
}

inline void statusBar(DisplayDriver& d, const DashData& s) {
  ink(d);
  if (resting()) {
    miniGhost(d, MX + 2, 5);
    text(d, TEXT_SIZE_S, MX + 13, 3, "z");
  } else {
    text(d, TEXT_SIZE_S, MX + 2, 5, s.time_str[0] ? s.time_str : "--:--");
    if (s.sos) {
      d.fillRoundRect(MX + 38, 3, 26, 12, 4); paper(d);
      textC(d, TEXT_SIZE_T, MX + 51, 6, "SOS"); ink(d);
    } else if (s.light != DASH_LIGHT_NONE) lightBadge(d, MX + 38, 3, s.light, s.light_secs);
  }

  // battery, phone style: body filled to the charge level, percentage inside,
  // light over the filled part and dark over the empty part
  // Home carries the battery widget, so the status bar battery shows on the other pages only
  int x = 200 - MX;
  if (s.page != 0) {
  char pct[6];
  snprintf(pct, sizeof(pct), "%d", s.batt_pct);   // number only: the icon already says battery
  int bw = 24, bh = 12, bx = 200 - MX - 2 - bw, by = 3;
  int fw = (bw * s.batt_pct + 50) / 100;   // fill runs edge to edge, no inner gap
  if (fw > 0) d.fillRoundRect(bx, by, fw < 4 ? 4 : fw, bh, 3);
  d.drawRoundRect(bx, by, bw, bh, 3);
  d.fillRect(bx + bw, by + 4, 2, 4);
  int tw = textW(d, TEXT_SIZE_T, pct), tx = bx + (bw - tw) / 2 + 1;
  d.setTextSize(TEXT_SIZE_T);
  if (!d.drawTextSplit(tx, by + 3, pct, bx + fw)) {   // fallback: a halo keeps it readable
    paper(d); d.fillRect(tx - 1, by + 2, tw + 2, bh - 4); ink(d);
    text(d, TEXT_SIZE_T, tx, by + 3, pct);
  }
  x = bx - 2;
  if (s.charging) { x -= IC_BOLT_W + 3; d.drawXbm(x, 6, ic_bolt, IC_BOLT_W, IC_BOLT_H); }
  }

  // radios: an icon only for what is active. Phone linked = solid handset,
  // Bluetooth on but no phone = BT glyph, GPS on = pin (hollow while searching).
  if (s.phone) {
    x -= 7 + 7;
    d.fillRoundRect(x, 3, 7, 12, 2);
    paper(d); d.fillRect(x + 2, 12, 3, 1); ink(d);
  } else if (s.ble_on) {
    x -= 7 + IC_BT_W;
    d.drawXbm(x, 5, ic_bt, IC_BT_W, IC_BT_H);
  }
  if (s.gps == DASH_GPS_FIX || s.gps == DASH_GPS_SEARCH) {
    x -= 7 + 7;
    locPin(d, x, 4, s.gps == DASH_GPS_SEARCH);
  }
  // mesh signal: bars from the last packet's SNR, outlined when nothing heard yet
  x -= 7 + 11;
  int q = signalLevel(s);
  for (int b = 0; b < 4; b++) {
    int bh = 3 + b * 2, bx = x + b * 3, by = 13 - bh;
    if (b < q) d.fillRect(bx, by, 2, bh); else d.drawPixel(bx, 12);
  }
}

inline void largeTitle(DisplayDriver& d, const char* title, const char* sub1, const char* sub2) {
  ink(d);
  textFit(d, TEXT_SIZE_L, MX + 2, 23, 200 - 2 * MX - 4, title);
  int x = MX + 2;
  text(d, TEXT_SIZE_S, x, 41, sub1);
  if (sub2 && sub2[0]) {
    x += textW(d, TEXT_SIZE_S, sub1) + 4;
    d.fillRect(x, 44, 2, 2);   // middle dot
    textFit(d, TEXT_SIZE_S, x + 6, 41, 200 - MX - x - 6, sub2);
  }
}

inline void pageDots(DisplayDriver& d, const DashData& s) {
  ink(d);
  int sp = 9, x = 100 - (s.n_pages - 1) * sp / 2;
  for (int i = 0; i < s.n_pages; i++, x += sp) {
    if (i == s.page) d.fillCircle(x, 194, 2);
    else d.drawPixel(x, 194);
  }
}

// card frame + caption row; filled cards invert the colours (caller restores ink)
inline void card(DisplayDriver& d, int x, int y, int w, int h, bool filled, const uint8_t* icon, int iw, int ih, const char* caption) {
  ink(d);
  if (filled) { d.fillRoundRect(x, y, w, h, 10); paper(d); }
  else d.drawRoundRect(x, y, w, h, 10);
  int tx = x + 9;
  if (icon) { d.drawXbm(tx, y + 9 + (9 - ih) / 2, icon, iw, ih); tx += iw + 4; }
  text(d, TEXT_SIZE_S, tx, y + 9, caption);
}

// ring gauge (watch-style): dotted track, thick arc from 12 o'clock clockwise
inline void ring(DisplayDriver& d, int cx, int cy, int r, int pct) {
  ink(d);
  for (int a = 0; a < 360; a += 10) d.drawPixel(polarX(cx, r, a), polarY(cy, r, a));
  int end = pct * 360 / 100;
  int th = r < 12 ? 1 : 2;   // thinner stroke for small rings
  for (int a = 0; a <= end; a += 3) d.fillCircle(polarX(cx, r, a), polarY(cy, r, a), th);
}

// ------------------------------------------------------------- page 1: home
// dotted hairlines: the only separators on Home (spacing + dividers, no boxes)
inline void hdots(DisplayDriver& d, int x0, int x1, int y) { for (int x = x0; x <= x1; x += 2) d.drawPixel(x, y); }
inline void vdots(DisplayDriver& d, int x, int y0, int y1) { for (int y = y0; y <= y1; y += 2) d.drawPixel(x, y); }

// saved spot: 7x9 flag standing on (x, y), with a paper halo
inline void flag(DisplayDriver& d, int x, int y) {
  paper(d); d.fillRect(x - 1, y - 9, 9, 11); ink(d);
  d.fillRect(x, y - 8, 1, 9);
  d.fillRect(x + 1, y - 8, 5, 4);
}

// mini radar: own position in the centre, nodes as dots by bearing and distance.
// With a heading the disc turns so "up" is where the device faces and N marks north.
inline void miniRadar(DisplayDriver& d, int cx, int cy, int R, const DashData& s) {
  ink(d);
  const float rot = s.has_heading ? -s.heading : 0;
  d.drawCircle(cx, cy, R);
  for (int a = 0; a < 360; a += 12) d.drawPixel(polarX(cx, R / 2, a), polarY(cy, R / 2, a));
  for (int a = 0; a < 360; a += 90)   // cardinal ticks, turn with the heading
    d.drawLine(polarX(cx, R - 3, a + rot), polarY(cy, R - 3, a + rot), polarX(cx, R, a + rot), polarY(cy, R, a + rot));
  int nx = polarX(cx, R, rot), ny = polarY(cy, R, rot);   // north label on the rim
  paper(d); d.fillRect(nx - 4, ny - 4, 9, 9); ink(d);
  tinyC(d, nx, ny, "N");
  d.fillCircle(cx, cy, 1);
  float range = s.range_m > 0 ? s.range_m : 1000;
  for (int i = s.n_nodes - 1; i >= 0; i--) {
    float r = s.nodes[i].dist_m / range * (R - 5);
    if (r > R - 5) r = R - 5;
    if (r < 5) r = 5;
    float b = s.nodes[i].bearing + rot;
    int x = polarX(cx, r, b), y = polarY(cy, r, b);
    if (s.nodes[i].type == 2) d.fillRect(x - 2, y - 2, 5, 5); else d.fillCircle(x, y, 2);
  }
  if (s.has_pos && s.has_spot) {
    float r = s.spot_m / range * (R - 5);
    if (r > R - 5) r = R - 5;
    if (r < 5) r = 5;
    flag(d, polarX(cx, r, s.spot_brg + rot), polarY(cy, r, s.spot_brg + rot));
  }
}

inline void renderHome(DisplayDriver& d, const DashData& s) {
  char tmp[48];
  statusBar(d, s);

  // identity row: node name (small, never overflows) + date
  ink(d);
  int dw = s.date_str[0] ? textW(d, TEXT_SIZE_S, s.date_str) : 0;
  if (dw) text(d, TEXT_SIZE_S, 200 - MX - 2 - dw, 22, s.date_str);
  textFit(d, TEXT_SIZE_S, MX + 2, 22, 200 - 2 * MX - 4 - (dw ? dw + 10 : 0), s.name);

  // Home morphs with what is on: GPS on -> mini radar row; otherwise a taller messages card
  const bool radar = s.gps == DASH_GPS_FIX || s.gps == DASH_GPS_SEARCH;
  const int GAP = 7;
  const int Y1 = 36, H1 = radar ? 56 : 98, WM = 200 - 2 * MX;

  // ---- messages
  bool hot = s.unread > 0;
  if (hot) { ink(d); d.fillRoundRect(MX, Y1, WM, H1, 10); paper(d); }
  int cx0 = MX + (hot ? 9 : 2);
  d.drawXbm(cx0, Y1 + 7, ic_mail, IC_MAIL_W, IC_MAIL_H);
  text(d, TEXT_SIZE_S, cx0 + IC_MAIL_W + 5, Y1 + 6, hot ? "New messages" : "Messages");
  char age[8] = "";
  if (s.last_age >= 0) fmtAge(age, sizeof(age), s.last_age);
  int aw = age[0] ? textW(d, TEXT_SIZE_S, age) : 0;
  snprintf(tmp, sizeof(tmp), "%d", s.unread);
  text(d, TEXT_SIZE_XL, cx0, Y1 + 20, tmp);
  int sx = cx0 + 6 + textW(d, TEXT_SIZE_XL, tmp), sw = MX + WM - 9 - sx;
  if (s.alerts > 0) {
    snprintf(tmp, sizeof(tmp), "@%d", s.alerts);
    int pill_w = textW(d, TEXT_SIZE_S, tmp) + 10;
    int px = MX + WM - 8 - pill_w;
    if (hot) paper(d); else ink(d);
    d.fillRoundRect(px, Y1 + 5, pill_w, 13, 6);
    if (hot) ink(d); else paper(d);
    text(d, TEXT_SIZE_S, px + 5, Y1 + 7, tmp);
    if (hot) paper(d); else ink(d);
  } else if (aw) textR(d, TEXT_SIZE_S, MX + WM - 9, Y1 + 6, age);
  if (hot) {
    int room = (H1 - 38) / 10;           // preview lines (fine text) under the sender
    bool inline_more = s.n_senders > 1 && room < 3;
    int mw = 0;
    if (inline_more) {                   // short card: "+N" beside the sender
      snprintf(tmp, sizeof(tmp), "+%d", s.n_senders - 1);
      mw = textW(d, TEXT_SIZE_S, tmp) + 6;
      textR(d, TEXT_SIZE_S, MX + WM - 9, Y1 + 24, tmp);
    }
    textFit(d, TEXT_SIZE_M, sx, Y1 + 21, sw - mw, s.senders[0]);
    int maxl = s.n_senders > 1 && !inline_more ? (H1 - 53) / 10 : room;   // keep clear of the "+N more" line
    if (maxl < 1) maxl = 1;
    if (maxl > 6) maxl = 6;
    if (s.preview[0]) {
      int stt[6], ln[6];
      int n = wrapS(d, s.preview, sw, stt, ln, maxl, TEXT_SIZE_XS);
      for (int i = 0; i < n; i++) {
        char b[100]; int l = ln[i] < 99 ? ln[i] : 99; memcpy(b, s.preview + stt[i], l); b[l] = 0;
        bool more = i == n - 1 && stt[i] + ln[i] < (int)strlen(s.preview);
        textFit(d, TEXT_SIZE_XS, sx, Y1 + 37 + i * 10, sw, more ? s.preview + stt[i] : b);
      }
    }
    if (s.n_senders > 1 && !inline_more) {
      if (s.n_senders > 2) snprintf(tmp, sizeof(tmp), "+%d more", s.n_senders - 1);
      else snprintf(tmp, sizeof(tmp), "+ %s", s.senders[1]);
      textFit(d, TEXT_SIZE_S, sx, Y1 + H1 - 14, sw, tmp);
    }
  } else {
    text(d, TEXT_SIZE_M, sx, Y1 + 21, "All caught up");
    if (s.last_from[0]) {
      snprintf(tmp, sizeof(tmp), "Last: %s", s.last_from);
      textFit(d, TEXT_SIZE_S, sx, Y1 + 38, sw, tmp);
    }
  }
  ink(d);
  const int Y2 = Y1 + H1 + GAP, YB = 187, H2 = YB - Y2;
  if (!hot) hdots(d, MX + 2, 200 - MX - 2, Y2 - GAP / 2 - 1);

  if (radar) {
    // ---- GPS on: radar as large as the row allows, one fine caption under it
    const int CAP = 9, R = (H2 - CAP - 3) / 2, RW = 2 * R + 6;
    miniRadar(d, MX + 3 + R, Y2 + 1 + R, R, s);
    int ty = YB - CAP + 1;
    if (s.has_pos && s.n_nodes > 0) {
      fmtDist(tmp, sizeof(tmp), s.nodes[0].dist_m);
      char line[40]; snprintf(line, sizeof(line), "%s  %s", tmp, s.nodes[0].name);
      textFit(d, TEXT_SIZE_XS, MX + 2, ty, RW, line);
    } else if (s.has_pos) textFit(d, TEXT_SIZE_XS, MX + 2, ty, RW, "Nobody nearby");
    else { snprintf(tmp, sizeof(tmp), "Locating, %d sat", s.sats); textFit(d, TEXT_SIZE_XS, MX + 2, ty, RW, tmp); }

    const int X = MX + RW + GAP, W = 200 - MX - X, n = s.has_env ? 3 : 2;
    const int RH = H2 / n;
    vdots(d, X - GAP / 2 - 1, Y2 + 2, YB - 2);
    for (int i = 1; i < n; i++) hdots(d, X + 2, 200 - MX - 2, Y2 + i * RH);
    int y = Y2;
    // battery
    int cy = y + RH / 2;
    ring(d, X + 13, cy, 9, s.batt_pct);
    snprintf(tmp, sizeof(tmp), "%d%%", s.batt_pct);
    text(d, TEXT_SIZE_M, X + 28, cy - 6, tmp);
    if (s.charging) d.drawXbm(X + W - 7, cy - 5, ic_bolt, IC_BOLT_W, IC_BOLT_H);
    y += RH;
    // contacts heard in the last 24 h, out of all saved
    cy = y + RH / 2;
    d.drawXbm(X + 6, cy - IC_PEOPLE_H / 2, ic_people, IC_PEOPLE_W, IC_PEOPLE_H);
    snprintf(tmp, sizeof(tmp), "%d", s.active);
    text(d, TEXT_SIZE_M, X + 28, cy - 6, tmp);
    int ax2 = X + 30 + textW(d, TEXT_SIZE_M, tmp);
    snprintf(tmp, sizeof(tmp), "/%d", s.contacts);
    textFit(d, TEXT_SIZE_S, ax2, cy - 3, X + W - ax2, tmp);
    y += RH;
    if (s.has_env) {   // weather
      cy = y + RH / 2;
      static const uint8_t* wx[] = { ic_wx_sun, ic_wx_partly, ic_wx_cloud, ic_wx_rain, ic_wx_storm };
      d.drawXbm(X + 1, cy - 12, wx[s.wx], 24, 24);
      snprintf(tmp, sizeof(tmp), "%d", rnd(s.temp_c));
      text(d, TEXT_SIZE_M, X + 28, cy - 6, tmp);
      int dx = X + 30 + textW(d, TEXT_SIZE_M, tmp);
      degree(d, dx, cy - 7, 2);
      snprintf(tmp, sizeof(tmp), "%d%%", (int)(s.hum + 0.5f));
      textFit(d, TEXT_SIZE_S, dx + 8, cy - 3, X + W - dx - 8, tmp);
    }
  } else {
    // ---- widgets row: battery, contacts, weather (only with a sensor)
    const int nt = s.has_env ? 3 : 2, TW = (WM - GAP * (nt - 1)) / nt;
    for (int i = 1; i < nt; i++) vdots(d, MX + i * (TW + GAP) - GAP / 2 - 1, Y2 + 4, YB - 4);
    int t = MX;
    {   // battery ring with the percentage inside
      int rcx = t + 18, rcy = Y2 + H2 / 2;
      ring(d, rcx, rcy, 15, s.batt_pct);
      snprintf(tmp, sizeof(tmp), "%d", s.batt_pct);
      textC(d, TEXT_SIZE_S, rcx + 1, rcy - 5, tmp);
      int lx = rcx + 21;
      if (TW > 60) {
        text(d, TEXT_SIZE_S, lx, rcy - 12, s.charging ? "Charging" : "Battery");
        if (s.charging) d.drawXbm(lx, rcy + 3, ic_bolt, IC_BOLT_W, IC_BOLT_H);
        else { snprintf(tmp, sizeof(tmp), "%d%%", s.batt_pct); text(d, TEXT_SIZE_M, lx, rcy + 1, tmp); }
      } else if (s.charging) d.drawXbm(rcx - 2, rcy + 4, ic_bolt, IC_BOLT_W, IC_BOLT_H);
      t += TW + GAP;
    }
    {   // contacts heard in the last 24 h, out of all saved
      int cy = Y2 + H2 / 2;
      d.drawXbm(t + 6, cy - 11, ic_people, IC_PEOPLE_W, IC_PEOPLE_H);
      snprintf(tmp, sizeof(tmp), "%d", s.active);
      text(d, TEXT_SIZE_L, t + 23, cy - 14, tmp);
      int ax2 = t + 25 + textW(d, TEXT_SIZE_L, tmp);
      snprintf(tmp, sizeof(tmp), "/%d", s.contacts);
      textFit(d, TEXT_SIZE_S, ax2, cy - 7, t + TW - 2 - ax2, tmp);
      textFit(d, TEXT_SIZE_S, t + 6, cy + 6, TW - 8, nt == 2 ? "active today" : "active");
      t += TW + GAP;
    }
    if (s.has_env) {
      int cy = Y2 + H2 / 2;
      static const uint8_t* wx[] = { ic_wx_sun, ic_wx_partly, ic_wx_cloud, ic_wx_rain, ic_wx_storm };
      d.drawXbm(t + 1, cy - 18, wx[s.wx], 24, 24);
      snprintf(tmp, sizeof(tmp), "%d", rnd(s.temp_c));
      text(d, TEXT_SIZE_M, t + 29, cy - 13, tmp);
      degree(d, t + 31 + textW(d, TEXT_SIZE_M, tmp), cy - 14, 2);
      snprintf(tmp, sizeof(tmp), "%d%%", (int)(s.hum + 0.5f));
      text(d, TEXT_SIZE_S, t + 7, cy + 8, tmp);
    }
  }

  pageDots(d, s);
}

// ------------------------------------------------------------- page 2: radar
inline void nodeMarker(DisplayDriver& d, int x, int y, int idx, uint8_t type, bool hollow) {
  char n[2] = { (char)('1' + idx), 0 };
  if (hollow) { paper(d); d.fillCircle(x, y, 5); ink(d); d.drawCircle(x, y, 5); }
  else {
    ink(d);
    if (type == 2) d.fillRoundRect(x - 5, y - 5, 11, 11, 3);   // repeater
    else d.fillCircle(x, y, 5);
    paper(d);
  }
  tinyC(d, x, y, n);
  ink(d);
}

inline void renderRadar(DisplayDriver& d, const DashData& s) {
  char tmp[24], sub[32], rs[12];
  statusBar(d, s);
  // compact header: title left, GPS state and range right, all on one line
  ink(d);
  text(d, TEXT_SIZE_L, MX + 2, 22, "Nearby");
  if (s.gps == DASH_GPS_NONE) strcpy(sub, "No GPS");
  else if (s.gps == DASH_GPS_OFF) strcpy(sub, "GPS off");
  else if (s.has_pos) { fmtDist(rs, sizeof(rs), s.range_m); snprintf(sub, sizeof(sub), "%d sat  -  %s", s.sats, rs); }
  else snprintf(sub, sizeof(sub), "%d sat", s.sats);
  textR(d, TEXT_SIZE_XS, 200 - MX - 2, 25, sub);

  // radar as big as the space allows; the list keeps a narrow right column
  const int R = 62, cx = MX + R + 1, cy = 110;
  // the list column fits five rows, four with the own-position block, and the spot takes one
  const bool spot = s.has_pos && s.has_spot;
  const int rows = (s.has_pos ? 4 : 5) - (spot ? 1 : 0);
  const int nn = s.n_nodes < rows ? s.n_nodes : rows;
  const float rot = s.has_heading ? -s.heading : 0;   // heading up when known, north up otherwise
  ink(d);
  d.drawCircle(cx, cy, R);
  for (int a = 0; a < 360; a += 6) d.drawPixel(polarX(cx, R / 2, a), polarY(cy, R / 2, a));
  for (int a = 0; a < 360; a += 30) {   // bezel ticks, longer on cardinals
    int l = (a % 90 == 0) ? 5 : 2;
    d.drawLine(polarX(cx, R - l, a + rot), polarY(cy, R - l, a + rot), polarX(cx, R, a + rot), polarY(cy, R, a + rot));
  }
  if (s.has_pos && s.n_nodes > 0) {   // sonar sweep: 25% dithered wedge trailing towards the nearest node
    float lead = s.nodes[0].bearing + rot;
    float ax = fsin(lead - 45), ay = -fcos(lead - 45), bx = fsin(lead), by = -fcos(lead);
    for (int y = -R + 1; y < R; y++) {
      for (int x = -R + 1; x < R; x++) {
        if (((x + cx) | (y + cy)) & 1) continue;
        if (x * x + y * y >= (R - 1) * (R - 1)) continue;
        if (ax * y - ay * x >= 0 && x * by - y * bx >= 0) d.drawPixel(cx + x, cy + y);
      }
    }
    d.drawLine(cx, cy, polarX(cx, R - 1, lead), polarY(cy, R - 1, lead));
  }
  // north: black badge on the rim, it moves around the bezel as the device turns
  int nx = polarX(cx, R, rot), ny = polarY(cy, R, rot);
  ink(d); d.fillCircle(nx, ny, 5); paper(d);
  tinyC(d, nx, ny, "N"); ink(d);
  if (s.has_heading) {   // fixed notch at the top: the way the device faces
    d.drawLine(cx - 3, cy - R - 4, cx, cy - R - 1); d.drawLine(cx, cy - R - 1, cx + 3, cy - R - 4);
  }

  if (!s.has_pos) {
    d.drawCircle(cx, cy, 3);
    const char* msg = s.gps == DASH_GPS_SEARCH ? "Finding you" : "No position";
    int mw = textW(d, TEXT_SIZE_S, msg);
    paper(d); d.fillRect(cx - mw / 2 - 3, cy + 10, mw + 6, 12); ink(d);
    textC(d, TEXT_SIZE_S, cx, cy + 12, msg);
  } else {
    d.fillCircle(cx, cy, 2);
    d.drawCircle(cx, cy, 5);
    for (int i = nn - 1; i >= 0; i--) {   // nearest drawn last, on top
      const DashNode& n = s.nodes[i];
      float r = n.dist_m / s.range_m * (R - 8);
      bool out = r > R - 8;
      if (out) r = R;
      if (r < 11) r = 11;   // keep clear of the "you" marker
      float b = n.bearing + rot;
      nodeMarker(d, polarX(cx, r, b), polarY(cy, r, b), i, n.type, out);
    }
    if (spot) {
      float r = s.spot_m / s.range_m * (R - 8);
      if (r > R - 8) r = R - 8;
      if (r < 11) r = 11;
      flag(d, polarX(cx, r, s.spot_brg + rot), polarY(cy, r, s.spot_brg + rot));
    }
  }

  // list: fine text in a narrow column
  const int lx = cx + R + 7, lw = 200 - MX - lx;
  int y0 = 44;
  if (spot) {
    flag(d, lx + 2, y0 + 9);
    fmtDist(tmp, sizeof(tmp), s.spot_m);
    textFit(d, TEXT_SIZE_S, lx + 14, y0 + 1, lw - 14, tmp);
    text(d, TEXT_SIZE_XS, lx, y0 + 14, "Spot");
    y0 += 24;
  }
  if (nn == 0) {
    text(d, TEXT_SIZE_XS, lx, y0 + 2, "No nodes");
    text(d, TEXT_SIZE_XS, lx, y0 + 12, "located");
  }
  for (int i = 0, y = y0; i < nn; i++, y += 24) {
    const DashNode& n = s.nodes[i];
    char k[2] = { (char)('1' + i), 0 };
    ink(d);
    if (n.type == 2) d.fillRoundRect(lx, y, 11, 11, 3); else d.fillCircle(lx + 5, y + 5, 5);
    paper(d); tinyC(d, lx + 5, y + 5, k); ink(d);
    fmtDist(tmp, sizeof(tmp), n.dist_m);
    textFit(d, TEXT_SIZE_S, lx + 14, y + 1, lw - 14, tmp);
    textFit(d, TEXT_SIZE_XS, lx, y + 14, lw, n.name);
  }
  if (s.has_pos) {   // own position, readable in an emergency
    hdots(d, lx, 200 - MX, 150);
    text(d, TEXT_SIZE_XS, lx, 155, "You");
    snprintf(tmp, sizeof(tmp), "%.4f", s.lat); textFit(d, TEXT_SIZE_XS, lx, 165, lw, tmp);
    snprintf(tmp, sizeof(tmp), "%.4f", s.lon); textFit(d, TEXT_SIZE_XS, lx, 175, lw, tmp);
  }

  pageDots(d, s);
}

// ------------------------------------------------------------- overlays
// 50% dither over the current frame, like a dimmed backdrop
inline void dim(DisplayDriver& d) {
  paper(d);
  d.fillDither(0, 0, d.width(), d.height());
  ink(d);
}

// ---- menu glyphs: ~15x15, procedural (no bitmaps), drawn in fg on bg so a selected tile can invert them
inline bool& glyphInv() { static bool v = false; return v; }
inline void gF(DisplayDriver& d) { if (glyphInv()) paper(d); else ink(d); }
inline void gB(DisplayDriver& d) { if (glyphInv()) ink(d); else paper(d); }

inline void glyph(DisplayDriver& d, uint8_t id, int cx, int cy) {
  gF(d);
  switch (id) {
    case DI_CHECK:
      for (int k = 0; k < 2; k++) { d.drawLine(cx - 6, cy + k, cx - 2, cy + 4 + k); d.drawLine(cx - 2, cy + 4 + k, cx + 6, cy - 4 + k); }
      break;
    case DI_BUZZ:
      d.drawRoundRect(cx - 3, cy - 6, 7, 12, 2);
      d.drawLine(cx - 7, cy - 3, cx - 5, cy - 1); d.drawLine(cx - 5, cy - 1, cx - 7, cy + 1); d.drawLine(cx - 7, cy + 1, cx - 5, cy + 3);
      d.drawLine(cx + 7, cy - 3, cx + 5, cy - 1); d.drawLine(cx + 5, cy - 1, cx + 7, cy + 1); d.drawLine(cx + 7, cy + 1, cx + 5, cy + 3);
      break;
    case DI_ADVERT:   // broadcast: dot and two arcs each side
      d.fillCircle(cx, cy, 2);
      for (int r = 5; r <= 8; r += 3) for (int a = -40; a <= 40; a += 8) {
        d.drawPixel(polarX(cx, r, 90 + a), polarY(cy, r, 90 + a)); d.drawPixel(polarX(cx, r, 270 + a), polarY(cy, r, 270 + a));
      }
      break;
    case DI_PAIR:
      d.fillRect(cx + 4, cy - 6, 5, 1); d.fillRect(cx + 6, cy - 8, 1, 5);
      // fall through: Bluetooth rune
    case DI_BT:
      d.drawLine(cx - 1, cy - 7, cx - 1, cy + 7);
      d.drawLine(cx - 1, cy - 7, cx + 3, cy - 3); d.drawLine(cx + 3, cy - 3, cx - 4, cy + 4);
      d.drawLine(cx - 1, cy + 7, cx + 3, cy + 3); d.drawLine(cx + 3, cy + 3, cx - 4, cy - 4);
      break;
    case DI_QR:
      d.drawRect(cx - 7, cy - 7, 6, 6); d.drawRect(cx + 2, cy - 7, 6, 6); d.drawRect(cx - 7, cy + 2, 6, 6);
      d.fillRect(cx - 5, cy - 5, 2, 2); d.fillRect(cx + 4, cy - 5, 2, 2); d.fillRect(cx - 5, cy + 4, 2, 2);
      d.fillRect(cx + 2, cy + 2, 2, 2); d.fillRect(cx + 5, cy + 5, 3, 3); d.fillRect(cx + 5, cy + 2, 1, 2);
      break;
    case DI_GEAR:
      for (int a = 0; a < 360; a += 45) d.fillCircle(polarX(cx, 6, a), polarY(cy, 6, a), 1);
      d.fillCircle(cx, cy, 5); gB(d); d.fillCircle(cx, cy, 2);
      break;
    case DI_REFRESH:
      for (int a = 40; a <= 330; a += 6) d.drawPixel(polarX(cx, 6, a), polarY(cy, 6, a));
      for (int a = 40; a <= 330; a += 6) d.drawPixel(polarX(cx, 5, a), polarY(cy, 5, a));
      d.fillRect(polarX(cx, 6, 40) - 3, polarY(cy, 6, 40) - 1, 4, 2); d.fillRect(polarX(cx, 6, 40), polarY(cy, 6, 40) - 1, 2, 4);
      break;
    case DI_SLEEP:   // crescent moon
      d.fillCircle(cx, cy, 6); gB(d); d.fillCircle(cx + 4, cy - 3, 5);
      break;
    case DI_MAIL:
      d.drawRect(cx - 7, cy - 5, 15, 11);
      d.drawLine(cx - 7, cy - 5, cx, cy + 1); d.drawLine(cx, cy + 1, cx + 7, cy - 5);
      break;
    case DI_LIGHT:   // bulb
      d.drawCircle(cx, cy - 2, 5);
      d.fillRect(cx - 2, cy + 4, 5, 1); d.fillRect(cx - 2, cy + 6, 5, 1); d.fillRect(cx - 1, cy + 8, 3, 1);
      d.drawPixel(cx - 1, cy - 4); d.drawPixel(cx - 2, cy - 3);
      break;
    case DI_NAV:   // tap: dot with ripples
      d.fillCircle(cx, cy, 2); d.drawCircle(cx, cy, 5);
      for (int a = 0; a < 360; a += 30) d.drawPixel(polarX(cx, 8, a), polarY(cy, 8, a));
      break;
    case DI_GPS:   // map pin
      d.fillCircle(cx, cy - 3, 5);
      d.drawLine(cx - 4, cy, cx, cy + 7); d.drawLine(cx + 4, cy, cx, cy + 7);
      d.fillRect(cx - 3, cy, 7, 2); d.fillRect(cx - 2, cy + 2, 5, 2); d.fillRect(cx - 1, cy + 4, 3, 2);
      gB(d); d.fillCircle(cx, cy - 3, 2);
      break;
    case DI_SOUND:
      d.fillRect(cx - 7, cy - 2, 3, 5);
      for (int k = 0; k < 4; k++) d.drawLine(cx - 4 + k, cy - 2 - k, cx - 4 + k, cy + 2 + k);
      for (int a = 50; a <= 130; a += 10) { d.drawPixel(polarX(cx, 4, a), polarY(cy, 4, a)); d.drawPixel(polarX(cx, 7, a), polarY(cy, 7, a)); }
      break;
    case DI_ZOOM:
      d.drawCircle(cx - 2, cy - 2, 5); d.drawCircle(cx - 2, cy - 2, 4);
      for (int k = 0; k < 2; k++) d.drawLine(cx + 2 + k, cy + 2, cx + 6 + k, cy + 6);
      d.fillRect(cx - 4, cy - 2, 5, 1); d.fillRect(cx - 2, cy - 4, 1, 5);
      break;
    case DI_CHAT:
      d.drawRoundRect(cx - 7, cy - 6, 15, 10, 3);
      d.drawLine(cx - 4, cy + 3, cx - 5, cy + 7); d.drawLine(cx - 5, cy + 7, cx, cy + 3);
      for (int k = -1; k <= 1; k++) d.fillRect(cx + k * 4, cy - 1, 2, 1);
      break;
    case DI_SCAN:   // mini sonar
      d.drawCircle(cx, cy, 7);
      for (int a = 0; a < 360; a += 30) d.drawPixel(polarX(cx, 4, a), polarY(cy, 4, a));
      d.drawLine(cx, cy, polarX(cx, 6, 45), polarY(cy, 6, 45)); d.fillCircle(cx, cy, 1);
      d.fillCircle(polarX(cx, 4, 200), polarY(cy, 4, 200), 1);
      break;
    case DI_SOS:   // warning triangle
      d.drawLine(cx, cy - 7, cx - 8, cy + 6); d.drawLine(cx, cy - 7, cx + 8, cy + 6); d.drawLine(cx - 8, cy + 6, cx + 8, cy + 6);
      d.drawLine(cx, cy - 6, cx - 7, cy + 5); d.drawLine(cx, cy - 6, cx + 7, cy + 5);
      d.fillRect(cx, cy - 3, 1, 5); d.fillRect(cx, cy + 4, 1, 1);
      break;
    case DI_FLAG:
      d.fillRect(cx - 4, cy - 7, 2, 15); d.fillRect(cx - 2, cy - 7, 8, 7);
      break;
    case DI_PEOPLE:
      d.fillCircle(cx - 3, cy - 4, 3); d.fillRoundRect(cx - 8, cy + 1, 11, 6, 3);
      d.drawCircle(cx + 4, cy - 4, 2); d.drawLine(cx + 5, cy + 1, cx + 7, cy + 3); d.drawLine(cx + 7, cy + 3, cx + 7, cy + 6);
      break;
    case DI_ALARM:   // clock with two bells
      d.drawCircle(cx, cy + 1, 6);
      d.fillCircle(cx - 5, cy - 5, 2); d.fillCircle(cx + 5, cy - 5, 2);
      d.fillRect(cx, cy - 2, 1, 4); d.fillRect(cx, cy + 1, 4, 1);
      break;
    case DI_BATT:
      d.drawRoundRect(cx - 8, cy - 4, 14, 9, 2); d.fillRect(cx + 6, cy - 1, 2, 3); d.fillRect(cx - 6, cy - 2, 4, 5);
      break;
    default: break;
  }
  gF(d);
}

// icon for a screen-supplied action label (primary/secondary actions)
inline uint8_t iconFor(const char* l) {
  if (!l) return DI_NONE;
  if (!strncmp(l, "Mark", 4) || !strncmp(l, "Close", 5)) return DI_CHECK;
  if (!strncmp(l, "Send buzz", 9)) return DI_BUZZ;
  if (!strncmp(l, "Radar", 5)) return DI_ZOOM;
  if (!strncmp(l, "Scan", 4)) return DI_SCAN;
  if (!strncmp(l, "Open", 4) || !strncmp(l, "Quick", 5) || !strncmp(l, "Write", 5)) return DI_CHAT;
  if (!strncmp(l, "Save spot", 9) || !strncmp(l, "Clear spot", 10)) return DI_FLAG;
  if (!strncmp(l, "Share", 5)) return DI_GPS;
  if (!strncmp(l, "Pair", 4)) return DI_PAIR;
  if (!strncmp(l, "Bluetooth", 9)) return DI_BT;
  return DI_NONE;
}

// sheet frame over the dimmed screen; returns its top
inline int sheet(DisplayDriver& d, int h, const char* title) {
  int x = MX, w = 200 - 2 * MX, y = 200 - MX - h;
  dim(d);
  paper(d); d.fillRoundRect(x - 1, y - 1, w + 2, h + 2, 14);
  ink(d); d.drawRoundRect(x, y, w, h, 13);
  if (textW(d, TEXT_SIZE_R, title) <= w - 20) textC(d, TEXT_SIZE_R, 100, y + 6, title);
  else textFit(d, TEXT_SIZE_R, x + 10, y + 6, w - 20, title);
  return y;
}

// switch: pill with a knob, filled when on
inline void ctlSwitch(DisplayDriver& d, int x, int y, bool on) {
  gF(d);
  if (on) { d.fillRoundRect(x, y, 22, 12, 6); gB(d); d.fillCircle(x + 16, y + 6, 4); }
  else { d.drawRoundRect(x, y, 22, 12, 6); d.fillCircle(x + 6, y + 6, 3); }
  gF(d);
}
// segmented level: n cells, cell i filled, the others outlined
inline void ctlSeg(DisplayDriver& d, int x, int y, int w, int n, int i) {
  gF(d);
  if (n < 1) return;
  int cw = (w - (n - 1) * 3) / n;
  for (int k = 0; k < n; k++) {
    int cx = x + k * (cw + 3);
    if (k == i) d.fillRoundRect(cx, y, cw, 6, 3); else d.drawRoundRect(cx, y, cw, 6, 3);
  }
}

// actions: square icon tiles, 4 per row, no title; the selected one is solid and its full label sits below
inline void renderActions(DisplayDriver& d, const DashMenu& m) {
  const int COLS = 4, G = 2, PAD = 4;
  const int TW = (200 - 2 * MX - 2 * PAD - (COLS - 1) * G) / COLS, TH = TW;
  const int rows = (m.n + COLS - 1) / COLS;
  const int h = PAD + rows * (TH + G) - G + 21;
  int x = MX, w = 200 - 2 * MX, y = 200 - MX - h;
  dim(d);
  paper(d); d.fillRoundRect(x - 1, y - 1, w + 2, h + 2, 14);
  ink(d); d.drawRoundRect(x, y, w, h, 13);
  int y0 = y + PAD;
  for (int i = 0; i < m.n; i++) {
    int tx = MX + PAD + (i % COLS) * (TW + G), ty = y0 + (i / COLS) * (TH + G);
    bool sel = i == m.sel;
    ink(d);
    if (sel) d.fillRoundRect(tx, ty, TW, TH, 9);
    else d.drawRoundRect(tx, ty, TW, TH, 9);
    glyphInv() = sel;
    glyph(d, m.icon[i], tx + TW / 2, ty + 14);
    gF(d);
    char lb[24];   // tile shows the noun ("Send buzz" -> "Buzz"), the footer the full label
    const char* src = m.label[i] ? m.label[i] : "";
    if (!strncmp(src, "Send ", 5) || !strncmp(src, "Open ", 5)) src += 5;
    if (!strncmp(src, "Mark ", 5)) src = "Read";
    if (!strcmp(src, "Bluetooth")) src = "BT";
    if (!strcmp(src, "Messages")) src = "Chats";
    if (!strcmp(src, "Close chat")) src = "Close";
    if (!strcmp(src, "Newest message")) src = "Newest";
    if (!strcmp(src, "Contacts")) src = "People";
    if (!strcmp(src, "Quick reply")) src = "Reply";
    if (!strcmp(src, "Write message")) src = "Write";
    if (!strcmp(src, "Share location")) src = "Share";
    if (!strcmp(src, "Save spot")) src = "Save";
    if (!strcmp(src, "Clear spot")) src = "Clear";
    if (!strcmp(src, "Scan repeaters")) src = "Scan";
    if (!strcmp(src, "Radar zoom")) src = "Zoom";
    snprintf(lb, sizeof(lb), "%s", src);
    if (lb[0] >= 'a' && lb[0] <= 'z') lb[0] -= 32;
    if (textW(d, TEXT_SIZE_T, lb) <= TW - 4) textC(d, TEXT_SIZE_T, tx + TW / 2, ty + TH - 14, lb);
    else textFit(d, TEXT_SIZE_T, tx + 2, ty + TH - 14, TW - 4, lb);
    if (m.value[i] && !sel) d.fillCircle(tx + TW - 6, ty + 6, 2);   // has a state: shown below when selected
    glyphInv() = false;
  }
  ink(d);
  char foot[48];
  int sel = m.sel >= 0 && m.sel < m.n ? m.sel : 0;
  const char* fl = m.n > 0 && m.label[sel] ? m.label[sel] : "";
  if (m.value[sel]) snprintf(foot, sizeof(foot), "%s: %s", fl, m.value[sel]);
  else snprintf(foot, sizeof(foot), "%s", fl);
  int fy = y + h - 15;   // same size as the settings footer
  if (textW(d, TEXT_SIZE_XS, foot) <= w - 16) textC(d, TEXT_SIZE_XS, 100, fy, foot);
  else textFit(d, TEXT_SIZE_XS, x + 8, fy, w - 16, foot);
}

// settings: control tiles (2 per row), switch or segmented level, selected tile inverted.
// Three rows fit; with more tiles the window follows the selection and the title shows the position.
inline void renderControls(DisplayDriver& d, const DashMenu& m) {
  const int COLS = 2, G = 5, PAD = 6, TH = 44;
  const int total = (m.n + COLS - 1) / COLS, rows = total > 3 ? 3 : total;
  int first = m.sel / COLS - (rows - 1);   // keep the selected row visible
  if (first < 0) first = 0;
  const int TW = (200 - 2 * MX - 2 * PAD - (COLS - 1) * G) / COLS;
  const int h = 22 + rows * (TH + G) - G + 20;
  int sy = sheet(d, h, m.title), y0 = sy + 22;
  if (total > rows) {
    char pos[8];
    snprintf(pos, sizeof(pos), "%d/%d", m.sel + 1, m.n);
    textR(d, TEXT_SIZE_XS, 200 - MX - 12, sy + 8, pos);
  }
  for (int i = first * COLS; i < m.n && i < (first + rows) * COLS; i++) {
    int tx = MX + PAD + (i % COLS) * (TW + G), ty = y0 + (i / COLS - first) * (TH + G);
    bool sel = i == m.sel;
    ink(d);
    if (sel) d.fillRoundRect(tx, ty, TW, TH, 9); else d.drawRoundRect(tx, ty, TW, TH, 9);
    glyphInv() = sel;
    glyph(d, m.icon[i], tx + 12, ty + 12);
    gF(d);
    textFit(d, TEXT_SIZE_R, tx + 24, ty + 7, TW - 28, m.label[i]);
    if (m.ctl[i] == DC_SWITCH) {
      if (m.value[i]) textFit(d, TEXT_SIZE_XS, tx + 7, ty + TH - 16, TW - 36, m.value[i]);
      ctlSwitch(d, tx + TW - 28, ty + TH - 18, m.seg_i[i] != 0);
    } else if (m.ctl[i] == DC_SEG) {
      if (m.value[i]) textFit(d, TEXT_SIZE_XS, tx + 7, ty + 22, TW - 12, m.value[i]);
      if (sel && m.edit) {   // editing: arrows either side of the level bar
        d.drawLine(tx + 7, ty + TH - 8, tx + 10, ty + TH - 11); d.drawLine(tx + 7, ty + TH - 8, tx + 10, ty + TH - 5);
        d.drawLine(tx + TW - 8, ty + TH - 8, tx + TW - 11, ty + TH - 11); d.drawLine(tx + TW - 8, ty + TH - 8, tx + TW - 11, ty + TH - 5);
        ctlSeg(d, tx + 14, ty + TH - 11, TW - 28, m.seg_n[i], m.seg_i[i]);
      } else ctlSeg(d, tx + 7, ty + TH - 11, TW - 14, m.seg_n[i], m.seg_i[i]);
    } else if (m.value[i]) textFit(d, TEXT_SIZE_XS, tx + 7, ty + TH - 14, TW - 12, m.value[i]);
    glyphInv() = false;
  }
  ink(d);
  textC(d, TEXT_SIZE_XS, 100, 200 - MX - 14, m.edit ? "Click: next   2x: undo   Hold: save" : "Click: next   2x: back   Hold: select");
}

inline void renderMenu(DisplayDriver& d, const DashMenu& m) {
  if (m.controls) renderControls(d, m); else renderActions(d, m);
}

// HUD toast, centred
inline void renderToast(DisplayDriver& d, const char* msg) {
  int w = textW(d, TEXT_SIZE_M, msg) + 28, h = 30;
  if (w > 184) w = 184;
  int x = 100 - w / 2, y = 85;
  paper(d); d.fillRoundRect(x - 3, y - 3, w + 6, h + 6, 17);
  ink(d); d.fillRoundRect(x, y, w, h, 15);
  paper(d);
  textC(d, TEXT_SIZE_M, 100, y + 10, msg);
  ink(d);
}

// ------------------------------------------------------------- hibernation screen
struct DashSleep {
  const char* name;
  int batt_pct;
  bool low_batt;       // shut down because the battery is empty
  char time_str[6];
};

// sleeping ghost; (cx, hy) = centre of the head circle. frame: 0 awake, 1 drowsy, 2 asleep
inline void sleepyGhost(DisplayDriver& d, int cx, int hy, int frame) {
  const int R = 28, BH = 30;
  // body: ink silhouette, then paper interior -> 3 px outline
  ink(d);
  d.fillCircle(cx, hy, R);
  d.fillRect(cx - R, hy, 2 * R + 1, BH);
  for (int i = 0; i < 4; i++) d.fillCircle(cx - 21 + i * 14, hy + BH, 7);
  paper(d);
  d.fillCircle(cx, hy, R - 3);
  d.fillRect(cx - R + 3, hy, 2 * R - 5, BH);
  for (int i = 0; i < 4; i++) d.fillCircle(cx - 21 + i * 14, hy + BH, 4);

  ink(d);   // face
  int ex[2] = { cx - 10, cx + 10 }, ey = hy + 6;
  for (int i = 0; i < 2; i++) {
    if (frame == 0) {            // open
      d.fillCircle(ex[i], ey, 3);
      paper(d); d.drawPixel(ex[i] - 1, ey - 1); ink(d);
    } else if (frame == 1) {     // half closed
      d.fillCircle(ex[i], ey, 3);
      paper(d); d.fillRect(ex[i] - 3, ey - 3, 7, 3); ink(d);
      d.fillRect(ex[i] - 4, ey - 1, 9, 1);
    } else {                     // closed: smiling arc
      d.drawPixel(ex[i] - 3, ey - 1); d.drawPixel(ex[i] + 3, ey - 1);
      d.fillRect(ex[i] - 2, ey, 5, 1);
    }
  }
  int my = hy + 15;
  if (frame == 1) d.drawCircle(cx, my, 3);                        // yawn
  else if (frame == 0) d.fillRect(cx - 2, my, 5, 1);
  else { d.drawPixel(cx - 1, my); d.drawPixel(cx, my + 1); d.drawPixel(cx + 1, my); }
  for (int i = 0; i < 2; i++)    // blush
    for (int k = 0; k < 3; k++) d.drawPixel(cx + (i ? 16 : -20) + k * 2, hy + 12);
}

// frame 0: awake, 1: drowsy, 2: asleep (final image left on the panel while powered off)
inline void renderSleep(DisplayDriver& d, const DashSleep& s, int frame) {
  const int cx = 100, hy = 68;
  sleepyGhost(d, cx, hy, frame);
  ink(d);
  if (frame >= 1) {   // floating Zzz, growing with each frame
    text(d, TEXT_SIZE_S, cx + 52, hy - 8, "z");
    if (frame == 2) {
      text(d, TEXT_SIZE_M, cx + 62, hy - 26, "z");
      text(d, TEXT_SIZE_L, cx + 74, hy - 48, "Z");
    }
  }

  textC(d, TEXT_SIZE_L, 100, 116, s.name);
  textC(d, TEXT_SIZE_M, 100, 136, frame < 2 ? "Going to sleep..." : (s.low_batt ? "Battery empty" : "Sleeping"));
  if (frame == 2) {
    const char* hint = s.low_batt ? "Charge, then press to wake" : "Press the button to wake";
    int w = textW(d, TEXT_SIZE_S, hint) + 20;
    d.drawRoundRect(100 - w / 2, 156, w, 20, 10);
    textC(d, TEXT_SIZE_S, 100, 162, hint);
    char tmp[24];
    if (s.time_str[0]) snprintf(tmp, sizeof(tmp), "Since %s  -  %d%%", s.time_str, s.batt_pct);
    else snprintf(tmp, sizeof(tmp), "Battery %d%%", s.batt_pct);
    textC(d, TEXT_SIZE_S, 100, 184, tmp);
  }
}

}  // namespace dash
