#pragma once

#include <SPI.h>
#include <Wire.h>

#define ENABLE_GxEPD2_GFX 0

#include <GxEPD2_BW.h>
#include <GxEPD2_3C.h>
#include <GxEPD2_4C.h>
#include <GxEPD2_7C.h>
#include <Fonts/FreeSans9pt7b.h>
#include "DashFonts.h"
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSans18pt7b.h>
#include <CRC32.h>

#include "DisplayDriver.h"

class GxEPDDisplay : public DisplayDriver {

#if defined(EINK_DISPLAY_MODEL)
  GxEPD2_BW<EINK_DISPLAY_MODEL, EINK_DISPLAY_MODEL::HEIGHT> display;
  #define EINK_DEF_SCALE_X  EINK_SCALE_X
  #define EINK_DEF_SCALE_Y  EINK_SCALE_Y
  #define EINK_DEF_OFFSET_X EINK_X_OFFSET
  #define EINK_DEF_OFFSET_Y EINK_Y_OFFSET
#else
  GxEPD2_BW<GxEPD2_150_BN, 200> display;
  #define EINK_DEF_SCALE_X  1.5625f
  #define EINK_DEF_SCALE_Y  1.5625f
  #define EINK_DEF_OFFSET_X 0
  #define EINK_DEF_OFFSET_Y 10
#endif
  float scale_x  = EINK_DEF_SCALE_X;
  float scale_y  = EINK_DEF_SCALE_Y;
  float offset_x = EINK_DEF_OFFSET_X;
  float offset_y = EINK_DEF_OFFSET_Y;
  bool _native = false;
  int _ascent = 0;
  const GFXfont* _font = NULL;     // native mode: cap height of current font, so text y is the top
  void applyNativeMode(bool on);
  bool _init = false;
  bool _isOn = false;
  uint16_t _curr_color;
  CRC32 display_crc;
  int last_display_crc_value = 0;
  bool _force_full_refresh = false;
  int _partial_refresh_count = 0;
  int _max_partial_refresh = 0;
  void (*_busy_hook)() = NULL;

  static void busyCallback(const void* self) {
    ((const GxEPDDisplay*)self)->_busy_hook();
    delay(1);  // same as GxEPD2 does without a callback
  }

public:
#if defined(EINK_DISPLAY_MODEL)
  GxEPDDisplay() : DisplayDriver(128, 128), display(EINK_DISPLAY_MODEL(PIN_DISPLAY_CS, PIN_DISPLAY_DC, PIN_DISPLAY_RST, PIN_DISPLAY_BUSY)) {}
#else
  GxEPDDisplay() : DisplayDriver(128, 128), display(GxEPD2_150_BN(DISP_CS, DISP_DC, DISP_RST, DISP_BUSY)) {}
#endif

  bool begin();

  bool isOn() override { return _isOn; }
  bool isEink() override { return true; }
  void forceFullRefresh() override { _force_full_refresh = true; }
  void turnOn(int max_partial) override;
  void setBusyHook(void (*hook)()) override { _busy_hook = hook; }
  void turnOn() override;
  void turnOff(bool blank) override;
  void turnOff() override { turnOff(false); }
  virtual void blankScreen();
  virtual void setMaxPartialRefresh(int count) {_max_partial_refresh = count; }
  void clear() override;
  void startFrame(ColorVal bkg = UIColor::window_bkg) override;
  void setTextSize(int sz) override;
  void setColor(ColorVal c) override;
  void setCursor(int x, int y) override;
  void print(const char* str) override;
  void fillRect(int x, int y, int w, int h) override;
  void drawRect(int x, int y, int w, int h) override;
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override;
  bool setNativeMode(bool on) override;
  void drawPixel(int x, int y) override;
  bool drawTextSplit(int x, int y, const char* str, int split_x) override;
  void drawLine(int x0, int y0, int x1, int y1) override;
  void drawCircle(int x, int y, int r) override;
  void fillCircle(int x, int y, int r) override;
  void drawRoundRect(int x, int y, int w, int h, int r) override;
  void fillRoundRect(int x, int y, int w, int h, int r) override;
  void fillDither(int x, int y, int w, int h) override;
  void turnOffKeepImage() override;
  void drawSleepIcon();
  uint16_t getTextWidth(const char* str) override;
  void endFrame() override;
  void deepClean(int cycles) override;
};
