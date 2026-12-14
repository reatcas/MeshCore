#pragma once

#include <stdint.h>
#include <string.h>

using ColorVal = uint16_t;

// extra text sizes, only honoured by drivers that implement setNativeMode()
#define TEXT_SIZE_S   10   // caption (cap height ~8px)
#define TEXT_SIZE_M   11   // body semibold (~10px)
#define TEXT_SIZE_L   12   // title bold (~13px)
#define TEXT_SIZE_XL  13   // hero digits (~23px), only ' ' to ':'
#define TEXT_SIZE_XS  14   // fine regular (~7px cap): chat bodies, dense labels
#define TEXT_SIZE_R   15   // regular (~9px cap): menus and settings
#define TEXT_SIZE_T   16   // tiny medium (~6px cap): tile labels, battery percentage

class UIColor {
public:
  // color definitions (by element _type_)
  static ColorVal window_bkg, title_bkg, title_txt, primary_txt, secondary_txt, warning_txt, popup_bkg, popup_txt, corp_blue;
};

class DisplayDriver {
  int _w, _h;
protected:
  DisplayDriver(int w, int h) { _w = w; _h = h; }
  void setLogicalSize(int w, int h) { _w = w; _h = h; }
public:
  //enum Color { DARK=0, LIGHT, RED, GREEN, BLUE, YELLOW, ORANGE }; // on b/w screen, colors will be !=0 synonym of light

  int width() const { return _w; }
  int height() const { return _h; }

  virtual bool isOn() = 0;
  virtual bool isEink() { return false; } // default to non-eink, override in eink drivers
  virtual void forceFullRefresh() {} // next refresh will be full for eink
  virtual void setBusyHook(void (*hook)()) {} // eink: hook is called repeatedly while waiting for panel refresh
  virtual void turnOn() = 0;
  virtual void turnOn(int max_partial) { turnOn(); }
  virtual void turnOff() = 0;
  virtual void turnOff(bool blank) { turnOff(); }
  virtual void clear() = 0;
  virtual void startFrame(ColorVal bkg = UIColor::window_bkg) = 0;
  virtual void setTextSize(int sz) = 0;
  virtual void setColor(ColorVal c) = 0;
  virtual void setCursor(int x, int y) = 0;
  virtual void print(const char* str) = 0;
  virtual void printWordWrap(const char* str, int max_width) { print(str); }   // fallback to basic print() if no override
  virtual void fillRect(int x, int y, int w, int h) = 0;
  virtual void drawRect(int x, int y, int w, int h) = 0;
  virtual void drawXbm(int x, int y, const uint8_t* bits, int w, int h) = 0;

  // Native mode: coordinates map 1:1 to physical pixels and text y is the top of the caps.
  // Returns false if unsupported. Drivers reset it at the start/end of each frame.
  virtual bool setNativeMode(bool on) { return false; }
  virtual void drawPixel(int x, int y) { fillRect(x, y, 1, 1); }
  virtual void drawLine(int x0, int y0, int x1, int y1) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
      drawPixel(x0, y0);
      if (x0 == x1 && y0 == y1) break;
      int e2 = 2 * err;
      if (e2 >= dy) { err += dy; x0 += sx; }
      if (e2 <= dx) { err += dx; y0 += sy; }
    }
  }
  virtual void drawCircle(int cx, int cy, int r) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
      drawPixel(cx + x, cy + y); drawPixel(cx - x, cy + y); drawPixel(cx + x, cy - y); drawPixel(cx - x, cy - y);
      drawPixel(cx + y, cy + x); drawPixel(cx - y, cy + x); drawPixel(cx + y, cy - x); drawPixel(cx - y, cy - x);
      y++;
      if (err < 0) err += 2 * y + 1; else { x--; err += 2 * (y - x) + 1; }
    }
  }
  // 50% checkerboard in the current colour (dimming); drivers may override with a faster loop
  virtual void fillDither(int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++)
      for (int i = x + ((x + j) & 1); i < x + w; i += 2) drawPixel(i, j);
  }
  // e-ink: stop driving the panel but keep the current image (no blanking, no sleep icon)
  virtual void turnOffKeepImage() { turnOff(); }
  // native mode: text whose pixels left of split_x use the background colour and the rest the
  // current colour (label over a partly filled bar). Returns false if unsupported.
  virtual bool drawTextSplit(int x, int y, const char* str, int split_x) { return false; }
  virtual void fillRoundRect(int x, int y, int w, int h, int r) {
    fillRect(x + r, y, w - 2 * r, h);
    fillRect(x, y + r, r, h - 2 * r);
    fillRect(x + w - r, y + r, r, h - 2 * r);
    fillCircle(x + r, y + r, r); fillCircle(x + w - r - 1, y + r, r);
    fillCircle(x + r, y + h - r - 1, r); fillCircle(x + w - r - 1, y + h - r - 1, r);
  }
  virtual void drawRoundRect(int x, int y, int w, int h, int r) {
    fillRect(x + r, y, w - 2 * r, 1); fillRect(x + r, y + h - 1, w - 2 * r, 1);
    fillRect(x, y + r, 1, h - 2 * r); fillRect(x + w - 1, y + r, 1, h - 2 * r);
    int px = r, py = 0, err = 1 - r;
    while (px >= py) {
      int ax[2] = { px, py }, ay[2] = { py, px };
      for (int k = 0; k < 2; k++) {
        drawPixel(x + w - 1 - r + ax[k], y + h - 1 - r + ay[k]); drawPixel(x + r - ax[k], y + h - 1 - r + ay[k]);
        drawPixel(x + w - 1 - r + ax[k], y + r - ay[k]);         drawPixel(x + r - ax[k], y + r - ay[k]);
      }
      py++;
      if (err < 0) err += 2 * py + 1; else { px--; err += 2 * (py - px) + 1; }
    }
  }
  virtual void fillCircle(int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
      int dx = 0;
      while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
      fillRect(cx - dx, cy + dy, 2 * dx + 1, 1);
    }
  }
  virtual uint16_t getTextWidth(const char* str) = 0;
  virtual void drawTextCentered(int mid_x, int y, const char* str) {   // helper method (override to optimise)
    int w = getTextWidth(str);
    setCursor(mid_x - w/2, y);
    print(str);
  }
  virtual void drawTextRightAlign(int x_anch, int y, const char* str) {
    int w = getTextWidth(str);
    setCursor(x_anch - w, y);
    print(str);
  }
  virtual void drawTextLeftAlign(int x_anch, int y, const char* str) {
    setCursor(x_anch, y);
    print(str);
  }
  
  // convert UTF-8 characters to displayable block characters for compatibility
  virtual void translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size) {
    size_t j = 0;
    for (size_t i = 0; src[i] != 0 && j < dest_size - 1; i++) {
      unsigned char c = (unsigned char)src[i];
      if (c >= 32 && c <= 126) {
        dest[j++] = c;  // ASCII printable
      } else if (c >= 0x80) {
        dest[j++] = '\xDB';  // CP437 full block █
        while (src[i+1] && (src[i+1] & 0xC0) == 0x80) 
          i++;  // skip UTF-8 continuation bytes
      }
    }
    dest[j] = 0;
  }
  
  // draw text with ellipsis if it exceeds max_width
  virtual void drawTextEllipsized(int x, int y, int max_width, const char* str) {
    char temp_str[256];  // reasonable buffer size
    size_t len = strlen(str);
    if (len >= sizeof(temp_str)) len = sizeof(temp_str) - 1;
    memcpy(temp_str, str, len);
    temp_str[len] = 0;
    
    if (getTextWidth(temp_str) <= max_width) {
      setCursor(x, y);
      print(temp_str);
      return;
    }
    
    // for variable-width fonts (GxEPD), add space after ellipsis
    // for fixed-width fonts (OLED), keep tight spacing to save precious characters
    const char* ellipsis;
    // use a simple heuristic: if 'i' and 'l' have different widths, it's variable-width
    int i_width = getTextWidth("i");
    int l_width = getTextWidth("l");
    if (i_width != l_width) {
      ellipsis = "... ";  // variable-width fonts: add space
    } else {
      ellipsis = "...";   // fixed-width fonts: no space
    }
    
    int ellipsis_width = getTextWidth(ellipsis);
    int str_len = strlen(temp_str);
    
    while (str_len > 0 && getTextWidth(temp_str) > max_width - ellipsis_width) {
      temp_str[--str_len] = 0;
    }
    strcat(temp_str, ellipsis);
    
    setCursor(x, y);
    print(temp_str);
  }
  
  virtual void endFrame() = 0;

  // e-ink: full black/white passes against burned-in images (several seconds each)
  virtual void deepClean(int cycles) { forceFullRefresh(); }
};
