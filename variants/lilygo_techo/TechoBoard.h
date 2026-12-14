#pragma once

#include <MeshCore.h>
#include <Arduino.h>
#include <helpers/NRF52Board.h>

// built-ins
#define VBAT_MV_PER_LSB   (0.73242188F)   // 3.0V ADC range and 12-bit ADC resolution = 3000mV/4096

#define VBAT_DIVIDER      (0.5F)          // 150K + 150K voltage divider on VBAT
#define VBAT_DIVIDER_COMP (2.0F)          // Compensation factor for the VBAT divider

#define PIN_VBAT_READ     (4)
#define REAL_VBAT_MV_PER_LSB (VBAT_DIVIDER_COMP * VBAT_MV_PER_LSB)

class TechoBoard : public NRF52BoardDCDC {
public:
  TechoBoard() : NRF52Board("TECHO_OTA") {}
  void begin();
  uint16_t getBattMilliVolts() override;

  const char* getManufacturerName() const override {
#ifdef LILYGO_TECHO_PLUS
    return "LilyGo T-Echo Plus";
#else
    return "LilyGo T-Echo";
#endif
  }

  void shutdownPeripherals() override {
    NRF52Board::shutdownPeripherals();
    #ifdef LED_RED
    digitalWrite(LED_RED, HIGH);
    #endif
    #ifdef LED_GREEN
    digitalWrite(LED_GREEN, HIGH);
    #endif
    #ifdef LED_BLUE
    digitalWrite(LED_BLUE, HIGH);
    #endif
    #ifdef DISP_BACKLIGHT
    digitalWrite(DISP_BACKLIGHT, LOW);
    #endif
    #ifdef PIN_PWR_EN
    digitalWrite(PIN_PWR_EN, LOW);
    #endif
    #ifdef PIN_DRV_EN
    digitalWrite(PIN_DRV_EN, LOW);    // haptic driver off (T-Echo Plus)
    #endif
    #ifdef PIN_BUZZER
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);    // no DC through the buzzer while off
    #endif
  }

  // System OFF with wake on user button (active low). Wait for release first,
  // otherwise the level-sensed pin wakes the MCU immediately.
  void powerOff() override {
  #ifdef PIN_USER_BTN
    pinMode(PIN_USER_BTN, INPUT_PULLUP);
    uint32_t t0 = millis();
    while (digitalRead(PIN_USER_BTN) == LOW && millis() - t0 < 10000) delay(10);
    delay(50);  // debounce
    nrf_gpio_cfg_sense_input(g_ADigitalPinMap[PIN_USER_BTN], NRF_GPIO_PIN_PULLUP, NRF_GPIO_PIN_SENSE_LOW);
  #endif
    NRF52Board::powerOff();
  }
};
