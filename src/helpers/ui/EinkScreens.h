#pragma once

// Extra 200x200 e-ink screens in the dashboard style (EinkDashboard.h):
// chat feed, mesh/radio info, device info, Bluetooth pairing and contact QR.
// Pure drawing code; callers fill the structs, so everything also renders on a host.

#include <stdlib.h>
#include "EinkDashboard.h"

#ifndef UI_FEED_TEXT
  #define UI_FEED_TEXT 140
#endif

enum FeedKind : uint8_t { FEED_DM, FEED_CHANNEL, FEED_PING, FEED_BUZZ };

struct FeedItem {
  uint32_t ts;
  FeedKind kind;
  bool unread;
  uint8_t hops;                 // 0xFF = direct
  bool mine;                    // sent from this device
  int8_t ch;                    // channel index, -1 for contacts (or unknown)
  uint8_t key[6];               // contact's public key prefix; names are not unique
  char from[24];                // contact, or sender parsed from a channel message
  char chan[20];                // channel name, "" for direct messages
  char text[UI_FEED_TEXT];
};

struct DashChan { char name[20]; int unread; };

struct DashContact { char name[24]; char info[32]; char dist[12]; bool fav; };

struct DashRepeater { char name[20]; float snr; };

struct DashMesh {
  float freq, bw; uint8_t sf, cr; int tx_dbm;
  int noise_floor, last_rssi; float last_snr;
  DashRepeater rep[3]; int n_rep;
  bool scanning;
};

struct DashDevice {
  char name[32];
  int batt_mv, batt_pct; bool charging;
  uint8_t ble;                  // 0 off, 1 waiting for phone, 2 connected
  uint32_t pin;
  int contacts, max_contacts;
  int hours_left;               // estimate from the measured drain, -1 = unknown
  uint32_t uptime_s;
  bool ext_storage;
  const char* version;
  const char* model;            // e.g. "T-Echo Plus"
};

namespace dash {

// ------------------------------------------------------------- helpers
// UTF-8 -> ASCII for the e-ink fonts: Latin-1 letters lose their accent (a, n, u...), others become '?'
inline void latinize(char* dest, const char* src, size_t sz) {
  static const char map[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";   // U+00C0..U+00FF
  size_t j = 0;
  for (size_t i = 0; src[i] && j + 1 < sz; i++) {
    unsigned char c = (unsigned char)src[i];
    if (c < 0x80) { if (c >= 32 || c == '\n') dest[j++] = c; continue; }
    unsigned char c2 = (unsigned char)src[i + 1];
    if (c == 0xC3 && c2 >= 0x80 && c2 <= 0xBF) { dest[j++] = map[c2 - 0x80]; i++; continue; }
    if (c == 0xC2 && (c2 == 0xBF || c2 == 0xA1)) { i++; continue; }   // inverted ? and !
    dest[j++] = '?';
    while ((src[i + 1] & 0xC0) == 0x80) i++;   // skip the rest of the sequence
  }
  dest[j] = 0;
}

// position in "Location: lat,lon ..." and "SOS! ... at lat,lon"; out in 1e-6 degrees
inline bool parseLoc(const char* t, int32_t& lat, int32_t& lon) {
  const char* p = NULL;
  if (!strncmp(t, "Location: ", 10)) p = t + 10;
  else if (!strncmp(t, "SOS!", 4)) {   // last " at ": the name may contain one too
    for (const char* q = t; (q = strstr(q, " at ")) != NULL; q += 4) p = q + 4;
  }
  if (!p) return false;
  char* e;
  double a = strtod(p, &e);
  if (e == p || *e != ',') return false;
  p = e + 1;
  double b = strtod(p, &e);
  if (e == p || !(a >= -90 && a <= 90) || !(b >= -180 && b <= 180) || (a == 0 && b == 0)) return false;
  lat = (int32_t)(a * 1e6); lon = (int32_t)(b * 1e6);
  return true;
}
inline bool isLiveLoc(const char* t) { return !strncmp(t, "Location: ", 10) && strstr(t, "(live") != NULL; }

inline void latinizeItem(FeedItem& out, const FeedItem& in) {
  out = in;
  latinize(out.from, in.from, sizeof(out.from));
  latinize(out.chan, in.chan, sizeof(out.chan));
  latinize(out.text, in.text, sizeof(out.text));
}
inline void fmtAge(char* buf, size_t sz, uint32_t now, uint32_t ts) {
  uint32_t s = now > ts ? now - ts : 0;
  if (s < 60) snprintf(buf, sz, "now");
  else if (s < 3600) snprintf(buf, sz, "%um", (unsigned)(s / 60));
  else if (s < 86400) snprintf(buf, sz, "%uh", (unsigned)(s / 3600));
  else snprintf(buf, sz, "%ud", (unsigned)(s / 86400));
}

// word wrap into at most max_lines; returns line count. starts/lens index into s.
inline int wrap(DisplayDriver& d, int size, const char* s, int width, int* starts, int* lens, int max_lines) {
  d.setTextSize(size);
  int n = 0, len = strlen(s), i = 0;
  char buf[UI_FEED_TEXT + 1];
  if (max_lines > 10) max_lines = 10;   // callers pass int[10] arrays
  while (i < len && n < max_lines) {
    while (s[i] == ' ') i++;
    if (i >= len) break;
    int best = -1, j = i;
    while (j < len && s[j] != '\n') {
      int k = j;
      while (k < len && s[k] != ' ' && s[k] != '\n') k++;
      int w = k - i;
      if (w > (int)sizeof(buf) - 1) w = sizeof(buf) - 1;
      memcpy(buf, s + i, w); buf[w] = 0;
      if (d.getTextWidth(buf) > width) break;
      best = k; j = k;
      while (j < len && s[j] == ' ') j++;
    }
    if (best < 0) {   // single word wider than the line: hard split
      int k = i + 1;
      for (; k < len; k++) {
        int w = k + 1 - i; memcpy(buf, s + i, w); buf[w] = 0;
        if (d.getTextWidth(buf) > width) break;
      }
      best = k;
    }
    starts[n] = i; lens[n] = best - i; n++;
    i = best;
    if (i < len && s[i] == '\n') i++;
  }
  return n;
}

inline void textN(DisplayDriver& d, int size, int x, int y, const char* s, int n) {
  char buf[UI_FEED_TEXT + 1];
  if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
  memcpy(buf, s, n); buf[n] = 0;
  text(d, size, x, y, buf);
}

// little "buzz" glyph: phone with vibration ticks, 15x11
inline void buzzIcon(DisplayDriver& d, int x, int y) {
  d.drawRoundRect(x + 4, y, 7, 11, 2);
  d.drawLine(x, y + 2, x + 2, y + 4); d.drawLine(x + 2, y + 4, x, y + 6); d.drawLine(x, y + 6, x + 2, y + 8);
  d.drawLine(x + 14, y + 2, x + 12, y + 4); d.drawLine(x + 12, y + 4, x + 14, y + 6); d.drawLine(x + 14, y + 6, x + 12, y + 8);
}

inline void badge(DisplayDriver& d, int cx, int cy, int count) {
  char t[6];
  snprintf(t, sizeof(t), "%d", count > 99 ? 99 : count);
  int w = textW(d, TEXT_SIZE_S, t) + 9; if (w < 15) w = 15;
  paper(d); d.fillRoundRect(cx - w / 2 - 2, cy - 9, w + 4, 19, 9);
  ink(d); d.fillRoundRect(cx - w / 2, cy - 7, w, 15, 7);
  paper(d); textC(d, TEXT_SIZE_S, cx + 1, cy - 3, t); ink(d);
}

// ------------------------------------------------------------- chat feed
// Height of one item when drawn at width w (bubbles only use up to w - 14).
inline int feedItemH(DisplayDriver& d, const FeedItem& it, int w, int max_lines) {
  if (it.kind == FEED_PING) return 15;
  int st[10], ln[10];
  int n = it.kind == FEED_BUZZ ? 1 : wrap(d, TEXT_SIZE_S, it.text, w - 14 - 10, st, ln, max_lines);
  return 10 + n * 11 + 5 + 4;
}

// light outline: dotted rounded box (reads as a grey hairline on e-ink)
inline void lightBox(DisplayDriver& d, int x, int y, int w, int h) {
  for (int i = x + 3; i < x + w - 3; i += 2) { d.drawPixel(i, y); d.drawPixel(i, y + h - 1); }
  for (int j = y + 3; j < y + h - 3; j += 2) { d.drawPixel(x, j); d.drawPixel(x + w - 1, j); }
  d.drawPixel(x + 1, y + 1); d.drawPixel(x + w - 2, y + 1); d.drawPixel(x + 1, y + h - 2); d.drawPixel(x + w - 2, y + h - 2);
}

// Draw one item with its top at y. sel = inverted (cursor in the chat view).
inline void feedItem(DisplayDriver& d, const FeedItem& it, int x, int y, int w, uint32_t now, bool sel, int max_lines) {
  char age[8], hdr[48];
  fmtAge(age, sizeof(age), now, it.ts);
  ink(d);
  if (it.kind == FEED_PING) {   // system line: "Ana pinged  5m"
    snprintf(hdr, sizeof(hdr), "%s pinged  %s", it.from, age);
    int tw = textW(d, TEXT_SIZE_XS, hdr) + 26;
    if (tw > w) tw = w;
    int px = x + (w - tw) / 2;
    if (sel) { d.fillRoundRect(px, y, tw, 12, 6); paper(d); } else lightBox(d, px, y, tw, 12);
    buzzIcon(d, px + 4, y + 1);
    textFit(d, TEXT_SIZE_XS, px + 21, y + 2, tw - 24, hdr);
    ink(d);
    return;
  }
  // header: sender (+ channel) left, age right, fine text
  if (it.chan[0]) snprintf(hdr, sizeof(hdr), "%s  in %s", it.from, it.chan);
  else snprintf(hdr, sizeof(hdr), "%s", it.from);
  int aw = textW(d, TEXT_SIZE_XS, age);
  textR(d, TEXT_SIZE_XS, x + w - 2, y, age);
  textFit(d, TEXT_SIZE_XS, x + 2, y, w - aw - 12, hdr);
  if (it.unread) d.fillCircle(x + w - aw - 7, y + 3, 2);   // unread dot

  int st[10], ln[10];
  int bw = w - 14, by = y + 10;
  int n;
  if (it.kind == FEED_BUZZ) n = 1;
  else n = wrap(d, TEXT_SIZE_S, it.text, bw - 10, st, ln, max_lines);
  int bh = n * 11 + 5;
  int maxw = 0;
  if (it.kind == FEED_BUZZ) maxw = textW(d, TEXT_SIZE_S, "Buzz!") + 18;
  else for (int i = 0; i < n; i++) {
    char b[UI_FEED_TEXT + 1]; memcpy(b, it.text + st[i], ln[i]); b[ln[i]] = 0;
    int tw = textW(d, TEXT_SIZE_S, b); if (tw > maxw) maxw = tw;
  }
  int bwid = maxw + 10; if (bwid < 30) bwid = 30; if (bwid > bw) bwid = bw;
  if (sel) { d.fillRoundRect(x, by, bwid, bh, 5); paper(d); }
  else if (it.unread) d.drawRoundRect(x, by, bwid, bh, 5);   // new: solid hairline
  else lightBox(d, x, by, bwid, bh);                         // read: dotted hairline
  if (it.kind == FEED_BUZZ) {
    buzzIcon(d, x + 5, by + 2);
    text(d, TEXT_SIZE_S, x + 22, by + 3, "Buzz!");
  } else {
    for (int i = 0; i < n; i++) textN(d, TEXT_SIZE_S, x + 5, by + 3 + i * 11, it.text + st[i], ln[i]);
    if (n == max_lines && st[n - 1] + ln[n - 1] < (int)strlen(it.text)) {   // truncated: ellipsis dots
      for (int k = 0; k < 3; k++) d.fillRect(x + bwid - 11 + k * 3, by + bh - 3, 2, 1);
    }
  }
  ink(d);
}

// Items newest-first; draws items[0] at the bottom of [top, bottom) and stacks older ones above.
inline int renderFeed(DisplayDriver& d, const FeedItem* const* items, int n, int x, int top, int bottom, int w,
                      uint32_t now, bool sel_first, int max_lines) {
  int y = bottom, drawn = 0;
  for (int i = 0; i < n; i++) {
    int h = feedItemH(d, *items[i], w, max_lines);
    if (y - h < top) {
      if (i > 0) break;
      int lines = (bottom - top - 19) / 11;   // newest item taller than the area: shorten it
      if (lines < 1) lines = 1;
      h = feedItemH(d, *items[i], w, lines);
      feedItem(d, *items[i], x, bottom - h, w, now, sel_first, lines);
      return 1;
    }
    y -= h;
    feedItem(d, *items[i], x, y, w, now, sel_first && i == 0, max_lines);
    drawn++;
  }
  return drawn;
}

inline void emptyState(DisplayDriver& d, int cy, const char* l1, const char* l2) {
  ink(d);
  d.drawRoundRect(100 - 16, cy - 30, 32, 24, 8);   // speech bubble
  d.drawLine(100 - 8, cy - 7, 100 - 12, cy - 2); d.drawLine(100 - 12, cy - 2, 100 - 3, cy - 7);
  for (int k = 0; k < 3; k++) d.fillCircle(100 - 7 + k * 7, cy - 18, 1);
  textC(d, TEXT_SIZE_M, 100, cy + 4, l1);
  if (l2) textC(d, TEXT_SIZE_S, 100, cy + 20, l2);
}

// Carousel page: latest conversation as a widget
inline void renderChatsPage(DisplayDriver& d, const DashData& s, const FeedItem* const* items, int n, uint32_t now,
                            const DashChan* chans = NULL, int n_ch = 0) {
  char sub[24];
  statusBar(d, s);
  if (s.unread > 0) snprintf(sub, sizeof(sub), "%d new", s.unread);
  else snprintf(sub, sizeof(sub), "All caught up");
  largeTitle(d, "Chats", sub, n > 0 ? "Hold: menu" : "");
  if (s.unread > 0) badge(d, 200 - MX - 12, 30, s.unread);
  if (n == 0) emptyState(d, 120, "No messages yet", "Pings from nodes appear here");
  else {
    int top = 56;
    if (n_ch > 0) {   // unread per channel, as many chips as fit
      int x = MX + 2;
      for (int i = 0; i < n_ch; i++) {
        char t[28];
        snprintf(t, sizeof(t), "%s  %d", chans[i].name, chans[i].unread > 99 ? 99 : chans[i].unread);
        int w = textW(d, TEXT_SIZE_XS, t) + 10;
        if (x + w > 200 - MX) break;
        d.drawRoundRect(x, 54, w, 13, 6);
        text(d, TEXT_SIZE_XS, x + 5, 57, t);
        x += w + 4;
      }
      top = 70;
    }
    renderFeed(d, items, n, MX, top, 187, 200 - 2 * MX, now, false, 3);
  }
  pageDots(d, s);
}

// Full-screen chat: cursor item inverted at the bottom, older ones above
inline void renderChat(DisplayDriver& d, const FeedItem* const* items, int n, int pos, int total, uint32_t now) {
  char tmp[24];
  ink(d);
  // header bar
  d.drawLine(MX + 4, 10, MX, 14); d.drawLine(MX, 14, MX + 4, 18);   // back chevron
  text(d, TEXT_SIZE_M, MX + 10, 7, "Chats");
  snprintf(tmp, sizeof(tmp), "%d / %d", pos + 1, total);
  textR(d, TEXT_SIZE_XS, 200 - MX, 9, tmp);
  for (int x = MX; x < 200 - MX; x += 2) d.drawPixel(x, 23);
  if (n == 0) emptyState(d, 110, "No messages", NULL);
  else renderFeed(d, items, n, MX, 28, 185, 200 - 2 * MX, now, true, 10);
  for (int x = MX; x < 200 - MX; x += 2) d.drawPixel(x, 187);
  textC(d, TEXT_SIZE_XS, 100, 190, "Click: older   2x: back   Hold: menu");
}

// ------------------------------------------------------------- mesh / radio info
inline void kv(DisplayDriver& d, int x, int y, int w, const char* k, const char* v) {
  text(d, TEXT_SIZE_S, x, y + 1, k);
  textR(d, TEXT_SIZE_M, x + w, y, v);
}

// grouped list: small section header, rounded box, label left / value right rows
static const int LIST_RH = 17;
inline int listGroup(DisplayDriver& d, int y, const char* header, int rows) {   // returns first row y
  ink(d);
  if (header) { text(d, TEXT_SIZE_S, MX + 6, y, header); y += 11; }
  d.drawRoundRect(MX, y, 200 - 2 * MX, rows * LIST_RH + 3, 8);
  for (int i = 1; i < rows; i++)
    for (int x = MX + 8; x < 200 - MX - 8; x += 2) d.drawPixel(x, y + 1 + i * LIST_RH);
  return y + 2;
}
inline void listRow(DisplayDriver& d, int y, const char* k, const char* v) {
  int vw = v ? textW(d, TEXT_SIZE_S, v) : 0;
  textFit(d, TEXT_SIZE_S, MX + 8, y + 4, 200 - 2 * MX - 20 - vw, k);
  if (v) textR(d, TEXT_SIZE_S, 200 - MX - 8, y + 4, v);
}

inline void renderMesh(DisplayDriver& d, const DashData& s, const DashMesh& m) {
  char tmp[28], f[16];
  statusBar(d, s);
  snprintf(f, sizeof(f), "%.3f MHz", m.freq);
  largeTitle(d, "Mesh", regionLabel(m.freq, m.bw, m.sf), f);

  int y = listGroup(d, 56, NULL, 4);
  snprintf(tmp, sizeof(tmp), "SF%d, %g kHz, CR 4/%d", m.sf, m.bw, m.cr);
  listRow(d, y, "Radio", tmp); y += LIST_RH;
  snprintf(tmp, sizeof(tmp), "%d dBm", m.tx_dbm);
  listRow(d, y, "Transmit power", tmp); y += LIST_RH;
  snprintf(tmp, sizeof(tmp), "%d dBm, SNR %d dB", m.last_rssi, (int)(m.last_snr + (m.last_snr >= 0 ? 0.5f : -0.5f)));
  listRow(d, y, "Last packet", tmp); y += LIST_RH;
  snprintf(tmp, sizeof(tmp), "%d dBm", m.noise_floor);
  listRow(d, y, "Noise floor", tmp);

  // repeaters heard by a zero-hop discovery request
  int ry = listGroup(d, 132, "REPEATERS IN RANGE", 2);
  if (m.n_rep > 0) text(d, TEXT_SIZE_XS, MX + 6, 182, m.scanning ? "Scanning..." : "Scan again: hold, then Scan");
  if (m.n_rep == 0) {
    listRow(d, ry, m.scanning ? "Scanning..." : "None found yet", NULL); ry += LIST_RH;
    listRow(d, ry, "To look: hold, then Scan", NULL);
  }
  for (int i = 0; i < m.n_rep && i < 2; i++, ry += LIST_RH) {
    snprintf(tmp, sizeof(tmp), "%.1f dB", m.rep[i].snr);
    listRow(d, ry, m.rep[i].name, tmp);
  }
  pageDots(d, s);
}

// ------------------------------------------------------------- device info
inline void renderDevice(DisplayDriver& d, const DashData& s, const DashDevice& v) {
  char tmp[32];
  statusBar(d, s);
  largeTitle(d, v.name, v.model ? v.model : "", v.version);
  int y = listGroup(d, 56, NULL, 3);
  if (v.hours_left >= 48) snprintf(tmp, sizeof(tmp), "%d%%, ~%d days left", v.batt_pct, v.hours_left / 24);
  else if (v.hours_left >= 0 && !v.charging) snprintf(tmp, sizeof(tmp), "%d%%, ~%d h left", v.batt_pct, v.hours_left);
  else snprintf(tmp, sizeof(tmp), "%d%%, %d.%02d V", v.batt_pct, v.batt_mv / 1000, (v.batt_mv % 1000) / 10);
  listRow(d, y, v.charging ? "Battery (charging)" : "Battery", tmp); y += LIST_RH;
  if (v.ble == 2) snprintf(tmp, sizeof(tmp), "Connected");
  else if (v.ble == 1) snprintf(tmp, sizeof(tmp), "PIN %06lu", (unsigned long)v.pin);
  else snprintf(tmp, sizeof(tmp), "Off");
  listRow(d, y, "Phone app", tmp); y += LIST_RH;
  snprintf(tmp, sizeof(tmp), "%d of %d", v.contacts, v.max_contacts);
  listRow(d, y, "Contacts", tmp);

  y = listGroup(d, 116, "SYSTEM", 2);
  listRow(d, y, "Storage", v.ext_storage ? "External flash" : "Internal"); y += LIST_RH;
  uint32_t u = v.uptime_s;
  if (u < 3600) snprintf(tmp, sizeof(tmp), "%um", (unsigned)(u / 60));
  else if (u < 86400) snprintf(tmp, sizeof(tmp), "%uh %um", (unsigned)(u / 3600), (unsigned)(u % 3600 / 60));
  else snprintf(tmp, sizeof(tmp), "%ud %uh", (unsigned)(u / 86400), (unsigned)(u % 86400 / 3600));
  listRow(d, y, "Running for", tmp);
  text(d, TEXT_SIZE_S, MX + 6, 172, "Hold: menu and settings");
  pageDots(d, s);
}

// ------------------------------------------------------------- Bluetooth pairing sheet
inline void renderBluetooth(DisplayDriver& d, const DashDevice& v) {
  char tmp[16];
  // large Bluetooth rune, drawn with 3 px strokes
  ink(d);
  const int cx = 98, cy = 50, hh = 20, rw = 10;
  const int px[] = { cx - rw, cx + rw, cx, cx, cx + rw, cx - rw };
  const int py[] = { cy - hh / 2, cy + hh / 2, cy + hh, cy - hh, cy - hh / 2, cy + hh / 2 };
  for (int k = 0; k < 5; k++)
    for (int o = -1; o <= 1; o++) {
      d.drawLine(px[k] + o, py[k], px[k + 1] + o, py[k + 1]);
      d.drawLine(px[k], py[k] + o, px[k + 1], py[k + 1] + o);
    }
  textC(d, TEXT_SIZE_L, 100, 84, "Bluetooth");
  const char* st = v.ble == 2 ? "Connected" : v.ble == 1 ? "Ready to pair" : "Off";
  int w = textW(d, TEXT_SIZE_S, st) + 18;
  if (v.ble == 2) { d.fillRoundRect(100 - w / 2, 103, w, 15, 7); paper(d); textC(d, TEXT_SIZE_S, 100, 106, st); ink(d); }
  else { d.drawRoundRect(100 - w / 2, 103, w, 15, 7); textC(d, TEXT_SIZE_S, 100, 106, st); }
  if (v.ble != 0) {
    text(d, TEXT_SIZE_S, MX + 4, 127, "PIN");
    snprintf(tmp, sizeof(tmp), "%06lu", (unsigned long)v.pin);
    textC(d, TEXT_SIZE_XL, 100, 131, tmp);
  }
  textC(d, TEXT_SIZE_S, 100, 162, v.name);
  textC(d, TEXT_SIZE_S, 100, 180, "2x: back   Hold: menu");
}

// ------------------------------------------------------------- contact QR
// get(x, y) -> true for a dark module. size = modules per side.
template <typename F>
inline void renderQR(DisplayDriver& d, int size, F get, const char* name, const char* hint) {
  int scale = 158 / (size + 2);
  if (scale < 1) scale = 1;
  int px = scale * size;
  int x0 = (200 - px) / 2, y0 = 4 + (160 - px) / 2;
  ink(d);
  for (int y = 0; y < size; y++) {
    for (int x = 0; x < size; x++) {
      if (get(x, y)) d.fillRect(x0 + x * scale, y0 + y * scale, scale, scale);
    }
  }
  textC(d, TEXT_SIZE_M, 100, y0 + px + 9, name);
  textC(d, TEXT_SIZE_XS, 100, y0 + px + 26, hint);
}

// ------------------------------------------------------------- contacts
static const int CONTACT_ROWS = 5;
enum RowMark : uint8_t { ROW_NONE, ROW_OFF, ROW_ON, ROW_CHOSEN };
struct DashList { const char* title; const char* empty; const char* empty2; const char* hint; const uint8_t* mark; };   // mark: RowMark per row, may be NULL
// rows = the visible window, sel = index inside it, pos/total = place in the whole list
inline void renderList(DisplayDriver& d, const DashList& l, const DashContact* rows, int n, int sel, int pos, int total) {
  char tmp[24];
  ink(d);
  d.drawLine(MX + 4, 10, MX, 14); d.drawLine(MX, 14, MX + 4, 18);
  text(d, TEXT_SIZE_M, MX + 10, 7, l.title);
  if (total > 0) { snprintf(tmp, sizeof(tmp), "%d / %d", pos + 1, total); textR(d, TEXT_SIZE_XS, 200 - MX, 9, tmp); }
  hdots(d, MX, 200 - MX - 1, 23);
  if (n == 0) emptyState(d, 110, l.empty, l.empty2);
  for (int i = 0; i < n; i++) {
    const DashContact& c = rows[i];
    int y = 27 + i * 32, w = 200 - 2 * MX;
    ink(d);
    if (i == sel) { d.fillRoundRect(MX, y, w, 30, 8); paper(d); }
    else if (i > 0 && i - 1 != sel) hdots(d, MX + 6, 200 - MX - 6, y - 1);
    int x = MX + 8;
    if (c.fav) {   // favourite: small solid diamond
      for (int k = 0; k < 4; k++) d.fillRect(x + 3 - k, y + 6 + k, 2 * k + 1, 1);
      for (int k = 0; k < 3; k++) d.fillRect(x + 1 + k, y + 10 + k, 5 - 2 * k, 1);
      x += 11;
    }
    int dw = c.dist[0] ? textW(d, TEXT_SIZE_S, c.dist) : 0;
    if (dw) textR(d, TEXT_SIZE_S, 200 - MX - 8, y + 6, c.dist);
    const uint8_t mk = l.mark ? l.mark[i] : (uint8_t) ROW_NONE;
    if (mk != ROW_NONE) dw = 24;
    textFit(d, TEXT_SIZE_M, x, y + 4, 200 - MX - 14 - dw - x, c.name);
    textFit(d, TEXT_SIZE_XS, MX + 8, y + 19, w - 16 - (mk != ROW_NONE ? 28 : 0), c.info);
    if (mk != ROW_NONE) {
      glyphInv() = i == sel;
      if (mk == ROW_CHOSEN) glyph(d, DI_CHECK, 200 - MX - 18, y + 15); else ctlSwitch(d, 200 - MX - 30, y + 9, mk == ROW_ON);
      glyphInv() = false;
    }
  }
  ink(d);
  hdots(d, MX, 200 - MX - 1, 187);
  textC(d, TEXT_SIZE_XS, 100, 190, l.hint);
}
inline void renderContacts(DisplayDriver& d, const DashContact* rows, int n, int sel, int pos, int total) {
  static const DashList L = { "Contacts", "No contacts yet", "They appear when nodes advertise", "Click: next   2x: back   Hold: menu", NULL };
  renderList(d, L, rows, n, sel, pos, total);
}

// ------------------------------------------------------------- option picker (sheet over the current page)
// note: one line under the title, may be NULL
inline void renderPicker(DisplayDriver& d, const char* title, const char* const* opt, int n, int sel, const char* note = NULL) {
  const int RH = 21, NH = note && note[0] ? 17 : 0;
  int y = sheet(d, 22 + NH + n * RH + 18, title) + 21;
  if (NH) {
    if (textW(d, TEXT_SIZE_S, note) <= 168) textC(d, TEXT_SIZE_S, 100, y + 2, note); else textFit(d, TEXT_SIZE_S, MX + 8, y + 2, 168, note);
    y += NH;
  }
  for (int i = 0; i < n; i++, y += RH) {
    ink(d);
    if (i == sel) { d.fillRoundRect(MX + 6, y, 200 - 2 * MX - 12, RH - 2, 8); paper(d); }
    textC(d, TEXT_SIZE_R, 100, y + 5, opt[i]);
  }
  ink(d);
  textC(d, TEXT_SIZE_XS, 100, 200 - MX - 14, "Click: next   2x: back   Hold: select");
}

// ------------------------------------------------------------- SOS and alarm, full screen
inline void sosBanner(DisplayDriver& d) {
  ink(d); d.fillRoundRect(MX, 8, 200 - 2 * MX, 34, 12); paper(d);
  textC(d, TEXT_SIZE_L, 100, 17, "SOS"); ink(d);
}
// secs > 0: countdown; otherwise the request is active. to = NULL: there is nobody to send it to
inline void renderSos(DisplayDriver& d, int secs, int sent, int next_min, const char* pos, const char* to) {
  char tmp[32];
  sosBanner(d);
  if (secs > 0) {
    textC(d, TEXT_SIZE_M, 100, 54, "Asking for help in");
    ring(d, 100, 110, 32, secs * 20 > 100 ? 100 : secs * 20);
    snprintf(tmp, sizeof(tmp), "%d", secs);
    textC(d, TEXT_SIZE_XL, 100, 102, tmp);
    if (to) snprintf(tmp, sizeof(tmp), "To: %s", to);
    const char* who = to ? tmp : "Nobody to send it to!";
    if (textW(d, TEXT_SIZE_S, who) <= 184) textC(d, TEXT_SIZE_S, 100, 148, who); else textFit(d, TEXT_SIZE_S, MX, 148, 184, who);
    d.drawRoundRect(40, 164, 120, 24, 12);
    textC(d, TEXT_SIZE_M, 100, 171, "Click: cancel");
    return;
  }
  textC(d, TEXT_SIZE_M, 100, 54, to ? "Asking for help" : "Nobody to send it to!");
  int y = listGroup(d, 74, NULL, 4);
  listRow(d, y, "Sent to", to ? to : "Set Send to"); y += LIST_RH;
  snprintf(tmp, sizeof(tmp), "%d", sent);
  listRow(d, y, "Times sent", tmp); y += LIST_RH;
  snprintf(tmp, sizeof(tmp), "%d min", next_min);
  listRow(d, y, "Next in", tmp); y += LIST_RH;
  listRow(d, y, "Position", pos);
  d.drawRoundRect(40, 156, 120, 24, 12);
  textC(d, TEXT_SIZE_M, 100, 163, "Hold: stop");
  textC(d, TEXT_SIZE_XS, 100, 187, "2x: back, keeps sending");
}

inline void renderAlarm(DisplayDriver& d, const char* time_str) {
  ink(d);
  d.drawCircle(100, 52, 22); d.drawCircle(100, 52, 21);
  d.fillCircle(82, 30, 6); d.fillCircle(118, 30, 6);
  d.fillRect(99, 40, 2, 13); d.fillRect(99, 52, 11, 2);
  textC(d, TEXT_SIZE_XL, 100, 90, time_str);
  textC(d, TEXT_SIZE_M, 100, 118, "Alarm");
  d.drawRoundRect(40, 150, 120, 24, 12);
  textC(d, TEXT_SIZE_M, 100, 157, "Click: stop");
}

}  // namespace dash
