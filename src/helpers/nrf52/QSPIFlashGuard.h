#pragma once

// Pre-mount check for the external QSPI NOR used by CustomLFS_QSPIFlash.
//
// CustomLFS_QSPIFlash::begin() formats the chip whenever the mount fails, and
// continues with a 1 MB default geometry when the JEDEC ID is unknown. This
// probe runs before it and allows begin() only when a format cannot destroy
// existing data: the chip is a known part and either holds a LittleFS
// superblock or is fully erased. Read-only: it never writes or erases.

#if defined(NRF52840_XXAA) && defined(PIN_QSPI_SCK)

#include <Arduino.h>
#include <string.h>
#include <nrfx_qspi.h>

#ifndef QSPI_GUARD_SIZE
  #define QSPI_GUARD_SIZE (2u * 1024u * 1024u)   // 16 Mbit
#endif

enum QSPIGuardResult : uint8_t {
  QSPI_GUARD_OK_LFS = 0,     // known chip, LittleFS superblock found
  QSPI_GUARD_OK_BLANK,       // known chip, every byte reads 0xFF
  QSPI_GUARD_INIT_FAILED,    // QSPI peripheral did not start
  QSPI_GUARD_NO_CHIP,        // JEDEC 00 00 00 / FF FF FF
  QSPI_GUARD_UNKNOWN_CHIP,   // JEDEC not in the allow list
  QSPI_GUARD_FOREIGN_DATA,   // not blank and no LittleFS superblock
  QSPI_GUARD_READ_ERROR,
};

struct QSPIGuardInfo {
  uint8_t jedec[3];
  QSPIGuardResult result;
};

static inline bool qspiGuardAllowsMount(QSPIGuardResult r) {
  return r == QSPI_GUARD_OK_LFS || r == QSPI_GUARD_OK_BLANK;
}

// T-Echo / T-Echo Plus ship with either part (LILYGO hardware docs).
static inline bool qspiGuardKnownChip(const uint8_t* id) {
  static const uint8_t known[][3] = {
    {0xBA, 0x60, 0x15},   // Zetta ZD25WQ16B, 2 MB
    {0xC2, 0x28, 0x15},   // Macronix MX25R1635F, 2 MB
  };
  for (auto& k : known) {
    if (memcmp(id, k, 3) == 0) return true;
  }
  return false;
}

static inline bool qspiGuardHasLfsMagic(const uint8_t* buf, size_t len) {
  static const char magic[] = "littlefs";
  for (size_t i = 0; i + 8 <= len; i++) {
    if (memcmp(buf + i, magic, 8) == 0) return true;
  }
  return false;
}

static inline QSPIGuardInfo qspiGuardProbe() {
  QSPIGuardInfo info;
  memset(&info, 0, sizeof(info));
  info.result = QSPI_GUARD_INIT_FAILED;

  nrfx_qspi_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.pins.sck_pin = g_ADigitalPinMap[PIN_QSPI_SCK];
  cfg.pins.csn_pin = g_ADigitalPinMap[PIN_QSPI_CS];
  cfg.pins.io0_pin = g_ADigitalPinMap[PIN_QSPI_IO0];
  cfg.pins.io1_pin = g_ADigitalPinMap[PIN_QSPI_IO1];
  cfg.pins.io2_pin = g_ADigitalPinMap[PIN_QSPI_IO2];
  cfg.pins.io3_pin = g_ADigitalPinMap[PIN_QSPI_IO3];
  cfg.prot_if.readoc = NRF_QSPI_READOC_FASTREAD;   // single line, same as CustomLFS
  cfg.prot_if.writeoc = NRF_QSPI_WRITEOC_PP;
  cfg.prot_if.addrmode = NRF_QSPI_ADDRMODE_24BIT;
  cfg.phy_if.sck_freq = NRF_QSPI_FREQ_32MDIV2;     // 16 MHz
  cfg.phy_if.spi_mode = NRF_QSPI_MODE_0;
  cfg.irq_priority = 7;

  if (nrfx_qspi_init(&cfg, NULL, NULL) != NRFX_SUCCESS) {
    return info;   // blocking mode: no event handler
  }

  nrf_qspi_cinstr_conf_t ci;
  memset(&ci, 0, sizeof(ci));
  ci.io2_level = true;
  ci.io3_level = true;

  // Release from deep power-down (0xAB); harmless if the chip is awake.
  ci.opcode = 0xAB;
  ci.length = NRF_QSPI_CINSTR_LEN_1B;
  nrfx_qspi_cinstr_xfer(&ci, NULL, NULL);
  delayMicroseconds(100);

  ci.opcode = 0x9F;   // JEDEC ID
  ci.length = NRF_QSPI_CINSTR_LEN_4B;
  if (nrfx_qspi_cinstr_xfer(&ci, NULL, info.jedec) != NRFX_SUCCESS) {
    info.result = QSPI_GUARD_READ_ERROR;
  } else if ((info.jedec[0] == 0x00 && info.jedec[1] == 0x00 && info.jedec[2] == 0x00) ||
             (info.jedec[0] == 0xFF && info.jedec[1] == 0xFF && info.jedec[2] == 0xFF)) {
    info.result = QSPI_GUARD_NO_CHIP;
  } else if (!qspiGuardKnownChip(info.jedec)) {
    info.result = QSPI_GUARD_UNKNOWN_CHIP;
  } else {
    static uint32_t buf[256];   // 1 KB, word aligned for EasyDMA
    uint8_t* b = (uint8_t*)buf;
    info.result = QSPI_GUARD_READ_ERROR;

    // LittleFS v1 keeps its superblock pair in blocks 0 and 1 (4 KB each).
    bool lfs = false, ok = true;
    for (uint32_t addr = 0; addr < 0x2000 && ok; addr += 0x1000) {
      ok = nrfx_qspi_read(buf, sizeof(buf), addr) == NRFX_SUCCESS;
      if (ok && qspiGuardHasLfsMagic(b, sizeof(buf))) lfs = true;
    }
    if (ok && lfs) {
      info.result = QSPI_GUARD_OK_LFS;
    } else if (ok) {
      // No superblock: allow a first-time format only if the whole chip is erased.
      bool blank = true;
      for (uint32_t addr = 0; addr < QSPI_GUARD_SIZE && ok && blank; addr += sizeof(buf)) {
        ok = nrfx_qspi_read(buf, sizeof(buf), addr) == NRFX_SUCCESS;
        for (size_t i = 0; ok && i < sizeof(buf) / 4; i++) {
          if (buf[i] != 0xFFFFFFFFu) { blank = false; break; }
        }
      }
      if (ok) info.result = blank ? QSPI_GUARD_OK_BLANK : QSPI_GUARD_FOREIGN_DATA;
    }
  }

  nrfx_qspi_uninit();
  return info;
}

#endif
