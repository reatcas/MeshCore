#include "UITask.h"
#include <helpers/TxtDataHelpers.h>
#include "target.h"
#include <time.h>
#include <RTClib.h>
#ifdef ENABLE_WIFI_INTERFACE
  #include <WiFi.h>
#endif

#ifndef AUTO_OFF_MILLIS
  #define AUTO_OFF_MILLIS     15000   // 15 seconds
#endif
#define BOOT_SCREEN_MILLIS   3000   // 3 seconds

#ifdef PIN_STATUS_LED
#define LED_ON_MILLIS     20
#define LED_ON_MSG_MILLIS 200
#define LED_CYCLE_MILLIS  4000
#endif

#define LONG_PRESS_MILLIS   1200
#ifndef UI_HOLD_MILLIS
  #define UI_HOLD_MILLIS    600     // dashboard: hold to select
#endif

// Used both for recent adverts and discovered nodes
#ifndef UI_RECENT_LIST_SIZE
  #define UI_RECENT_LIST_SIZE 4
#endif

#if UI_HAS_JOYSTICK || UI_HAS_ROTARY_INPUT
  #define PRESS_LABEL "press Enter"
#else
  #define PRESS_LABEL "long press"
#endif

// Copied from simple_repeater
#define CTL_TYPE_NODE_DISCOVER_REQ      0x80
#define CTL_TYPE_NODE_DISCOVER_RESP     0x90

#include "icons.h"

#if UI_EINK_DASHBOARD
  #include <helpers/ui/EinkDashboard.h>
  #include <helpers/ui/EinkScreens.h>
  #include <helpers/AdvertDataHelpers.h>
  #include <qrcode.h>
  #if defined(NRF52_PLATFORM) && defined(BLE_PIN_CODE)
    #include <bluefruit.h>
  #endif
  // set by the app when the external flash holds contacts/channels (see companion main.cpp)
  __attribute__((weak)) bool ui_ext_storage_ok = false;
  static const float ZOOM_STEPS[] = { 0, 500, 1000, 2500, 5000, 10000, 50000 };   // radar range, 0 = auto
#endif

#ifndef BATT_MIN_MILLIVOLTS
  #define BATT_MIN_MILLIVOLTS 3000
#endif
#ifndef BATT_MAX_MILLIVOLTS
  #define BATT_MAX_MILLIVOLTS 4200
#endif

static int battPercent(int mv) {
  int pct = ((mv - BATT_MIN_MILLIVOLTS) * 100) / (BATT_MAX_MILLIVOLTS - BATT_MIN_MILLIVOLTS);
  return pct < 0 ? 0 : (pct > 100 ? 100 : pct);
}

#if UI_EINK_DASHBOARD
#define SOS_COUNTDOWN_MS   5000UL
#define SOS_REPEAT_MS      300000UL
#define SOS_MAX_FAVS       8          // favourites per round
#define SHARE_EVERY_MS     120000UL
#define SHARE_MAX_FIX_AGE  600        // seconds
#define LOW_BATT_PCT       20
#define MIN_VALID_EPOCH    1735689600UL   // 2025-01-01: the clock has been set

static const char* const QUICK_REPLIES[] = { "OK", "On my way", "I'm here", "Wait for me", "Call me", "Need help", "Share location" };   // last: not a text, opens the share options
static const char* const SHARE_OPTIONS[] = { "15 minutes", "1 hour", "Stop sharing" };
static const uint8_t SHARE_MINUTES[] = { 15, 60 };
static const char* const QUIET_NAMES[] = { "Off", "22:00 - 7:00", "23:00 - 7:00", "0:00 - 8:00" };
static const uint8_t QUIET_FROM[] = { 0, 22, 23, 0 }, QUIET_TO[] = { 0, 7, 7, 8 };
static const char* const ALARM_NAMES[] = { "Off", "6:00", "6:30", "7:00", "7:30", "8:00", "8:30", "9:00" };
#define N_OF(a)  ((int)(sizeof(a) / sizeof((a)[0])))
static int alarmMinutes(int idx) { return idx > 0 && idx < N_OF(ALARM_NAMES) ? 330 + idx * 30 : -1; }

static bool due(unsigned long t) { return (long)(millis() - t) >= 0; }   // safe across the millis() wrap

// equirectangular approximation (fine for mesh ranges); float + table trig keeps libm out of flash
static float distBearing(float lat1, float lon1, float lat2, float lon2, float& bearing) {
  const float M_PER_DEG = 111195.0f;   // 6371 km * pi / 180
  float north = (lat2 - lat1) * M_PER_DEG;
  float east = (lon2 - lon1) * M_PER_DEG * dash::fcos((lat1 + lat2) * 0.5f);
  bearing = dash::fbearing(east, north);
  return sqrtf(north * north + east * east);
}
#endif

class SplashScreen : public UIScreen {
  UITask* _task;
  unsigned long dismiss_after;
  char _version_info[12];
  const char* _build_date;

public:
  SplashScreen(UITask* task, const char* ver, const char* build_date) : _task(task) {
    // strip off dash and commit hash by changing dash to null terminator
    // e.g: v1.2.3-abcdef -> v1.2.3
    const char *dash = strchr(ver, '-');

    int len = dash ? dash - ver : strlen(ver);
    if (len >= sizeof(_version_info)) len = sizeof(_version_info) - 1;
    memcpy(_version_info, ver, len);
    _version_info[len] = 0;

    _build_date = build_date;

    dismiss_after = millis() + BOOT_SCREEN_MILLIS;
  }

  int render(DisplayDriver& display) override {
    // meshcore logo
    display.setColor(UIColor::corp_blue);
    int logoWidth = 128;
    display.drawXbm((display.width() - logoWidth) / 2, 3, meshcore_logo, logoWidth, 13);

    // meshcore website
    const char* website = "https://meshcore.io";
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    uint16_t websiteWidth = display.getTextWidth(website);
    display.setCursor((display.width() - websiteWidth) / 2, 22);
    display.print(website);

#ifdef UI_SPLASH_EDITION
    const int ver_y = 33, date_y = 43;   // make room for the hardware edition line
#else
    const int ver_y = 35, date_y = 48;
#endif
    // version info
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, ver_y, _version_info);

    display.setColor(UIColor::secondary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, date_y, _build_date);

#ifdef UI_SPLASH_EDITION
    // which hardware this build is for, e.g. "T-Echo Plus edition"
    display.setColor(UIColor::primary_txt);
    display.drawTextCentered(display.width()/2, 54, UI_SPLASH_EDITION);
#endif

    return 1000;
  }

  void poll() override {
    if (millis() >= dismiss_after) {
      _task->gotoHomeScreen();
    }
  }
};

#if ENV_INCLUDE_GPS == 1
// exact period with the largest unit that divides it: "30s", "5m", "2h"
static void formatGpsPeriod(char* buf, size_t size, uint32_t seconds) {
  if (seconds % 3600 == 0) {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  } else if (seconds % 60 == 0) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  }
}

// age of the last fix, rounded down to a single unit: "45s", "12m", "3h"
static void formatFixAge(char* buf, size_t size, uint32_t seconds) {
  if (seconds < 60) {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  } else if (seconds < 3600) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  }
}
#endif

struct AdvertPath {
  char    name[32];
  uint32_t recv_timestamp;
};

class HomeScreen : public UIScreen {
  enum HomePage {
    FIRST,
#if UI_EINK_DASHBOARD
    CHATS,
#endif
#if UI_EINK_DASHBOARD && ENV_INCLUDE_GPS == 1
    RADAR,
#endif
    RECENT,
    RADIO,
#ifdef BLE_PIN_CODE
    BLUETOOTH,
#endif
    ADVERT,
#if ENV_INCLUDE_GPS == 1
    GPS,
#endif
#if UI_SENSORS_PAGE == 1
    SENSORS,
#endif
#if UI_DISCOVER_SCREEN
    DISCOVERY,
#endif
#if UI_EINK_DASHBOARD
    MESH,
    DEVICE,
#endif
#ifndef UI_NO_HIBERNATE
    SHUTDOWN,
#endif
    Count    // keep as last
  };

  UITask* _task;
  mesh::RTCClock* _rtc;
  SensorManager* _sensors;
  NodePrefs* _node_prefs;
  uint8_t _page;
  bool _shutdown_init;
  int recent_next_idx;
  AdvertPath recent[UI_RECENT_LIST_SIZE];
#if UI_DISCOVER_SCREEN
  DiscoveredNode discovered[DISCOVERED_NODES_TABLE_SIZE]; // not circular, latest discovered nodes are not kept
  uint32_t disc_node_req_tag = 0;
  uint32_t disc_nodes_count = 0;
  uint32_t discovery_req_time = 0;
  float _hd_lat = 0, _hd_lon = 0, _heading = 0;   // radar heading from GPS movement (no compass on board)
  unsigned long _heading_ms = 0;
#endif

  void renderBatteryIndicator(DisplayDriver& display, uint16_t batteryMilliVolts) {
    int batteryPercentage = battPercent(batteryMilliVolts);

    // battery icon
    int iconWidth = 24;
    int iconHeight = 10;
    int iconX = display.width() - iconWidth - 5; // Position the icon near the top-right corner
    int iconY = 0;
    display.setColor(UIColor::title_txt);

    // battery outline
    display.drawRect(iconX, iconY, iconWidth, iconHeight);

    // battery "cap"
    display.fillRect(iconX + iconWidth, iconY + (iconHeight / 4), 3, iconHeight / 2);

    // fill the battery based on the percentage
    int fillWidth = (batteryPercentage * (iconWidth - 4)) / 100;
    display.fillRect(iconX + 2, iconY + 2, fillWidth, iconHeight - 4);

    // while charging, show a bolt (or a plug once full) just left of the battery,
    // keeping the fill bar itself clean and uninterrupted
    bool charging = board.isExternalPowered();
    if (charging) {
      // There's no charge-complete signal on most boards, so "full" is a high
      // voltage band rather than an exact 100% (a real pack rarely reads 4.2V).
      const int BATT_FULL_PCT = 95;
      const uint8_t* symbol = (batteryPercentage >= BATT_FULL_PCT) ? plug_icon : charging_icon;
      display.setColor(UIColor::title_txt);
      display.drawXbm(iconX - 9, iconY + 1, symbol, 8, 8);
    }

    // show muted icon if buzzer is muted (shifted further left when the charging
    // icon already occupies the slot immediately left of the battery)
#ifdef PIN_BUZZER
    if (_task->isBuzzerQuiet()) {
      display.setColor(UIColor::warning_txt);
      display.drawXbm(iconX - (charging ? 18 : 9), iconY + 1, muted_icon, 8, 8);
    }
#endif

#if UI_HAS_JOYSTICK
    // show lock icon left of the other icons when buttons are locked
    if (_task->isLocked()) {
      int x = iconX - (charging ? 18 : 9);
  #ifdef PIN_BUZZER
      if (_task->isBuzzerQuiet()) x -= 9;
  #endif
      display.setColor(UIColor::title_txt);
      display.drawXbm(x, iconY + 1, lock_icon, 8, 8);
    }
#endif
  }

  CayenneLPP sensors_lpp;
  int sensors_nb = 0;
  bool sensors_scroll = false;
  int sensors_scroll_offset = 0;
  int next_sensors_refresh = 0;

  void refresh_sensors() {
    if (millis() > next_sensors_refresh) {
      sensors_lpp.reset();
      sensors_nb = 0;
      sensors_lpp.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      sensors.querySensors(0xFF, sensors_lpp);
      LPPReader reader (sensors_lpp.getBuffer(), sensors_lpp.getSize());
      uint8_t channel, type;
      while(reader.readHeader(channel, type)) {
        reader.skipData(type);
        sensors_nb ++;
      }
      sensors_scroll = sensors_nb > UI_RECENT_LIST_SIZE;
      if (display.isEink()) // preserve eink displays
        next_sensors_refresh = millis() + 60000; // refresh sensor values every 1 min
      else
        next_sensors_refresh = millis() + 5000; // refresh sensor values every 5 sec
    }
  }

#if UI_EINK_DASHBOARD
  int _zoom = 0;   // index in ZOOM_STEPS
  float _temp = NAN, _hum = NAN, _press = NAN;
  float _press_hist[19];       // one sample per 10 min -> 3 h window
  int _press_n = 0;
  unsigned long _next_env = 0, _next_press = 0;

  bool isDashPage() const {
    if (_page == HomePage::FIRST || _page == HomePage::CHATS) return true;
    if (_page == HomePage::MESH || _page == HomePage::DEVICE) return true;
  #if ENV_INCLUDE_GPS == 1
    if (_page == HomePage::RADAR) return true;
  #endif
    return false;
  }

  void refreshEnv() {
    if (_next_env && millis() < _next_env) return;
    _next_env = millis() + 60000;
    _temp = _hum = _press = NAN;
    CayenneLPP lpp(160);
    sensors.querySensors(0xFF, lpp);
    LPPReader r(lpp.getBuffer(), lpp.getSize());
    uint8_t ch, type;
    while (r.readHeader(ch, type)) {
      float v;
      if (type == LPP_TEMPERATURE && isnan(_temp)) { r.readTemperature(v); _temp = v; }
      else if (type == LPP_RELATIVE_HUMIDITY && isnan(_hum)) { r.readRelativeHumidity(v); _hum = v; }
      else if (type == LPP_BAROMETRIC_PRESSURE && isnan(_press)) { r.readPressure(v); _press = v; }
      else r.skipData(type);
    }
    if (!isnan(_press) && millis() >= _next_press) {
      _next_press = millis() + 600000;
      const int N = sizeof(_press_hist) / sizeof(_press_hist[0]);
      if (_press_n < N) _press_hist[_press_n++] = _press;
      else { memmove(_press_hist, _press_hist + 1, (N - 1) * sizeof(float)); _press_hist[N - 1] = _press; }
    }
  }

  int _batt_shown = -1;

  void fillContacts(DashData& s, uint32_t now) {
    BaseChatMesh* mesh = _task->getMesh();
    s.contacts = mesh->getNumContacts();
    ContactsIterator it = mesh->startContactsIterator();
    ContactInfo c;
    while (it.hasNext(mesh, c)) {
      if (c.isEmptySlot()) continue;
      if (now > c.lastmod && now - c.lastmod < 24 * 3600) s.active++;
      if (!s.has_pos || (c.gps_lat == 0 && c.gps_lon == 0)) continue;
      DashNode n;
      n.dist_m = distBearing(s.lat, s.lon, c.gps_lat / 1e6f, c.gps_lon / 1e6f, n.bearing);
      n.type = c.type;
      dash::latinize(n.name, c.name, sizeof(n.name));
      // insertion into the nearest list
      int i = s.n_nodes < DASH_MAX_NEAR ? s.n_nodes++ : DASH_MAX_NEAR;
      while (i > 0 && s.nodes[i - 1].dist_m > n.dist_m) {
        if (i < DASH_MAX_NEAR) s.nodes[i] = s.nodes[i - 1];
        i--;
      }
      if (i < DASH_MAX_NEAR) s.nodes[i] = n;
    }
  }

  int renderDashboard(DisplayDriver& display) {
    static constexpr uint32_t MIN_VALID_RTC_EPOCH = 1735689600UL;
    DashData s;
    memset(&s, 0, sizeof(s));
    dash::latinize(s.name, _node_prefs->node_name, sizeof(s.name));
    // hysteresis: ADC noise would otherwise flip the % and trigger an e-ink refresh every cycle
    int pct = battPercent(_task->getBattMilliVolts());
    if (_batt_shown < 0 || pct >= _batt_shown + 2 || pct <= _batt_shown - 2 || pct == 100 || pct == 0) _batt_shown = pct;
    s.batt_pct = _batt_shown;
    s.charging = board.isExternalPowered();
    s.ble_on = _task->isBluetoothEnabled();
    s.phone = _task->hasConnection();
    s.light = _task->lightBadge();
    s.light_secs = _task->lightSecs();
    s.sos = _task->sosState() == SOS_ACTIVE;

    uint32_t now = _rtc->getCurrentTime();
    if (now >= MIN_VALID_RTC_EPOCH) {
      DateTime dt((uint32_t)((int64_t)now + (int64_t)(_node_prefs->tz_offset * 3600.0f)));
      snprintf(s.time_str, sizeof(s.time_str), "%02d:%02d", dt.hour(), dt.minute());
      static const char* const WD[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
      static const char* const MO[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
      snprintf(s.date_str, sizeof(s.date_str), "%s %d %s", WD[dt.dayOfTheWeek() % 7], dt.day(), MO[(dt.month() + 11) % 12]);
    }

    LocationProvider* nmea = sensors.getLocationProvider();
    s.gps = DASH_GPS_NONE;
    if (nmea != NULL) {
      s.sats = nmea->satellitesCount();
      if (!_task->getGPSState()) s.gps = DASH_GPS_OFF;
      else s.gps = nmea->getLastFixAge() < 600 ? DASH_GPS_FIX : DASH_GPS_SEARCH;
      if (nmea->getLastFixAge() != UINT32_MAX) {
        s.has_pos = true;
        s.lat = nmea->getLatitude() / 1e6;
        s.lon = nmea->getLongitude() / 1e6;
      }
    }
    if (s.gps == DASH_GPS_FIX && s.has_pos) {   // course over ground: bearing of the last 20+ m moved
      if (_hd_lat == 0 && _hd_lon == 0) { _hd_lat = s.lat; _hd_lon = s.lon; }
      float b;
      if (distBearing(_hd_lat, _hd_lon, s.lat, s.lon, b) > 20) {
        _heading = b; _heading_ms = millis(); _hd_lat = s.lat; _hd_lon = s.lon;
      }
      if (_heading_ms && millis() - _heading_ms < 60000) { s.has_heading = true; s.heading = _heading; }
    }
    if (!s.has_pos && (sensors.node_lat != 0 || sensors.node_lon != 0)) {   // manually set position
      s.has_pos = true;
      s.lat = sensors.node_lat;
      s.lon = sensors.node_lon;
    }

    s.unread = _task->getUnreadCount();
    char senders[DASH_MAX_SENDERS][24];
    s.n_senders = _task->getUnreadSenders(senders, DASH_MAX_SENDERS);
    for (int i = 0; i < s.n_senders && i < DASH_MAX_SENDERS; i++) {
      dash::latinize(s.senders[i], senders[i], sizeof(s.senders[i]));
    }
    s.alerts = _task->getAlertCount();
    s.last_age = -1;
    {   // newest message for the Home card: unread text preview, sender and age
      const FeedItem* f = NULL;
      if (_task->getFeed(&f, 1, 0) == 1 && f && (f->kind == FEED_DM || f->kind == FEED_CHANNEL)) {
        if (s.unread > 0 && f->unread) dash::latinize(s.preview, f->text, sizeof(s.preview));
        dash::latinize(s.last_from, f->from, sizeof(s.last_from));
        if (now >= MIN_VALID_RTC_EPOCH && f->ts > 0 && f->ts <= now) s.last_age = (int)(now - f->ts);
      }
    }

    refreshEnv();
    // weather tile only with a real environment sensor: a temperature alone (or all-zero readings
    // from a misbehaving bus) is not enough, it also needs a plausible pressure or humidity
    bool press_ok = !isnan(_press) && _press > 300.0f && _press < 1100.0f;
    bool hum_ok = !isnan(_hum) && _hum > 0.5f && _hum <= 100.0f;
    s.has_env = !isnan(_temp) && (press_ok || hum_ok);
    if (s.has_env) {
      s.temp_c = _temp;
      s.hum = isnan(_hum) ? 0 : _hum;
      s.press_hpa = isnan(_press) ? 0 : _press;
      float delta = _press_n > 1 ? _press_hist[_press_n - 1] - _press_hist[0] : 0;
      s.press_trend = delta >= 1.0f ? 1 : (delta <= -1.0f ? -1 : 0);
      // simple barometric forecast: absolute level + 3h tendency
      if (isnan(_press)) s.wx = DASH_WX_PARTLY;
      else if (delta <= -3.0f && _press < 1005) s.wx = DASH_WX_STORM;
      else if (_press < 1000 || delta <= -2.0f) s.wx = DASH_WX_RAIN;
      else if (_press < 1010 || delta < -0.5f) s.wx = DASH_WX_CLOUD;
      else if (_press < 1020) s.wx = DASH_WX_PARTLY;
      else s.wx = DASH_WX_SUN;
    }
    s.last_snr = radio_driver.getLastSNR();
    s.last_rssi = (int)radio_driver.getLastRSSI();
    s.heard_secs = _task->heardSecs();

    s.freq = _node_prefs->freq;
    s.bw = _node_prefs->bw;
    s.sf = _node_prefs->sf;

    if (s.has_pos && (_node_prefs->ui_spot_lat != 0 || _node_prefs->ui_spot_lon != 0)) {
      s.has_spot = true;
      s.spot_m = distBearing(s.lat, s.lon, _node_prefs->ui_spot_lat / 1e6f, _node_prefs->ui_spot_lon / 1e6f, s.spot_brg);
    }
    fillContacts(s, now);
    if (ZOOM_STEPS[_zoom] > 0) {
      s.range_m = ZOOM_STEPS[_zoom];
    } else {   // auto: fit the 3rd nearest node, farther ones sit on the outer ring
      static const float nice[] = { 250, 500, 1000, 2500, 5000, 10000, 25000, 50000, 100000, 250000 };
      float want = s.n_nodes == 0 ? (s.has_spot ? s.spot_m * 1.1f : 1000) : s.nodes[s.n_nodes < 3 ? s.n_nodes - 1 : 2].dist_m * 1.1f;
      s.range_m = nice[sizeof(nice) / sizeof(nice[0]) - 1];
      for (float r : nice) if (r >= want) { s.range_m = r; break; }
    }

    s.page = s.n_pages = 0;
    for (int i = 0; i < HomePage::Count; i++) {
      if (pageHidden(i)) continue;
      if (i < _page) s.page++;
      s.n_pages++;
    }
    uint32_t up = millis() / 1000;
    if (_page == HomePage::FIRST) dash::renderHome(display, s);
    else if (_page == HomePage::CHATS) {
      const FeedItem* items[4];
      static FeedItem tmp[4];
      int n = _task->getFeed(items, 4);
      for (int i = 0; i < n; i++) { dash::latinizeItem(tmp[i], *items[i]); items[i] = &tmp[i]; }
      DashChan chans[4];
      int n_ch = _task->getChannelUnread(chans, 4);
      dash::renderChatsPage(display, s, items, n, now, chans, n_ch);
    } else if (_page == HomePage::MESH) {
      DashMesh m;
      memset(&m, 0, sizeof(m));
      m.freq = _node_prefs->freq; m.bw = _node_prefs->bw; m.sf = _node_prefs->sf; m.cr = _node_prefs->cr;
      m.tx_dbm = _node_prefs->tx_power_dbm;
      m.noise_floor = radio_driver.getNoiseFloor();
      m.last_rssi = (int)radio_driver.getLastRSSI();
      m.last_snr = radio_driver.getLastSNR();
  #if UI_DISCOVER_SCREEN
      m.scanning = discovery_req_time != 0 && millis() < discovery_req_time + 5000;
      for (uint32_t i = 0; i < disc_nodes_count && m.n_rep < 3; i++) {
        auto a = &discovered[i];
        char nm[32];
        if (a->name[0] == 0) mesh::Utils::toHex(nm, a->pubkey_prefix, 4);
        else StrHelper::strncpy(nm, a->name, sizeof(nm));
        dash::latinize(m.rep[m.n_rep].name, nm, sizeof(m.rep[0].name));
        m.rep[m.n_rep++].snr = a->snr_in;
      }
  #endif
      dash::renderMesh(display, s, m);
      if (m.scanning) return 1500;
    } else if (_page == HomePage::DEVICE) {
      DashDevice v;
      memset(&v, 0, sizeof(v));
      StrHelper::strncpy(v.name, s.name, sizeof(v.name));
      v.batt_mv = _task->getBattMilliVolts();
      v.batt_pct = s.batt_pct;
      v.charging = s.charging;
      v.ble = _task->bleState();
      v.pin = _task->getBLEPinValue();
      v.contacts = s.contacts;
  #ifdef MAX_CONTACTS
      v.max_contacts = MAX_CONTACTS;
  #endif
      v.hours_left = _task->battHoursLeft();
      v.uptime_s = up - (up % 60);   // minute resolution: avoids a panel refresh every cycle
      v.ext_storage = ui_ext_storage_ok;
      v.version = _task->getVersion();
      v.model = _task->getModelName();
      dash::renderDevice(display, s, v);
    }
    else dash::renderRadar(display, s);
    return 15000;   // unchanged frames are skipped by the e-ink driver's CRC check
  }
#endif

  // with the dashboard, these pages' actions live in the long-press menu
  bool pageHidden(int p) const {
#if UI_EINK_DASHBOARD
    // classic text pages are folded into Chats / Mesh / Device and the long-press menu
    if (p == HomePage::RECENT || p == HomePage::RADIO || p == HomePage::ADVERT) return true;
  #ifdef BLE_PIN_CODE
    if (p == HomePage::BLUETOOTH) return true;
  #endif
  #if ENV_INCLUDE_GPS == 1
    if (p == HomePage::GPS) return true;
  #endif
  #if UI_SENSORS_PAGE == 1
    if (p == HomePage::SENSORS) return true;
  #endif
  #if UI_DISCOVER_SCREEN
    if (p == HomePage::DISCOVERY) return true;
  #endif
  #ifndef UI_NO_HIBERNATE
    if (p == HomePage::SHUTDOWN) return true;
  #endif
#endif
    return false;
  }

#if UI_EINK_DASHBOARD
public:
  const char* primaryAction(char* val, int n) override {
  #if ENV_INCLUDE_GPS == 1
    if (_page == HomePage::RADAR) {
      if (ZOOM_STEPS[_zoom] == 0) snprintf(val, n, "Auto");
      else dash::fmtDist(val, n, ZOOM_STEPS[_zoom]);
      return "Radar zoom";
    }
  #endif
  #if UI_DISCOVER_SCREEN
    if (_page == HomePage::DISCOVERY || _page == HomePage::MESH) return "Scan repeaters";
  #endif
    if (_page == HomePage::CHATS && _task->getFeedCount() > 0) return "Open chat";
    if (_page == HomePage::DEVICE) return "Bluetooth & PIN";
    return NULL;
  }

  const char* secondaryAction(char* val, int n) override {
    if (_page == HomePage::FIRST || _page == HomePage::CHATS) {
      MsgTarget t = _task->sendTarget();
      dash::latinize(val, t.valid ? t.name : "Choose who", n);
      return "Write message";
    }
  #if ENV_INCLUDE_GPS == 1
    if (_page == HomePage::RADAR) return "Save spot";
  #endif
    return NULL;
  }

  const char* tertiaryAction(char* val, int n) override {
  #if ENV_INCLUDE_GPS == 1
    if (_page == HomePage::RADAR && (_node_prefs->ui_spot_lat != 0 || _node_prefs->ui_spot_lon != 0)) return "Clear spot";
  #endif
    return NULL;
  }
#endif

public:
  void resetPage() { _page = HomePage::FIRST; }
  HomeScreen(UITask* task, mesh::RTCClock* rtc, SensorManager* sensors, NodePrefs* node_prefs)
     : _task(task), _rtc(rtc), _sensors(sensors), _node_prefs(node_prefs), _page(0),
       _shutdown_init(false), sensors_lpp(200)
  {
    memset(recent, 0, sizeof(recent));
    recent_next_idx = 0;
  }

  void addToRecents(ContactInfo &contact) {
    auto p = &recent[recent_next_idx];
    recent_next_idx = (recent_next_idx + 1) % UI_RECENT_LIST_SIZE;

    StrHelper::strncpy(p->name, contact.name, sizeof(p->name));
    p->recv_timestamp = _rtc->getCurrentTime();
  }

#if UI_DISCOVER_SCREEN
  bool sendDiscoverRequest() {
    uint8_t cmd_bytes[6];
    cmd_bytes[0] = CTL_TYPE_NODE_DISCOVER_REQ | 1; // DISCOVER_REQ | prefix only
    cmd_bytes[1] = 0xFF;     // Repeaters
    _task->getMesh()->getRNG()->random((uint8_t *) &disc_node_req_tag, 4);  // generate random tag
    memcpy(&cmd_bytes[2], &disc_node_req_tag, 4);
    disc_nodes_count = 0;
    mesh::Packet* req = _task->getMesh()->createControlData(cmd_bytes, sizeof(cmd_bytes));
    if (req) {
      _task->getMesh()->sendZeroHop(req);
      discovery_req_time = millis();
      return true;
    }
    return false;
  }

  void handleDiscoverResponse(const mesh::Packet* packet) {
    if (disc_nodes_count < DISCOVERED_NODES_TABLE_SIZE && memcmp(&packet->payload[2], &disc_node_req_tag, 4) == 0) {
      auto d = &discovered[disc_nodes_count++];
      memcpy(d->pubkey_prefix, &packet->payload[6], 8);
      d->type = packet->payload[0] & 0xF;
      d->snr_out = ((int8_t)packet->payload[1]) / 4.0;
      d->snr_in = radio_driver.getLastSNR();
      ContactInfo* c = _task->getMesh()->lookupContactByPubKey(&packet->payload[6], 8);
      if (c != NULL) {
        strncpy(d->name, c->name, 32);
      } else {
        d->name[0] = 0;
      }
    }
  }
#endif

  void poll() override {
    if (_shutdown_init && !_task->isButtonPressed()) {  // must wait for USR button to be released
      _task->shutdown();
    }
  }

  int render(DisplayDriver& display) override {
#if UI_EINK_DASHBOARD
    if (isDashPage() && display.setNativeMode(true)) {
      if (display.width() >= 200 && display.height() >= 200) return renderDashboard(display);
      display.setNativeMode(false);   // panel too small, fall back to the classic page
    }
#endif
    display.setColor(UIColor::title_bkg);
    display.fillRect(0, 0, display.width(), 12);
    char tmp[80];
    // node name
    display.setTextSize(1);
    display.setColor(UIColor::title_txt);
    char filtered_name[sizeof(_node_prefs->node_name)];
    display.translateUTF8ToBlocks(filtered_name, _node_prefs->node_name, sizeof(filtered_name));
    display.setCursor(0, 2);
    display.print(filtered_name);

    // battery voltage
    renderBatteryIndicator(display, _task->getBattMilliVolts());

    // curr page indicator
    if (UIColor::title_bkg == UIColor::window_bkg) {
      display.setColor(UIColor::title_txt);
    } else {
      display.setColor(UIColor::title_bkg);
    }
    int y = 14;
    int x = display.width() / 2 - 5 * (HomePage::Count-1);
    for (uint8_t i = 0; i < HomePage::Count; i++, x += 10) {
      if (i == _page) {
        display.fillRect(x-1, y-1, 4, 4);
      } else {
        display.fillRect(x, y, 2, 2);
      }
    }

    if (_page == HomePage::FIRST) {
      static constexpr uint32_t MIN_VALID_RTC_EPOCH = 1735689600UL; // 2025-01-01 00:00:00 UTC
      uint32_t raw_now = _rtc->getCurrentTime();
      bool rtc_valid = (raw_now >= MIN_VALID_RTC_EPOCH);
      const bool compact_screen = (display.height() < 120);

      char time_str[8] = "--:--";
      char date_str[12] = "";
      if (_node_prefs->ui_show_clock) {
        if (rtc_valid) {
          uint32_t local_now = (uint32_t)((int64_t)raw_now + (int64_t)(_node_prefs->tz_offset * 3600.0f));
          DateTime dt (local_now);
          snprintf(time_str, sizeof(time_str), "%02d:%02d", dt.hour(), dt.minute());
          if (compact_screen) {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%02d", dt.day(), dt.month(), dt.year() % 100);
          } else {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%d", dt.day(), dt.month(), dt.year());
          }
        } else {
          strcpy(date_str, compact_screen ? "--/--/--" : "--/--/----");
        }
      }

      if (_node_prefs->ui_show_clock && compact_screen) {
        display.setColor(UIColor::primary_txt);
        display.setTextSize(1);
        snprintf(tmp, sizeof(tmp), "MSG:%d", _task->getMsgCount());
        display.drawTextLeftAlign(0, 19, tmp);
        display.setColor(UIColor::secondary_txt);
        display.drawTextRightAlign(display.width() - 1, 19, date_str);

        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        display.setTextSize(1);
        display.drawTextCentered(display.width() / 2, 29, time_str);
        IPAddress ip = WiFi.localIP();
        snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
        display.drawTextCentered(display.width() / 2, 40, tmp);
        #else
        display.setTextSize(2);
        display.drawTextCentered(display.width() / 2, 30, time_str);
        #endif

        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 51, "< Connected >");
        } else if (_task->getBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          snprintf(tmp, sizeof(tmp), "Pin:%lu", (unsigned long)_task->getBLEPin());
          display.drawTextCentered(display.width() / 2, 51, tmp);
        }
      } else {
        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        // smaller unread message ui for wifi variants
        display.setTextSize(1);
        sprintf(tmp, "Unread Msg: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #else
        // larger unread message ui for non wifi variants
        display.setTextSize(2);
        sprintf(tmp, "MSG: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #endif
        if (_node_prefs->ui_show_clock) {
          display.setTextSize(3);
          display.drawTextCentered(display.width() / 2, 60, time_str);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 80, date_str);
        }
        #ifdef ENABLE_WIFI_INTERFACE
          IPAddress ip = WiFi.localIP();
          snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 32, tmp);
        #endif
        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          if (_node_prefs->ui_show_clock)
            display.drawTextCentered(display.width() / 2, 110, "< Connected >");
          else
            display.drawTextCentered(display.width() / 2, 43, "< Connected >");
        } else if (_task->getBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          sprintf(tmp, "Pin:%lu", (unsigned long)_task->getBLEPin());
          if (_node_prefs->ui_show_clock) {
            display.setTextSize(1);
            display.drawTextCentered(display.width() / 2, 110, tmp);
          } else {
            display.setTextSize(2);
            display.drawTextCentered(display.width() / 2, 43, tmp);
          }
        }
      }
#if UI_EINK_DASHBOARD && ENV_INCLUDE_GPS == 1
    } else if (_page == HomePage::RADAR) {
      display.setColor(UIColor::primary_txt);
      display.drawTextCentered(display.width() / 2, 32, "Radar: e-ink only");
#endif
    } else if (_page == HomePage::RECENT) {
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0, k = recent_next_idx; i < UI_RECENT_LIST_SIZE; i++, k = (k + 1) % UI_RECENT_LIST_SIZE) {
        auto a = &recent[k];
        if (a->name[0] == 0) continue;  // empty slot
        int secs = _rtc->getCurrentTime() - a->recv_timestamp;
        if (secs < 60) {
          sprintf(tmp, "%ds", secs);
        } else if (secs < 60*60) {
          sprintf(tmp, "%dm", secs / 60);
        } else {
          sprintf(tmp, "%dh", secs / (60*60));
        }

        int timestamp_width = display.getTextWidth(tmp);
        int max_name_width = display.width() - timestamp_width - 1;

        char filtered_recent_name[sizeof(a->name)];
        display.translateUTF8ToBlocks(filtered_recent_name, a->name, sizeof(filtered_recent_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_recent_name);
        display.setCursor(display.width() - timestamp_width - 1, y);
        display.print(tmp);
        y += 11;
      }
      if (y == 20) {
        display.drawTextCentered(display.width() / 2, 32, "No recent adverts");
      }
    } else if (_page == HomePage::RADIO) {
      display.setColor(UIColor::primary_txt);
      display.setTextSize(1);
      // freq / sf
      display.setCursor(0, 20);
      sprintf(tmp, "FQ: %06.3f   SF: %d", _node_prefs->freq, _node_prefs->sf);
      display.print(tmp);

      display.setCursor(0, 31);
      sprintf(tmp, "BW: %03.2f     CR: %d", _node_prefs->bw, _node_prefs->cr);
      display.print(tmp);

      // tx power,  noise floor
      display.setCursor(0, 42);
      sprintf(tmp, "TX: %ddBm", _node_prefs->tx_power_dbm);
      display.print(tmp);
      display.setCursor(0, 53);
      sprintf(tmp, "Noise floor: %d", radio_driver.getNoiseFloor());
      display.print(tmp);
#ifdef BLE_PIN_CODE
    } else if (_page == HomePage::BLUETOOTH) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18,
          _task->isBluetoothEnabled() ? bluetooth_on : bluetooth_off,
          32, 32);
      display.setColor(UIColor::secondary_txt);
      display.setTextSize(1);
      display.drawTextCentered(display.width() / 2, 64 - 11, "toggle: " PRESS_LABEL);
#endif
    } else if (_page == HomePage::ADVERT) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18, advert_icon, 32, 32);
      display.setColor(UIColor::secondary_txt);
      display.drawTextCentered(display.width() / 2, 64 - 11, "advert: " PRESS_LABEL);
#if ENV_INCLUDE_GPS == 1
    } else if (_page == HomePage::GPS) {
      LocationProvider* nmea = sensors.getLocationProvider();
      char buf[50];
      int y = 18;
      bool gps_state = _task->getGPSState();
      bool hw_gps_state = nmea != NULL && nmea->isHardwareEnabled();
      uint32_t period = nmea != NULL ? nmea->getGpsPeriod() : 0;
      char fix_buf[12] = "";
      bool hasFix = false;
      if (nmea != NULL) {
        uint32_t fix_age = nmea->getLastFixAge();
        if (fix_age == UINT32_MAX) {
          strcpy(fix_buf, "no fix");
        } else {
          formatFixAge(fix_buf, sizeof(fix_buf), fix_age);
          hasFix = true;
        }
      }
      if (nmea != NULL && nmea->hasHardwareEnableState() && gps_state != hw_gps_state) {
        strcpy(buf, gps_state ? "gps off(hw)" : "gps off(sw)");
      } else if (!gps_state) {
        strcpy(buf, "gps off");
      } else if (period == 0) {
        strcpy(buf, "gps on");
      } else {
        char per[12];
        formatGpsPeriod(per, sizeof(per), period);
        snprintf(buf, sizeof(buf), "%s (%s)", nmea != NULL && nmea->isActive() ? "active" : "sleep", per);
      }
      display.setColor(UIColor::primary_txt);
      display.drawTextLeftAlign(0, y, buf);
      if (nmea == NULL) {
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "Can't access GPS");
      } else {
        display.setColor(UIColor::primary_txt);
        display.drawTextRightAlign(display.width()-1, y, fix_buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "sat");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%d", nmea->satellitesCount());
        display.drawTextRightAlign(display.width()-1, y, buf);
        if (!hasFix) return 5000;
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "pos");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.4f %.4f",
          nmea->getLatitude()/1000000., nmea->getLongitude()/1000000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "alt");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.2f", nmea->getAltitude()/1000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
      }
#endif
#if UI_SENSORS_PAGE == 1
    } else if (_page == HomePage::SENSORS) {
      int y = 18;
      refresh_sensors();
      if (sensors_nb == 0) {
        display.setColor(UIColor::primary_txt);
        display.drawTextCentered(display.width() / 2, 32, "No sensor readings");
        return 5000;
      }
      char buf[30];
      char name[30];
      LPPReader r(sensors_lpp.getBuffer(), sensors_lpp.getSize());

      for (int i = 0; i < sensors_scroll_offset; i++) {
        uint8_t channel, type;
        r.readHeader(channel, type);
        r.skipData(type);
      }

      for (int i = 0; i < (sensors_scroll?UI_RECENT_LIST_SIZE:sensors_nb); i++) {
        uint8_t channel, type;
        if (!r.readHeader(channel, type)) { // reached end, reset
          r.reset();
          r.readHeader(channel, type);
        }

        display.setCursor(0, y);
        float v;
        switch (type) {
          case LPP_GPS: // GPS
            float lat, lon, alt;
            r.readGPS(lat, lon, alt);
            strcpy(name, "gps"); sprintf(buf, "%.4f %.4f", lat, lon);
            break;
          case LPP_VOLTAGE:
            r.readVoltage(v);
            strcpy(name, "voltage"); sprintf(buf, "%6.2f", v);
            break;
          case LPP_CURRENT:
            r.readCurrent(v);
            strcpy(name, "current"); sprintf(buf, "%.3f", v);
            break;
          case LPP_TEMPERATURE:
            r.readTemperature(v);
            strcpy(name, "temperature"); sprintf(buf, "%.2f", v);
            break;
          case LPP_RELATIVE_HUMIDITY:
            r.readRelativeHumidity(v);
            strcpy(name, "humidity"); sprintf(buf, "%.2f", v);
            break;
          case LPP_BAROMETRIC_PRESSURE:
            r.readPressure(v);
            strcpy(name, "pressure"); sprintf(buf, "%.2f", v);
            break;
          case LPP_ALTITUDE:
            r.readAltitude(v);
            strcpy(name, "altitude"); sprintf(buf, "%.0f", v);
            break;
          case LPP_POWER:
            r.readPower(v);
            strcpy(name, "power"); sprintf(buf, "%6.2f", v);
            break;
          default:
            r.skipData(type);
            strcpy(name, "unk"); sprintf(buf, "");
        }
        display.setCursor(0, y);
        display.setColor(UIColor::secondary_txt);
        display.print(name);
        display.setColor(UIColor::primary_txt);
        display.setCursor(
          display.width()-display.getTextWidth(buf)-1, y
        );
        display.print(buf);
        y = y + 12;
      }
      if (sensors_scroll) sensors_scroll_offset = (sensors_scroll_offset+1)%sensors_nb;
      else sensors_scroll_offset = 0;
#endif
#if UI_DISCOVER_SCREEN
    } else if (_page == HomePage::DISCOVERY) {
      int count = disc_nodes_count;
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0; i < count; i++, y += 11) {
        char name[32];
        auto a = &discovered[i];
        if ((a->name[0] == 0) || !_node_prefs->ui_nd_name) {
          mesh::Utils::toHex(name, a->pubkey_prefix, 4);
        } else {
          strncpy(name, a->name, 32);
        }
        char filtered_name[sizeof(name)];
        char snr_s[12];
        if (strlen(name) <= 8) { // display snr_o
          sprintf(snr_s, "%02.1f>%02.1f", a->snr_out, a->snr_in);
        } else {
          sprintf(snr_s, "%02.1f", a->snr_in);
        }
        int snr_width = display.getTextWidth(snr_s);
        int max_name_width = display.width() - snr_width - 1;
        display.translateUTF8ToBlocks(filtered_name, name, sizeof(filtered_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_name);
        display.setCursor(display.width() - snr_width - 1, y);
        display.print(snr_s);
      }
      if (millis() < discovery_req_time + 5000) {
        return 1000; // more frequent updates just after req
      } else if (count < DISCOVERED_NODES_TABLE_SIZE -1) { // show only 5 sec after last disc
        y = 10 + 11 * DISCOVERED_NODES_TABLE_SIZE;
        display.drawTextCentered(display.width() / 2, y, "discover: " PRESS_LABEL);
      }
#endif
#ifndef UI_NO_HIBERNATE
    } else if (_page == HomePage::SHUTDOWN) {
      display.setColor(UIColor::corp_blue);
      display.setTextSize(1);
      if (_shutdown_init) {
        display.setColor(UIColor::warning_txt);
        display.drawTextCentered(display.width() / 2, 34, "hibernating...");
      } else {
        display.setColor(UIColor::secondary_txt);
        display.drawXbm((display.width() - 32) / 2, 18, power_icon, 32, 32);
        display.drawTextCentered(display.width() / 2, 64 - 11, "hibernate:" PRESS_LABEL);
      }
#endif
    }
    return 5000;   // next render after 5000 ms
  }

  bool handleInput(char c) override {
    if (c == KEY_LEFT || c == KEY_PREV) {
      do { _page = (_page + HomePage::Count - 1) % HomePage::Count; } while (pageHidden(_page));
      return true;
    }
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      do { _page = (_page + 1) % HomePage::Count; } while (pageHidden(_page));
#if UI_EINK_DASHBOARD
      return true;
#endif
      if (_page == HomePage::RECENT) {
        _task->showAlert("Recent adverts", 800);
      }
#if UI_DISCOVER_SCREEN
      if (_page == HomePage::DISCOVERY) {
        _task->showAlert("Repeater disc", 800);
      }
#endif
      return true;
    }
#if UI_EINK_DASHBOARD
    if (c == KEY_SELECT && (_page == HomePage::FIRST || _page == HomePage::CHATS)) {
      MsgTarget t = _task->sendTarget();
      if (t.valid) _task->openReply(t, this); else _task->askSendTo(this);
      return true;
    }
  #if ENV_INCLUDE_GPS == 1
    if (c == KEY_SELECT && _page == HomePage::RADAR) { _task->saveSpot(); return true; }
    if (c == KEY_CONTEXT_MENU && _page == HomePage::RADAR) { _task->clearSpot(); return true; }
  #endif
    if (c == KEY_ENTER && _page == HomePage::CHATS) { _task->openChat(); return true; }
    if (c == KEY_ENTER && _page == HomePage::DEVICE) { _task->openBluetooth(); return true; }
  #if UI_DISCOVER_SCREEN
    if (c == KEY_ENTER && _page == HomePage::MESH) {
      if (millis() > discovery_req_time + 5000 || discovery_req_time == 0) {
        _task->showAlert(sendDiscoverRequest() ? "Scanning..." : "Scan failed", 1000);
      }
      return true;
    }
  #endif
  #if ENV_INCLUDE_GPS == 1
    if (c == KEY_ENTER && _page == HomePage::RADAR) {
      _zoom = (_zoom + 1) % (int)(sizeof(ZOOM_STEPS) / sizeof(ZOOM_STEPS[0]));
      char buf[24], v[12];
      primaryAction(v, sizeof(v));
      snprintf(buf, sizeof(buf), "Zoom: %s", v);
      _task->showAlert(buf, 1000);
      return true;
    }
  #endif
#endif
#ifdef BLE_PIN_CODE
    if (c == KEY_ENTER && _page == HomePage::BLUETOOTH) {
      if (_task->isBluetoothEnabled()) {  // toggle Bluetooth on/off
        _task->disableBluetooth();
      } else {
        _task->enableBluetooth();
      }
      return true;
    }
#endif
    if (c == KEY_ENTER && _page == HomePage::ADVERT) {
      _task->sendAdvert();
      return true;
    }
#if ENV_INCLUDE_GPS == 1
    if (c == KEY_ENTER && _page == HomePage::GPS) {
      if (_node_prefs->ui_gps_action == 1) _task->triggerGPS(); else _task->toggleGPS();
      return true;
    }
#endif
#if UI_SENSORS_PAGE == 1
    if (c == KEY_ENTER && _page == HomePage::SENSORS) {
      _task->toggleGPS();
      next_sensors_refresh=0;
      return true;
    }
#endif
#if UI_DISCOVER_SCREEN
    if (c == KEY_ENTER && _page == HomePage::DISCOVERY) {
      if (millis() > discovery_req_time + 5000) { // rate limiter
        sendDiscoverRequest();
      }
      return true;
    }
    if (c == KEY_SELECT && _page == HomePage::DISCOVERY) {
      _node_prefs->ui_nd_name = !_node_prefs->ui_nd_name;
      return true;
    }
#endif
#ifndef UI_NO_HIBERNATE
    if (c == KEY_ENTER && _page == HomePage::SHUTDOWN) {
      _shutdown_init = true;  // need to wait for button to be released
      return true;
    }
#endif
    return false;
  }
};

#ifndef UI_MSG_PREVIEW_SIZE
  #define UI_MSG_PREVIEW_SIZE 78
#endif

class MsgPreviewScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;

  struct MsgEntry {
    uint32_t timestamp;
    char origin[62];
    char msg[UI_MSG_PREVIEW_SIZE];
  };
  #define MAX_UNREAD_MSGS   32
  int num_unread;
  int head = MAX_UNREAD_MSGS - 1; // index of latest unread message
  MsgEntry unread[MAX_UNREAD_MSGS];

public:
  MsgPreviewScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { num_unread = 0; }

  void addPreview(uint8_t path_count, const char* from_name, const char* msg) {
    head = (head + 1) % MAX_UNREAD_MSGS;
    if (num_unread < MAX_UNREAD_MSGS) num_unread++;

    auto p = &unread[head];
    p->timestamp = _rtc->getCurrentTime();
    if (path_count == 0xFF) {
      snprintf(p->origin, sizeof(p->origin), "(D) %s:", from_name);
    } else {
      snprintf(p->origin, sizeof(p->origin), "(%d) %s:", (uint32_t) path_count, from_name);
    }
    StrHelper::strncpy(p->msg, msg, sizeof(p->msg));
  }

  int getUnread() const { return num_unread; }

  // distinct sender names (channel or contact), most recent first; returns total distinct count
  int getSenders(char names[][24], int max) const {
    int found = 0;
    for (int i = 0; i < num_unread; i++) {
      char n[24];
      originName(unread[(head - i + MAX_UNREAD_MSGS) % MAX_UNREAD_MSGS].origin, n, sizeof(n));
      bool dup = false;
      for (int j = 0; j < i && !dup; j++) {
        char m[24];
        originName(unread[(head - j + MAX_UNREAD_MSGS) % MAX_UNREAD_MSGS].origin, m, sizeof(m));
        dup = strcmp(n, m) == 0;
      }
      if (dup) continue;
      if (found < max) strcpy(names[found], n);
      found++;
    }
    return found;
  }

  // "(2) Name:" -> "Name"
  static void originName(const char* origin, char* out, size_t sz) {
    const char* p = strchr(origin, ')');
    p = p ? p + 1 : origin;
    while (*p == ' ') p++;
    size_t len = strlen(p);
    if (len > 0 && p[len - 1] == ':') len--;
    if (len >= sz) len = sz - 1;
    memcpy(out, p, len);
    out[len] = 0;
  }

  int render(DisplayDriver& display) override {
    char tmp[16];
    display.setCursor(0, 0);
    display.setTextSize(1);
    display.setColor(UIColor::corp_blue);
    sprintf(tmp, "Unread: %d", num_unread);
    display.print(tmp);

    auto p = &unread[head];

    int secs = _rtc->getCurrentTime() - p->timestamp;
    if (secs < 60) {
      sprintf(tmp, "%ds", secs);
    } else if (secs < 60*60) {
      sprintf(tmp, "%dm", secs / 60);
    } else {
      sprintf(tmp, "%dh", secs / (60*60));
    }
    display.setCursor(display.width() - display.getTextWidth(tmp) - 2, 0);
    display.print(tmp);

    display.drawRect(0, 11, display.width(), 1);  // horiz line

    display.setCursor(0, 14);
    display.setColor(UIColor::secondary_txt);
    char filtered_origin[sizeof(p->origin)];
    display.translateUTF8ToBlocks(filtered_origin, p->origin, sizeof(filtered_origin));
    display.print(filtered_origin);

    display.setCursor(0, 25);
    display.setColor(UIColor::primary_txt);
    char filtered_msg[sizeof(p->msg)];
    display.translateUTF8ToBlocks(filtered_msg, p->msg, sizeof(filtered_msg));
    display.printWordWrap(filtered_msg, display.width());

    return display.isEink() ? 10000 : 1000; // 10 s for eink
  }

  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      head = (head + MAX_UNREAD_MSGS - 1) % MAX_UNREAD_MSGS;
      num_unread--;
      if (num_unread == 0) {
        _task->clearAlerts();
        _task->gotoHomeScreen();
      }
      return true;
    }
    if (c == KEY_ENTER) {
      num_unread = 0;  // clear unread queue
      _task->clearAlerts();
      _task->gotoHomeScreen();
      return true;
    }
#if UI_EINK_DASHBOARD
    if (c == KEY_PREV) {   // back, keeping messages unread
      _task->gotoHomeScreen();
      return true;
    }
#endif
    return false;
  }

#if UI_EINK_DASHBOARD
  const char* primaryAction(char* val, int n) override { return "Mark all read"; }
#endif
};

#if UI_EINK_DASHBOARD
#ifndef UI_FEED_SIZE
  #define UI_FEED_SIZE 24
#endif

// Chat feed: direct + channel messages, pings (adverts from companions) and buzzes, newest first.
// The carousel "Chats" page shows the latest items; this screen is the full view with a cursor.
class ChatScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;
  FeedItem _items[UI_FEED_SIZE];
  int _n = 0, _head = -1;   // _head = index of the newest item
  int _pos = 0;             // cursor, 0 = newest
  uint8_t _ch_unread[MAX_GROUP_CHANNELS] = { 0 };   // counts survive items leaving the feed

  FeedItem* at(int i) { return &_items[(_head - i + UI_FEED_SIZE) % UI_FEED_SIZE]; }
  const FeedItem* at(int i) const { return &_items[(_head - i + UI_FEED_SIZE) % UI_FEED_SIZE]; }

  FeedItem* push() {
    _head = (_head + 1) % UI_FEED_SIZE;
    if (_n < UI_FEED_SIZE) _n++;
    if (_pos > 0 && _pos < _n - 1) _pos++;   // keep the cursor on the same item while reading
    FeedItem* f = &_items[_head];
    memset(f, 0, sizeof(*f));
    f->ts = _rtc->getCurrentTime();
    f->ch = -1;
    return f;
  }

  static bool isBuzz(const char* t) {
    while (*t == ' ') t++;
    return strncasecmp(t, "*buzz*", 6) == 0 && (t[6] == 0 || t[6] == ' ');
  }

public:
  ChatScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { }

  enum Added : uint8_t { NEW_MSG, NEW_BUZZ, LIVE_UPDATE };

  Added addMessage(uint8_t hops, const char* from, const uint8_t* key, const char* chan, int ch, const char* text) {
    if (!chan && dash::isLiveLoc(text)) {   // repeated live positions replace the previous one
      for (int i = 0; i < _n; i++) {
        FeedItem* f = at(i);
        if (f->kind != FEED_DM || f->mine || memcmp(f->key, key, sizeof(f->key)) != 0 || !dash::isLiveLoc(f->text)) continue;
        if (_rtc->getCurrentTime() - f->ts > 600) break;   // an older share: show the new one
        f->ts = _rtc->getCurrentTime();
        StrHelper::strncpy(f->text, text, sizeof(f->text));
        return LIVE_UPDATE;
      }
    }
    FeedItem* f = push();
    f->hops = hops;
    f->unread = true;
    if (chan) {
      // channel text is "Sender: message"
      f->kind = FEED_CHANNEL;
      f->ch = ch;
      if (ch >= 0 && ch < MAX_GROUP_CHANNELS && _ch_unread[ch] < 255) _ch_unread[ch]++;
      const char* sep = strstr(text, ": ");
      if (sep && sep - text < (int)sizeof(f->from)) {
        memcpy(f->from, text, sep - text);
        f->from[sep - text] = 0;
        text = sep + 2;
        StrHelper::strncpy(f->chan, chan, sizeof(f->chan));
      } else {
        StrHelper::strncpy(f->from, chan, sizeof(f->from));
      }
    } else {
      f->kind = isBuzz(text) ? FEED_BUZZ : FEED_DM;
      StrHelper::strncpy(f->from, from, sizeof(f->from));
      memcpy(f->key, key, sizeof(f->key));
    }
    StrHelper::strncpy(f->text, text, sizeof(f->text));
    return f->kind == FEED_BUZZ ? NEW_BUZZ : NEW_MSG;
  }

  // message written on this device; kept in the feed so the conversation reads naturally
  // forgets what hidden channels left here; the phone still has those messages
  void dropHidden() {
    static FeedItem keep[UI_FEED_SIZE];
    int k = 0;
    for (int i = _n - 1; i >= 0; i--) {   // oldest first
      const FeedItem* f = at(i);
      if (f->kind != FEED_CHANNEL || !_task->getPrefs()->isChannelOff(f->ch)) keep[k++] = *f;
    }
    for (int i = 0; i < MAX_GROUP_CHANNELS; i++) if (_task->getPrefs()->isChannelOff(i)) _ch_unread[i] = 0;
    if (k == _n) return;
    memcpy(_items, keep, k * sizeof(keep[0]));
    _n = k; _head = k - 1; _pos = 0;
  }

  void addSent(const MsgTarget& to, const char* text) {
    FeedItem* f = push();
    f->mine = true;
    f->kind = to.ch >= 0 ? FEED_CHANNEL : FEED_DM;
    f->ch = to.ch;
    memcpy(f->key, to.key, sizeof(f->key));
    if (to.ch >= 0) {
      strcpy(f->from, "You");
      StrHelper::strncpy(f->chan, to.name, sizeof(f->chan));
    } else {
      snprintf(f->from, sizeof(f->from), "You > %s", to.name);
    }
    StrHelper::strncpy(f->text, text, sizeof(f->text));
  }

  // who a reply to the selected item goes to
  MsgTarget target() const {
    MsgTarget t;
    const FeedItem* f = current();
    if (!f) return t;
    return f->kind == FEED_CHANNEL ? _task->channelTarget(f->ch) : _task->contactTarget(f->key);
  }

  int getChannelUnread(DashChan* out, int max) const {
    int n = 0;
    for (int i = 0; i < MAX_GROUP_CHANNELS && n < max; i++) {
      ChannelDetails cd;
      if (_ch_unread[i] == 0 || !_task->getMesh()->getChannel(i, cd) || !cd.name[0]) continue;
      dash::latinize(out[n].name, cd.name, sizeof(out[n].name));
      out[n++].unread = _ch_unread[i];
    }
    return n;
  }

  // advert heard from a companion; returns false if it only refreshed a recent ping
  bool addPing(const char* name, const uint8_t* key) {
    uint32_t now = _rtc->getCurrentTime();
    for (int i = 0; i < _n && i < 6; i++) {   // coalesce with a recent ping from the same node
      FeedItem* f = at(i);
      if (f->kind == FEED_PING && memcmp(f->key, key, sizeof(f->key)) == 0 && now - f->ts < 1800) {
        f->ts = now;
        return false;
      }
    }
    FeedItem* f = push();
    f->kind = FEED_PING;
    memcpy(f->key, key, sizeof(f->key));
    StrHelper::strncpy(f->from, name, sizeof(f->from));
    return true;
  }

  int count() const { return _n; }

  int unread() const {
    int u = 0;
    for (int i = 0; i < _n; i++) if (at(i)->unread) u++;
    return u;
  }

  void markAllRead() {
    for (int i = 0; i < _n; i++) at(i)->unread = false;
    memset(_ch_unread, 0, sizeof(_ch_unread));
  }

  int getItems(const FeedItem** out, int max, int start) const {
    int k = 0;
    for (int i = start; i < _n && k < max; i++) out[k++] = at(i);
    return k;
  }

  int getSenders(char names[][24], int max) const {
    int found = 0;
    for (int i = 0; i < _n; i++) {
      const FeedItem* f = at(i);
      if (!f->unread) continue;
      const char* n = f->chan[0] ? f->chan : f->from;
      bool dup = false;
      for (int j = 0; j < found && j < max && !dup; j++) dup = strcmp(names[j], n) == 0;
      if (dup) continue;
      if (found < max) StrHelper::strncpy(names[found], n, 24);
      found++;
    }
    return found;
  }

  void open() { _pos = 0; }
  bool atNewest() const { return _pos == 0; }

  const FeedItem* current() const { return _n > 0 ? at(_pos) : NULL; }

  void close() {
    markAllRead();
    _task->clearAlerts();
    _task->gotoHomeScreen();
  }

  int render(DisplayDriver& display) override {
    if (!display.setNativeMode(true)) {   // non-native fallback: plain text of the current item
      const FeedItem* f = current();
      display.setCursor(0, 0);
      display.print(f ? f->from : "No messages");
      if (f) { display.setCursor(0, 12); display.printWordWrap(f->text, display.width()); }
      return 10000;
    }
    const FeedItem* items[8];
    static FeedItem tmp[8];   // static: keeps ~1.7 KB off the loop stack
    int n = getItems(items, 8, _pos);
    for (int i = 0; i < n; i++) {   // e-ink font is ASCII only
      dash::latinizeItem(tmp[i], *items[i]);
      items[i] = &tmp[i];
    }
    dash::renderChat(display, items, n, _pos, _n, _rtc->getCurrentTime());
    return 30000;
  }

  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_RIGHT || c == KEY_DOWN) {   // older; after the oldest, the newest again
      _pos = _pos < _n - 1 ? _pos + 1 : 0;
      return true;
    }
    if (c == KEY_LEFT || c == KEY_UP) { if (_pos > 0) _pos--; return true; }
    if (c == KEY_PREV || c == KEY_CANCEL || c == KEY_ENTER) { close(); return true; }
    if (c == KEY_SELECT) {
      const FeedItem* f = current();
      if (f && f->kind != FEED_CHANNEL) _task->sendBuzz(f->key);
      return true;
    }
    if (c == KEY_CONTEXT_MENU) { _task->openReply(target(), this); return true; }
    return false;
  }

  const char* primaryAction(char* val, int n) override { return "Close chat"; }

  const char* secondaryAction(char* val, int n) override {
    const FeedItem* f = current();
    if (!f || f->kind == FEED_CHANNEL) return NULL;
    char nm[24];
    StrHelper::strncpy(nm, target().name, sizeof(nm));
    if (!nm[0]) return NULL;
    dash::latinize(val, nm, n);
    return "Send buzz";
  }

  const char* tertiaryAction(char* val, int n) override {
    MsgTarget t = target();
    if (!t.valid) return NULL;
    dash::latinize(val, t.name, n);
    return "Quick reply";
  }
};

// Contacts you can write to: favourites first, then the most recently heard
class ContactsScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;
  static const int MAX_LIST = 40;
  uint8_t _keys[MAX_LIST][6];   // keys, not indexes: the phone may edit the contacts meanwhile
  int _n = 0, _sel = 0;

  const ContactInfo* at(int i) const {
    return i >= 0 && i < _n ? _task->getMesh()->lookupContactByPubKey(_keys[i], 6) : NULL;
  }

  MsgTarget target() const {
    MsgTarget t;
    const ContactInfo* c = at(_sel);
    if (!c) return t;
    StrHelper::strncpy(t.name, c->name, sizeof(t.name));
    memcpy(t.key, c->id.pub_key, sizeof(t.key));
    t.valid = true;
    return t;
  }

public:
  ContactsScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { }

  void open() {
    uint32_t rank[MAX_LIST];   // last heard, top bit = favourite
    _n = _sel = 0;
    ContactsIterator it = _task->getMesh()->startContactsIterator();
    ContactInfo c;
    while (it.hasNext(_task->getMesh(), c)) {
      if (c.isEmptySlot() || c.type != ADV_TYPE_CHAT) continue;
      uint32_t r = (c.lastmod & 0x7FFFFFFF) | (c.isFav() ? 0x80000000UL : 0);
      int i = _n < MAX_LIST ? _n++ : MAX_LIST;
      while (i > 0 && rank[i - 1] < r) {
        if (i < MAX_LIST) { rank[i] = rank[i - 1]; memcpy(_keys[i], _keys[i - 1], 6); }
        i--;
      }
      if (i < MAX_LIST) { rank[i] = r; memcpy(_keys[i], c.id.pub_key, 6); }
    }
  }

  int render(DisplayDriver& display) override {
    if (!display.setNativeMode(true)) return 10000;
    DashContact rows[dash::CONTACT_ROWS];
    int first = _sel - (dash::CONTACT_ROWS - 1);
    if (first < 0) first = 0;
    int n = 0;
    uint32_t now = _rtc->getCurrentTime();
    int32_t lat, lon;
    bool pos = _task->getPosition(lat, lon, UINT32_MAX - 1);
    for (int i = first; i < _n && n < dash::CONTACT_ROWS; i++) {
      DashContact& r = rows[n++];
      memset(&r, 0, sizeof(r));
      const ContactInfo* c = at(i);
      if (!c) { strcpy(r.name, "(removed)"); continue; }
      dash::latinize(r.name, c->name, sizeof(r.name));
      r.fav = c->isFav();
      char hops[12], age[8];
      int h = c->out_path_len & 63;
      if (c->out_path_len == OUT_PATH_UNKNOWN) strcpy(hops, "No route");
      else if (h == 0) strcpy(hops, "Direct");
      else snprintf(hops, sizeof(hops), "%d hop%s", h, h == 1 ? "" : "s");
      if (now >= MIN_VALID_EPOCH && c->lastmod > 0) {
        dash::fmtAge(age, sizeof(age), now, c->lastmod);
        snprintf(r.info, sizeof(r.info), "%s   heard %s%s", hops, age, strcmp(age, "now") ? " ago" : "");
      } else StrHelper::strncpy(r.info, hops, sizeof(r.info));
      if (_task->isSharingWith(c->id.pub_key)) snprintf(r.info, sizeof(r.info), "%s   sharing location", hops);
      if (pos && (c->gps_lat != 0 || c->gps_lon != 0)) {
        float b;
        dash::fmtDist(r.dist, sizeof(r.dist), distBearing(lat / 1e6f, lon / 1e6f, c->gps_lat / 1e6f, c->gps_lon / 1e6f, b));
      }
    }
    dash::renderContacts(display, rows, n, _sel - first, _sel, _n);
    return 30000;
  }

  bool handleInput(char c) override {
    if (c == KEY_PREV || c == KEY_CANCEL) { _task->gotoHomeScreen(); return true; }
    if (c == KEY_NEXT || c == KEY_RIGHT || c == KEY_DOWN) { if (_n > 0) _sel = (_sel + 1) % _n; return true; }
    if (c == KEY_LEFT || c == KEY_UP) { if (_sel > 0) _sel--; return true; }
    if (c == KEY_ENTER) { _task->openReply(target(), this); return true; }
    if (c == KEY_SELECT) { if (at(_sel)) _task->sendBuzz(_keys[_sel]); return true; }
    if (c == KEY_CONTEXT_MENU) { _task->openShare(target(), this); return true; }
    return false;
  }

  const char* primaryAction(char* val, int n) override {
    const ContactInfo* c = at(_sel);
    if (!c) return NULL;
    dash::latinize(val, c->name, n);
    return "Quick reply";
  }
  const char* secondaryAction(char* val, int n) override {
    const ContactInfo* c = at(_sel);
    if (!c) return NULL;
    dash::latinize(val, c->name, n);
    return "Send buzz";
  }
  const char* tertiaryAction(char* val, int n) override {
    const ContactInfo* c = at(_sel);
    if (!c) return NULL;
    snprintf(val, n, "%s", _task->isSharingWith(c->id.pub_key) ? "On" : "Off");
    return "Share location";
  }
};

// Short option list over the current page (quick replies, share duration)
class PickerScreen : public UIScreen {
  UITask* _task;
  UIScreen* _back = NULL;
  uint8_t _kind = 0;
  const char* const* _opt = NULL;
  int _n = 0, _sel = 0;
  char _title[32], _note[40];
  unsigned long _close_at = 0;

public:
  PickerScreen(UITask* task) : _task(task) { _title[0] = _note[0] = 0; }

  void open(UIScreen* back, uint8_t kind, const char* title, const char* const* opt, int n, const char* note = "") {
    dash::latinize(_note, note, sizeof(_note));
    _back = back; _kind = kind; _opt = opt; _n = n; _sel = 0;
    dash::latinize(_title, title, sizeof(_title));
    _close_at = millis() + 20000;
  }
  int render(DisplayDriver& display) override {
    if (_back) _back->render(display);
    if (display.setNativeMode(true)) dash::renderPicker(display, _title, _opt, _n, _sel, _note);
    return 5000;
  }
  void poll() override { if (due(_close_at)) _task->closeOverlay(_back); }
  bool handleInput(char c) override {
    _close_at = millis() + 20000;
    if (c == KEY_NEXT || c == KEY_DOWN || c == KEY_RIGHT) { _sel = (_sel + 1) % _n; return true; }
    if (c == KEY_UP || c == KEY_LEFT) { _sel = (_sel + _n - 1) % _n; return true; }
    if (c == KEY_PREV || c == KEY_CANCEL) { _task->closeOverlay(_back); return true; }
    if (c == KEY_ENTER) { _task->closeOverlay(_back); _task->pickerDone(_kind, _sel); return true; }
    return false;
  }
};

class SosScreen : public UIScreen {
  UITask* _task;
public:
  SosScreen(UITask* task) : _task(task) { }
  int render(DisplayDriver& display) override {
    if (!display.setNativeMode(true)) return 1000;
    char pos[28], to[32];
    int32_t lat, lon;
    if (_task->getPosition(lat, lon, UINT32_MAX - 1)) snprintf(pos, sizeof(pos), "%.4f, %.4f", lat / 1e6, lon / 1e6);
    else strcpy(pos, "Unknown");
    const bool any = _task->sosTargets(to, sizeof(to)) > 0;
    bool cd = _task->sosState() == SOS_COUNTDOWN;
    int secs = _task->sosSecs();
    dash::renderSos(display, cd ? (secs < 1 ? 1 : secs) : 0, _task->sosSent(), (secs + 59) / 60, pos, any ? to : NULL);
    return cd ? 500 : 5000;
  }
  bool handleInput(char c) override {
    if (_task->sosState() == SOS_COUNTDOWN) _task->cancelSos();   // any press
    else if (_task->sosState() == SOS_ACTIVE && c == KEY_ENTER) _task->askStopSos();
    else _task->gotoHomeScreen();   // keeps repeating; the status bar shows it
    return true;
  }
};

class AlarmScreen : public UIScreen {
  UITask* _task;
public:
  AlarmScreen(UITask* task) : _task(task) { }
  int render(DisplayDriver& display) override {
    if (!display.setNativeMode(true)) return 5000;
    char t[8];
    int m = _task->localMinutes();
    if (m < 0) m = 0;
    snprintf(t, sizeof(t), "%d:%02d", m / 60, m % 60);
    dash::renderAlarm(display, t);
    return 5000;
  }
};

// Bluetooth status + PIN; hold menu: on/off and "pair new phone"
class BluetoothScreen : public UIScreen {
  UITask* _task;
  unsigned long _confirm_until = 0;
public:
  BluetoothScreen(UITask* task) : _task(task) { }
  int render(DisplayDriver& display) override {
    if (!display.setNativeMode(true)) return 5000;
    DashDevice v;
    memset(&v, 0, sizeof(v));
    dash::latinize(v.name, _task->getPrefs()->node_name, sizeof(v.name));
    v.ble = _task->bleState();
    v.pin = _task->getBLEPinValue();
    dash::renderBluetooth(display, v);
    return 2000;   // follows connect / disconnect quickly; unchanged frames are skipped
  }
  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_PREV || c == KEY_CANCEL) { _task->gotoHomeScreen(); return true; }
    if (c == KEY_ENTER) {
      if (_task->isBluetoothEnabled()) _task->disableBluetooth(); else _task->enableBluetooth();
      return true;
    }
    if (c == KEY_SELECT) {   // forgets all bonded phones: needs a second request within 5 s
      if (_confirm_until != 0 && millis() < _confirm_until) { _confirm_until = 0; _task->pairNewPhone(); }
      else { _confirm_until = millis() + 5000; _task->showAlert("Repeat to confirm", 1500); }
      return true;
    }
    return false;
  }
  const char* primaryAction(char* val, int n) override {
    snprintf(val, n, "%s", _task->isBluetoothEnabled() ? "On" : "Off");
    return "Bluetooth";
  }
  const char* secondaryAction(char* val, int n) override { return "Pair new phone"; }
};

// Contact card as QR (meshcore://contact/add?...), scannable by the MeshCore app
class ContactQRScreen : public UIScreen {
  UITask* _task;
  QRCode _qr;
  uint8_t _buf[407];   // qrcode_getBufferSize(10)
  bool _ok = false;
  char _name[32];

  static void urlEncode(char* out, size_t sz, const char* in) {
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    for (; *in && j + 4 < sz; in++) {
      unsigned char c = (unsigned char)*in;
      if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[j++] = c;
      else if (c == ' ') out[j++] = '+';
      else { out[j++] = '%'; out[j++] = hex[c >> 4]; out[j++] = hex[c & 15]; }
    }
    out[j] = 0;
  }

public:
  ContactQRScreen(UITask* task) : _task(task) { }

  void build() {
    char name[100], key[65], url[220];
    urlEncode(name, sizeof(name), _task->getPrefs()->node_name);
    mesh::Utils::toHex(key, _task->getMesh()->self_id.pub_key, PUB_KEY_SIZE);
    snprintf(url, sizeof(url), "meshcore://contact/add?name=%s&public_key=%s&type=%d", name, key, ADV_TYPE_CHAT);
    // byte-mode capacity at ECC low, versions 1..10
    static const uint16_t cap[] = { 0, 17, 32, 53, 78, 106, 134, 154, 192, 230, 271 };
    _ok = false;
    for (int v = 1; v <= 10; v++) {
      if (strlen(url) <= cap[v]) { _ok = qrcode_initText(&_qr, _buf, v, ECC_LOW, url) == 0; break; }
    }
    StrHelper::strncpy(_name, _task->getPrefs()->node_name, sizeof(_name));
  }

  int render(DisplayDriver& display) override {
    if (!display.setNativeMode(true)) return 10000;
    char nm[32];
    dash::latinize(nm, _name, sizeof(nm));
    if (!_ok) { dash::textC(display, TEXT_SIZE_M, 100, 90, "QR unavailable"); return 10000; }
    QRCode* q = &_qr;
    dash::renderQR(display, q->size, [q](int x, int y) { return qrcode_getModule(q, x, y); }, nm, "Scan with the MeshCore app");
    return 60000;
  }

  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_PREV || c == KEY_ENTER || c == KEY_CANCEL) { _task->gotoHomeScreen(); return true; }
    return false;
  }
};
#endif

#if UI_EINK_DASHBOARD
// Action sheet: click = next, double click = back one level, hold = select
class ContextMenu : public UIScreen {
  enum Item : uint8_t { PRIMARY, SECONDARY, TERTIARY, NEWEST, MESSAGES, SOS, CONTACTS, ADVERT, BLE, QR, SETTINGS, REFRESH, SLEEP,
                        LIGHT, NAV, GPS, SOUND, QUIET, ALARM, SEND_TO, CHANNELS, SAVER };   // last row: settings page
  bool _settings = false;
  bool _edit = false;   // settings: the selected multi-value tile is being changed
  char _light_val[12];
  UITask* _task;
  UIScreen* _back = NULL;
  Item _items[DASH_MENU_MAX];
  int _n = 0, _sel = 0;
  char _primary_val[24], _secondary_val[24], _tertiary_val[24], _msg_val[8], _to_val[24], _ch_val[16];
  unsigned long _close_at = 0;
  struct { int32_t light; uint8_t quiet, alarm; } _old;   // edit mode: values to restore on cancel

  // full-screen lists opened from the settings: who messages go to, and which channels are shown
  enum List : uint8_t { LIST_NONE, LIST_SEND_TO, LIST_CHANNELS };
  enum { TO_CONTACT = -1, TO_NOBODY = -2, MAX_FAVS = 12, MIN_CONTACTS = 5 };
  struct Row { uint8_t key[6]; int8_t ch; };   // ch: channel index, TO_CONTACT or TO_NOBODY
  List _list = LIST_NONE;
  bool _ask = false;   // opened by "Write": after choosing, write
  Row _rows[MAX_FAVS + MAX_GROUP_CHANNELS + 1];
  int _rn = 0, _rsel = 0;

  // contacts: the favourites, or with few of them also the most recently heard
  void addContacts() {
    ContactInfo c;
    BaseChatMesh* m = _task->getMesh();
    uint32_t rank[MAX_FAVS];
    ContactsIterator it = m->startContactsIterator();
    while (it.hasNext(m, c)) {
      if (c.isEmptySlot() || c.type != ADV_TYPE_CHAT) continue;
      uint32_t r = (c.lastmod & 0x7FFFFFFF) | (c.isFav() ? 0x80000000UL : 0);
      int i = _rn < MAX_FAVS ? _rn++ : MAX_FAVS;
      while (i > 0 && rank[i - 1] < r) {
        if (i < MAX_FAVS) { rank[i] = rank[i - 1]; _rows[i] = _rows[i - 1]; }
        i--;
      }
      if (i < MAX_FAVS) { rank[i] = r; memcpy(_rows[i].key, c.id.pub_key, 6); _rows[i].ch = TO_CONTACT; }
    }
    while (_rn > MIN_CONTACTS && !(rank[_rn - 1] & 0x80000000UL)) _rn--;
    // the current choice is always on the list
    MsgTarget t = _task->sendTarget();
    if (!t.valid || t.ch >= 0) return;
    for (int i = 0; i < _rn; i++) if (memcmp(_rows[i].key, t.key, 6) == 0) return;
    if (_rn == MAX_FAVS) _rn--;
    memcpy(_rows[_rn].key, t.key, 6);
    _rows[_rn++].ch = TO_CONTACT;
  }

  void openList(List l) {
    _list = l;
    _rn = _rsel = 0;
    if (l == LIST_SEND_TO) addContacts();
    ChannelDetails cd;
    for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
      if (!_task->getMesh()->getChannel(i, cd) || !cd.name[0]) continue;
      if (l == LIST_SEND_TO && _task->getPrefs()->isChannelOff(i)) continue;
      _rows[_rn++].ch = i;
    }
    if (l == LIST_SEND_TO) {
      _rows[_rn++].ch = TO_NOBODY;
      if (!_ask) for (int i = 0; i < _rn; i++) if (chosen(_rows[i])) _rsel = i;
    }
    _close_at = millis() + 30000;
  }

  bool chosen(const Row& r) const {
    MsgTarget t = _task->sendTarget();
    if (!t.valid) return r.ch == TO_NOBODY;
    return t.ch >= 0 ? r.ch == t.ch : r.ch == TO_CONTACT && memcmp(r.key, t.key, 6) == 0;
  }

  void closeList() {
    Item it = _list == LIST_CHANNELS ? CHANNELS : SEND_TO;
    if (_list == LIST_CHANNELS) _task->channelsHidden();
    _list = LIST_NONE;
    if (_ask) { _ask = false; _task->closeMenu(_back); return; }
    openSettings();
    for (int i = 0; i < _n; i++) if (_items[i] == it) _sel = i;
  }

  void selectRow() {
    if (_rsel >= _rn) return;
    NodePrefs* p = _task->getPrefs();
    const Row r = _rows[_rsel];
    if (_list == LIST_CHANNELS) {
      p->setChannelOff(r.ch, !p->isChannelOff(r.ch));
      _task->commitPrefs();
      return;
    }
    p->ui_send_ch = r.ch >= 0 ? r.ch + 1 : 0;
    if (r.ch == TO_CONTACT) memcpy(p->ui_send_key, r.key, 6); else memset(p->ui_send_key, 0, 6);
    _task->commitPrefs();
    const bool write = _ask;
    UIScreen* back = _back;
    closeList();
    MsgTarget t = _task->sendTarget();
    if (write && t.valid) _task->openReply(t, back);
  }

  void renderRows(DisplayDriver& display) {
    static const dash::DashList L[] = {
      { "Send to", "", "", "Click: next   2x: back   Hold: choose", NULL },
      { "Channels", "No channels", "Add them from the phone app", "Click: next   2x: back   Hold: on / off", NULL } };
    DashContact rows[dash::CONTACT_ROWS];
    uint8_t mark[dash::CONTACT_ROWS];
    const bool channels = _list == LIST_CHANNELS;
    int first = _rsel - (dash::CONTACT_ROWS - 1), n = 0;
    if (first < 0) first = 0;
    for (int i = first; i < _rn && n < dash::CONTACT_ROWS; i++, n++) {
      DashContact& r = rows[n];
      memset(&r, 0, sizeof(r));
      const Row& w = _rows[i];
      mark[n] = chosen(w) ? dash::ROW_CHOSEN : dash::ROW_NONE;
      if (w.ch == TO_NOBODY) {
        strcpy(r.name, "None");
        strcpy(r.info, "SOS goes only to favourites");
      } else if (w.ch == TO_CONTACT) {
        const ContactInfo* c = _task->getMesh()->lookupContactByPubKey(w.key, 6);
        dash::latinize(r.name, c ? c->name : "(removed)", sizeof(r.name));
        r.fav = c && c->isFav();
        strcpy(r.info, "Private: only they can read");
      } else {
        ChannelDetails cd;
        const bool ok = _task->getMesh()->getChannel(w.ch, cd) && cd.name[0], off = _task->getPrefs()->isChannelOff(w.ch);
        dash::latinize(r.name, ok ? cd.name : "(removed)", sizeof(r.name));
        if (channels) {
          mark[n] = off ? dash::ROW_OFF : dash::ROW_ON;
          strcpy(r.info, off ? "Hidden, no sound" : "Shown on this device");
        } else strcpy(r.info, _task->isOpenChannel(w.ch) ? "Everyone can read" : "The whole channel can read");
      }
    }
    dash::DashList l = L[channels ? 1 : 0];
    l.mark = mark;
    dash::renderList(display, l, rows, n, _rsel - first, _rsel, _rn);
  }

  void beginEdit() {
    const NodePrefs* p = _task->getPrefs();
    _old.light = p->ui_backlight_delay;
    _old.quiet = p->ui_quiet_hours; _old.alarm = p->ui_alarm;
    _edit = true;
  }

  // one level up: value -> settings -> actions -> screen
  void back() {
    if (_edit) {
      NodePrefs* p = _task->getPrefs();
      bool changed = p->ui_backlight_delay != _old.light || p->ui_quiet_hours != _old.quiet ||
                     p->ui_alarm != _old.alarm;
      p->ui_backlight_delay = _old.light;
      p->ui_quiet_hours = _old.quiet; p->ui_alarm = _old.alarm;
      _edit = false;
      if (changed) _task->commitPrefs();   // an earlier pending save may have written the trial value
    } else if (_settings) {
      open(_back);
      for (int i = 0; i < _n; i++) if (_items[i] == SETTINGS) _sel = i;
    } else {
      _task->closeMenu(_back);
    }
  }

public:
  ContextMenu(UITask* task) : _task(task) { }

  // the menu goes away in any other way (timeout, home, display off): keep what was on screen
  void leave() {
    if (_edit) { _edit = false; _task->commitPrefs(); }
    if (_list == LIST_CHANNELS) _task->channelsHidden();
    _list = LIST_NONE;
    _ask = false;
  }

  // "Write" without a chosen recipient
  void openAsk(UIScreen* back) { open(back); _ask = true; openList(LIST_SEND_TO); }

  void open(UIScreen* back) {
    _back = back;
    _settings = false;
    _edit = false;
    _list = LIST_NONE;
    _ask = false;
    _n = _sel = 0;
    _primary_val[0] = 0;
    _secondary_val[0] = 0;
    _tertiary_val[0] = 0;
    const bool chat = back == _task->msgScreen();   // in a chat replying comes first and closing last
    if (chat && back->tertiaryAction(_tertiary_val, sizeof(_tertiary_val))) _items[_n++] = TERTIARY;
    if (!chat && back->primaryAction(_primary_val, sizeof(_primary_val))) _items[_n++] = PRIMARY;
    if (back->secondaryAction(_secondary_val, sizeof(_secondary_val))) _items[_n++] = SECONDARY;
    if (!chat && back->tertiaryAction(_tertiary_val, sizeof(_tertiary_val))) _items[_n++] = TERTIARY;
    if (chat && !((ChatScreen *) back)->atNewest()) _items[_n++] = NEWEST;
    if (chat) _items[_n++] = PRIMARY;
    if (_task->getUnreadCount() > 0 && back != _task->msgScreen()) _items[_n++] = MESSAGES;
    _items[_n++] = SOS;
    if (!_task->isContactsScreen(back)) _items[_n++] = CONTACTS;
    _items[_n++] = SETTINGS;
    _items[_n++] = ADVERT;
  #ifdef BLE_PIN_CODE
    _items[_n++] = BLE;
  #endif
    _items[_n++] = QR;
    _items[_n++] = REFRESH;
  #ifndef UI_NO_HIBERNATE
    _items[_n++] = SLEEP;
  #endif
    _close_at = millis() + 15000;
  }

  static int prefIdx(int v, int n) { return v >= 0 && v < n ? v : 0; }

  // edit mode: change the selected value; saved once, when editing ends
  void adjust(int dir) {
    NodePrefs* p = _task->getPrefs();
    switch (_items[_sel]) {
      case LIGHT:   for (int k = dir > 0 ? 1 : 3; k > 0; k--) _task->cycleLightMode(true); break;   // 4 modes in a ring
      case QUIET:   p->ui_quiet_hours = (prefIdx(p->ui_quiet_hours, N_OF(QUIET_NAMES)) + N_OF(QUIET_NAMES) + dir) % N_OF(QUIET_NAMES); break;
      case ALARM:   p->ui_alarm = (prefIdx(p->ui_alarm, N_OF(ALARM_NAMES)) + N_OF(ALARM_NAMES) + dir) % N_OF(ALARM_NAMES); break;
      default: break;
    }
  }

  // settings page: same sheet, rows toggle in place
  void openSettings() {
    _settings = true;
    _edit = false;
    _n = _sel = 0;
  #if defined(DISP_BACKLIGHT) || defined(EXP_PIN_BACKLIGHT)
    _items[_n++] = LIGHT;
  #endif
  #if defined(BACKLIGHT_BTN)
    _items[_n++] = NAV;
  #endif
  #if ENV_INCLUDE_GPS == 1
    _items[_n++] = GPS;
  #endif
  #ifdef PIN_BUZZER
    _items[_n++] = SOUND;
  #endif
    _items[_n++] = QUIET;
    _items[_n++] = ALARM;
    _items[_n++] = SEND_TO;
    _items[_n++] = CHANNELS;
  #if ENV_INCLUDE_GPS == 1
    _items[_n++] = SAVER;
  #endif
    _close_at = millis() + 15000;
  }

  int render(DisplayDriver& display) override {
    if (_list != LIST_NONE) {
      if (display.setNativeMode(true)) renderRows(display);
      return 5000;
    }
    if (_back) _back->render(display);
    DashMenu m;
    memset(&m, 0, sizeof(m));
    m.title = _settings ? "Settings" : _task->getPrefs()->node_name;
    m.n = _n; m.sel = _sel; m.controls = _settings; m.edit = _edit;
    for (int i = 0; i < _n; i++) {
      const char* v = NULL;
      uint8_t ic = DI_NONE;
      switch (_items[i]) {
        case PRIMARY:  m.label[i] = _back->primaryAction(_primary_val, sizeof(_primary_val)); v = _primary_val[0] ? _primary_val : NULL; ic = dash::iconFor(m.label[i]); break;
        case SECONDARY: m.label[i] = _back->secondaryAction(_secondary_val, sizeof(_secondary_val)); v = _secondary_val[0] ? _secondary_val : NULL; ic = dash::iconFor(m.label[i]); break;
        case TERTIARY: m.label[i] = _back->tertiaryAction(_tertiary_val, sizeof(_tertiary_val)); v = _tertiary_val[0] ? _tertiary_val : NULL; ic = dash::iconFor(m.label[i]); break;
        case NEWEST:   m.label[i] = "Newest message"; ic = DI_CHAT; break;
        case SOS:      m.label[i] = "SOS"; v = _task->sosState() == SOS_ACTIVE ? "Active" : NULL; ic = DI_SOS; break;
        case CONTACTS: m.label[i] = "Contacts"; ic = DI_PEOPLE; break;
        case QUIET:
          m.label[i] = "Quiet"; ic = DI_SLEEP; m.ctl[i] = DC_SEG; m.seg_n[i] = N_OF(QUIET_NAMES);
          m.seg_i[i] = prefIdx(_task->getPrefs()->ui_quiet_hours, N_OF(QUIET_NAMES)); v = QUIET_NAMES[m.seg_i[i]]; break;
        case ALARM:
          m.label[i] = "Alarm"; ic = DI_ALARM; m.ctl[i] = DC_SEG; m.seg_n[i] = N_OF(ALARM_NAMES);
          m.seg_i[i] = prefIdx(_task->getPrefs()->ui_alarm, N_OF(ALARM_NAMES)); v = ALARM_NAMES[m.seg_i[i]]; break;
        case SEND_TO:
          m.label[i] = "Send to"; ic = DI_MAIL;
          dash::latinize(_to_val, _task->sendTarget().valid ? _task->sendTarget().name : "None", sizeof(_to_val)); v = _to_val; break;
        case CHANNELS: {
          int on = 0, all = 0;
          ChannelDetails cd;
          for (int k = 0; k < MAX_GROUP_CHANNELS; k++)
            if (_task->getMesh()->getChannel(k, cd) && cd.name[0]) { all++; if (!_task->getPrefs()->isChannelOff(k)) on++; }
          m.label[i] = "Channels"; ic = DI_CHAT;
          snprintf(_ch_val, sizeof(_ch_val), "%d of %d on", on, all); v = _ch_val; break;
        }
        case SAVER:
          m.label[i] = "Saver"; ic = DI_BATT; m.ctl[i] = DC_SWITCH; m.seg_i[i] = _task->getPrefs()->ui_batt_saver ? 1 : 0;
          v = m.seg_i[i] ? "Auto" : "Off"; break;
        case QR:       m.label[i] = "My QR"; ic = DI_QR; break;
        case MESSAGES: m.label[i] = "Messages"; snprintf(_msg_val, sizeof(_msg_val), "%d", _task->getUnreadCount()); v = _msg_val; ic = DI_MAIL; break;
        case ADVERT:   m.label[i] = "Send advert"; ic = DI_ADVERT; break;
        case BLE:      m.label[i] = "Bluetooth"; v = _task->bleState() == 2 ? "Linked" : (_task->isBluetoothEnabled() ? "On" : "Off"); ic = DI_BT; break;
        case GPS:
          m.label[i] = "GPS"; m.ctl[i] = DC_SWITCH; m.seg_i[i] = _task->getGPSState() ? 1 : 0;
          v = m.seg_i[i] ? "On" : "Off"; ic = DI_GPS; break;
        case SOUND:
          m.label[i] = "Sound"; m.ctl[i] = DC_SWITCH; m.seg_i[i] = _task->isBuzzerQuiet() ? 0 : 1;
          v = m.seg_i[i] ? "On" : "Off"; ic = DI_SOUND; break;
        case SETTINGS: m.label[i] = "Settings"; ic = DI_GEAR; break;
        case LIGHT:
          m.label[i] = "Light"; ic = DI_LIGHT; m.ctl[i] = DC_SEG; m.seg_n[i] = 4;
          switch (_task->lightMode()) {
            case DASH_LIGHT_TIMED: snprintf(_light_val, sizeof(_light_val), "Auto %ds", _task->lightSecs()); m.seg_i[i] = 0; break;
            case DASH_LIGHT_HOLD:  strcpy(_light_val, "Hold"); m.seg_i[i] = 1; break;
            case DASH_LIGHT_ON:    strcpy(_light_val, "Always on"); m.seg_i[i] = 2; break;
            default:               strcpy(_light_val, "Always off"); m.seg_i[i] = 3; break;
          }
          v = _light_val; break;
        case NAV:
          m.label[i] = "Navigate"; ic = DI_NAV; m.ctl[i] = DC_SEG; m.seg_n[i] = 2; m.seg_i[i] = _task->navSwapped() ? 1 : 0;
          v = _task->navSwapped() ? "Touch pad" : "Button"; break;
        case REFRESH:  m.label[i] = "Refresh"; ic = DI_REFRESH; break;
        case SLEEP:    m.label[i] = "Sleep"; ic = DI_SLEEP; break;
      }
      m.value[i] = v;
      m.icon[i] = ic;
    }
    if (display.setNativeMode(true)) dash::renderMenu(display, m);
    return 5000;
  }

  void poll() override {
    if (due(_close_at)) _task->closeMenu(_back);
  }

  bool handleInput(char c) override {
    _close_at = millis() + (_list != LIST_NONE ? 30000 : 15000);
    if (_n == 0) { _task->closeMenu(_back); return true; }
    bool fwd = c == KEY_NEXT || c == KEY_DOWN || c == KEY_RIGHT, bwd = c == KEY_UP || c == KEY_LEFT;
    if (_list != LIST_NONE) {
      if (fwd && _rn > 0) _rsel = (_rsel + 1) % _rn;
      else if (bwd && _rn > 0) _rsel = (_rsel + _rn - 1) % _rn;
      else if (c == KEY_PREV || c == KEY_CANCEL) closeList();
      else if (c == KEY_ENTER) selectRow();
      return true;
    }
    if (_edit && (fwd || bwd)) { adjust(fwd ? 1 : -1); return true; }
    if (fwd) { _sel = (_sel + 1) % _n; return true; }
    if (bwd) { _sel = (_sel + _n - 1) % _n; return true; }
    if (c == KEY_PREV || c == KEY_CANCEL) { back(); return true; }
    if (c != KEY_ENTER) return false;
    if (_settings) {   // hold: on/off settings flip at once, multi-value ones enter edit mode
      switch (_items[_sel]) {
        case LIGHT: case QUIET: case ALARM: if (_edit) leave(); else beginEdit(); break;
        case SEND_TO:  openList(LIST_SEND_TO); break;
        case CHANNELS: openList(LIST_CHANNELS); break;
        case NAV:   _task->toggleNavSwap(); break;
        case GPS:   _task->toggleGPS(); break;
        case SOUND: _task->toggleBuzzer(); break;
        case SAVER: _task->getPrefs()->ui_batt_saver = !_task->getPrefs()->ui_batt_saver; _task->commitPrefs(); break;
        default: break;
      }
      return true;
    }
    if (_items[_sel] == SETTINGS) { openSettings(); return true; }
    UIScreen* back = _back;
    _task->closeMenu(back);
    switch (_items[_sel]) {
      case PRIMARY:  back->handleInput(KEY_ENTER); break;
      case SECONDARY: back->handleInput(KEY_SELECT); break;
      case TERTIARY: back->handleInput(KEY_CONTEXT_MENU); break;
      case NEWEST:   _task->openChat(); break;
      case SOS:      _task->openSos(); break;
      case CONTACTS: _task->openContacts(); break;
      case QR:       _task->openContactQR(); break;
      case MESSAGES: _task->gotoMessages(); break;
      case ADVERT:   _task->sendAdvert(); break;
      case BLE:      _task->openBluetooth(); break;
      case REFRESH:  _task->cleanPanel(2); break;
      case SLEEP:
        if (_task->sosState() != SOS_OFF) { _task->showAlert("Stop the SOS first", 1500); break; }
        _task->showAlert("Sleeping", 1500); _task->requestSleep(); break;
      default: break;
    }
    return true;
  }
};
#endif

void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
                   BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date)
{
  _display = display;
  _sensors = sensors;
  _interfaceManager = serial;
  the_mesh = mesh;
  _ble_pin = ble_pin;

#if defined(PIN_USER_BTN)
  user_btn.begin();
#endif
#if defined(PIN_USER_BTN_ANA)
  analog_btn.begin();
#endif
#if defined(BACKLIGHT_BTN)
  backlight_btn.begin();
#endif

  _node_prefs = node_prefs;
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
  if (_node_prefs->ui_backlight_delay > 0) _bl_secs = _node_prefs->ui_backlight_delay;

  if (_display != NULL) {
    _display->turnOn(_node_prefs->ui_max_partial);
  }

#ifdef PIN_BUZZER
  buzzer.begin();
  buzzer.quiet(_node_prefs->buzzer_quiet);
  buzzer.startup();
#endif

#ifdef UI_HAS_VIBRATION
  vibration.begin();
#endif

  ui_started_at = millis();
  _alert_expiry = 0;

  splash = new SplashScreen(this, ver, build_date);
  home = new HomeScreen(this, &rtc_clock, sensors, node_prefs);
#if UI_EINK_DASHBOARD
  {
    static char v[16];   // "v1.2.3-abcdef" -> "v1.2.3"
    StrHelper::strncpy(v, ver, sizeof(v));
    char* dash_pos = strchr(v, '-');
    if (dash_pos) *dash_pos = 0;
    _version = v;
  }
  msg_preview = new ChatScreen(this, &rtc_clock);
  bt_screen = new BluetoothScreen(this);
  qr_screen = new ContactQRScreen(this);
  menu = new ContextMenu(this);
  picker = new PickerScreen(this);
  contacts_screen = new ContactsScreen(this, &rtc_clock);
  sos_screen = new SosScreen(this);
  alarm_screen = new AlarmScreen(this);
#else
  msg_preview = new MsgPreviewScreen(this, &rtc_clock);
  menu = NULL;
#endif
  setCurrScreen(splash);
}

void UITask::sendAdvert() {
  notify(UIEventType::ack);
  mesh::Packet* pkt;
  if (_node_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = the_mesh->createSelfAdvert(_node_prefs->node_name);
  } else {
    pkt = the_mesh->createSelfAdvert(_node_prefs->node_name, sensors.node_lat, sensors.node_lon);
  }
  if (pkt) {
    the_mesh->sendZeroHop(pkt);
    showAlert("Advert sent!", 1000);
  } else {
    showAlert("Advert failed..", 1000);
  }
}

#if UI_EINK_DASHBOARD
// One button, same meaning everywhere: click = next, double click = back one level,
// hold = menu (inside a menu or list: select), triple click = dashboard.
char UITask::navEvent(int ev) {
  if (ev == BUTTON_EVENT_NONE || curr == NULL) return 0;
  if (_ring_end != 0) { stopAlarm(); return 0; }   // anything stops the alarm, and does only that
  const bool hold = ev == BUTTON_EVENT_LONG_PRESS;
  if (hold && !isModal() && handleLongPress(KEY_ENTER) == 0) return 0;   // CLI rescue after boot
  const bool awake = checkDisplayOn(KEY_ENTER) != 0;
  if (hold && !isModal()) { openMenu(); return 0; }   // also from a sleeping display
  if (!awake) return 0;   // any other press only wakes it
  if (ev == BUTTON_EVENT_TRIPLE_CLICK) { goHome(); return 0; }
  return hold ? KEY_ENTER : ev == BUTTON_EVENT_DOUBLE_CLICK ? KEY_PREV : KEY_NEXT;
}

// Black/white passes against burned-in images: 3 cycles once after installing, 2 from the menu.
// The mesh keeps running meanwhile (display busy hook).
void UITask::cleanLoop() {
  if (_display == NULL || !_display->isEink() || !_display->isOn()) return;
  if (_sos != SOS_OFF || _ring_end != 0) return;   // not now
  if (_clean_cycles == 0) {
    if (_node_prefs->ui_panel_clean == 0 && curr == home) cleanPanel(3);
    return;
  }
  if (!due(_clean_at)) return;
  _display->deepClean(_clean_cycles);
  _clean_cycles = 0;
  if (_node_prefs->ui_panel_clean == 0) { _node_prefs->ui_panel_clean = 1; commitPrefs(); }
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _next_refresh = 0;
}

void UITask::goHome() {
  if (curr == splash) return;
  if (_sos == SOS_COUNTDOWN) { cancelSos(); return; }   // any press cancels
  if (curr == msg_preview) ((ChatScreen *) msg_preview)->close();
  ((HomeScreen *) home)->resetPage();
  gotoHomeScreen();
}
#endif

void UITask::openMenu() {
#if UI_EINK_DASHBOARD
  if (curr == NULL || curr == menu || curr == splash) return;
  ((ContextMenu *) menu)->open(curr);
  setCurrScreen(menu);
#endif
}

void UITask::closeMenu(UIScreen* back) {
  if (curr == menu) setCurrScreen(back ? back : home);
}

#if UI_EINK_DASHBOARD
bool UITask::gotoMessages() {
  if (getUnreadCount() == 0) return false;
  return openChat();
}

bool UITask::openChat() {
  if (((ChatScreen *) msg_preview)->count() == 0) return false;
  ((ChatScreen *) msg_preview)->open();
  setCurrScreen(msg_preview);
  return true;
}

int UITask::getUnreadCount() const {
  return ((ChatScreen *) msg_preview)->unread();
}

int UITask::getUnreadSenders(char names[][24], int max) const {
  return ((ChatScreen *) msg_preview)->getSenders(names, max);
}

int UITask::getFeed(const FeedItem** out, int max, int start) const {
  return ((ChatScreen *) msg_preview)->getItems(out, max, start);
}

int UITask::getFeedCount() const {
  return ((ChatScreen *) msg_preview)->count();
}

void UITask::openBluetooth() { setCurrScreen(bt_screen); }

const char* UITask::getModelName() const {
  const char* m = _board->getManufacturerName();
  if (strncmp(m, "LilyGo ", 7) == 0) m += 7;
  return m;
}

void UITask::openContactQR() {
  ((ContactQRScreen *) qr_screen)->build();
  setCurrScreen(qr_screen);
}

void UITask::pairNewPhone() {
#if defined(NRF52_PLATFORM) && defined(BLE_PIN_CODE)
  disableBluetooth();
  Bluefruit.Periph.clearBonds();   // the phone must also "forget" this device
  enableBluetooth();
  showAlert("Pair with the PIN", 1500);
#else
  showAlert("Not supported", 1000);
#endif
  setCurrScreen(bt_screen);
}

void UITask::closeOverlay(UIScreen* back) {
  if (curr == picker) setCurrScreen(back ? back : home);
}

int UITask::getChannelUnread(DashChan* out, int max) const {
  return ((ChatScreen *) msg_preview)->getChannelUnread(out, max);
}

// ---- messages written on the device
bool UITask::sendText(const MsgTarget& to, const char* text) {
  if (!to.valid) return false;
  uint32_t ts = rtc_clock.getCurrentTimeUnique();
  _ack_wait = 0;
  if (to.ch >= 0) {
    ChannelDetails cd;
    if (!channelTarget(to.ch).valid || !the_mesh->getChannel(to.ch, cd)) return false;
    return the_mesh->sendGroupMessage(ts, cd.channel, _node_prefs->node_name, text, strlen(text));
  }
  const ContactInfo* c = the_mesh->lookupContactByPubKey(to.key, sizeof(to.key));
  if (c == NULL || c->type != ADV_TYPE_CHAT) return false;
  uint32_t ack = 0, timeout;
  if (the_mesh->sendMessage(*c, ts, 0, text, ack, timeout) == MSG_SEND_FAILED) return false;
  _ack_wait = ack;
  return true;
}

void UITask::onACKRecv(uint32_t ack_crc) {
  if (_ack_wait == 0 || ack_crc != _ack_wait) return;
  _ack_wait = 0;
  showAlert("Delivered", 1200);
  _next_refresh = 100;
}

void UITask::sendBuzz(const uint8_t* key) {
  MsgTarget t;
  memcpy(t.key, key, sizeof(t.key));
  t.valid = true;
  bool ok = sendText(t, "*buzz*");
  showAlert(ok ? "Buzz sent" : "Not a contact", 1000);
  if (ok) playTone(TONE_ACK);
}

MsgTarget UITask::contactTarget(const uint8_t* key) const {
  MsgTarget t;
  t.name[0] = 0;
  memcpy(t.key, key, sizeof(t.key));
  const ContactInfo* c = the_mesh->lookupContactByPubKey(key, sizeof(t.key));
  t.valid = c != NULL && c->type == ADV_TYPE_CHAT;
  if (t.valid) StrHelper::strncpy(t.name, c->name, sizeof(t.name));
  return t;
}

MsgTarget UITask::channelTarget(int ch) const {
  MsgTarget t;
  ChannelDetails cd;
  t.name[0] = 0;
  memset(t.key, 0, sizeof(t.key));
  t.ch = ch;
  t.valid = ch >= 0 && !_node_prefs->isChannelOff(ch) && the_mesh->getChannel(ch, cd) && cd.name[0];
  if (t.valid) StrHelper::strncpy(t.name, cd.name, sizeof(t.name));
  return t;
}

MsgTarget UITask::sendTarget() const {
  static const uint8_t NOBODY[6] = { 0 };
  if (_node_prefs->ui_send_ch > 0) return channelTarget(_node_prefs->ui_send_ch - 1);
  if (memcmp(_node_prefs->ui_send_key, NOBODY, sizeof(NOBODY)) != 0) return contactTarget(_node_prefs->ui_send_key);
  return channelTarget(-1);
}

bool UITask::isOpenChannel(int ch) const {
  static const uint8_t PUBLIC_KEY[4] = { 0x8b, 0x33, 0x87, 0xe9 };   // start of the well-known Public key
  ChannelDetails cd;
  return the_mesh->getChannel(ch, cd) && (cd.name[0] == '#' || memcmp(cd.channel.secret, PUBLIC_KEY, sizeof(PUBLIC_KEY)) == 0);
}

void UITask::askSendTo(UIScreen* back) {
  setCurrScreen(menu);
  ((ContextMenu *) menu)->openAsk(back);
}

void UITask::channelsHidden() { ((ChatScreen *) msg_preview)->dropHidden(); }

void UITask::openReply(const MsgTarget& to, UIScreen* back) {
  if (!to.valid) { showAlert("Can't reply here", 1200); return; }
  _reply_to = to;
  char title[40];
  const bool channel = to.ch >= 0;
  snprintf(title, sizeof(title), channel ? "To channel %s" : "To %s", to.name);
  ((PickerScreen *) picker)->open(back, PICK_REPLY, title, QUICK_REPLIES, N_OF(QUICK_REPLIES) - (channel ? 1 : 0));   // location: contacts only
  setCurrScreen(picker);
}

void UITask::openShare(const MsgTarget& to, UIScreen* back) {
  if (!to.valid) { showAlert("Not a contact", 1200); return; }
  _reply_to = to;
  int n = N_OF(SHARE_OPTIONS) - (isSharingWith(to.key) ? 0 : 1);   // "Stop" only while sharing
  ((PickerScreen *) picker)->open(back, PICK_SHARE, "Share my location", SHARE_OPTIONS, n);
  setCurrScreen(picker);
}

void UITask::sendReply(int idx) {
  bool ok = sendText(_reply_to, QUICK_REPLIES[idx]);
  if (ok) { ((ChatScreen *) msg_preview)->addSent(_reply_to, QUICK_REPLIES[idx]); playTone(TONE_ACK); }
  showAlert(ok ? "Sent" : "Not sent", 1200);
}

void UITask::pickerDone(uint8_t kind, int idx) {
  if (kind == PICK_REPLY && idx >= 0 && idx < N_OF(QUICK_REPLIES)) {
    if (_reply_to.ch >= 0) {   // a broadcast: say who reads it before it goes out
      static const char* const OPT[] = { "Don't send", "Send" };
      char title[48];
      snprintf(title, sizeof(title), "Send to %s?", _reply_to.name);
      _cast_reply = idx;
      ((PickerScreen *) picker)->open(curr, PICK_CAST, title, OPT, N_OF(OPT), isOpenChannel(_reply_to.ch) ? "Everyone can read it" : "The whole channel can read it");
      setCurrScreen(picker);
    } else if (idx == N_OF(QUICK_REPLIES) - 1) openShare(_reply_to, curr);
    else sendReply(idx);
  } else if (kind == PICK_CAST) {
    if (idx == 1) sendReply(_cast_reply);
  } else if (kind == PICK_SOS) {
    if (idx == 1) cancelSos();
  } else if (kind == PICK_SHARE) {
    if (idx < 0 || idx >= N_OF(SHARE_MINUTES)) {
      _share_end = 0;
      showAlert("Sharing stopped", 1200);
      return;
    }
    int32_t lat, lon;
    if (!getPosition(lat, lon, SHARE_MAX_FIX_AGE)) { showAlert("No GPS fix yet", 1500); return; }
    _share_to = _reply_to;
    _share_end = millis() + SHARE_MINUTES[idx] * 60000UL;
    if (_share_end == 0) _share_end = 1;
    _share_next = millis();
    showAlert("Sharing location", 1500);
  }
}

void UITask::shareLoop() {
  if (_share_end == 0 || !due(_share_next)) return;
  if (due(_share_end)) { _share_end = 0; return; }
  _share_next = millis() + SHARE_EVERY_MS;
  int32_t lat, lon;
  if (!getPosition(lat, lon, SHARE_MAX_FIX_AGE)) return;   // never send an old place as live
  char msg[64];
  int mins = (int)((_share_end - millis() + 59999UL) / 60000UL);
  snprintf(msg, sizeof(msg), "Location: %.5f,%.5f (live, %d min)", lat / 1e6, lon / 1e6, mins);
  sendText(_share_to, msg);
  _ack_wait = 0;   // no "Delivered" toast every two minutes
}

void UITask::openContacts() {
  ((ContactsScreen *) contacts_screen)->open();
  setCurrScreen(contacts_screen);
}

// ---- position
bool UITask::getPosition(int32_t& lat, int32_t& lon, uint32_t max_age) const {
  LocationProvider* p = sensors.getLocationProvider();
  if (p != NULL && p->getLastFixAge() <= max_age) {
    lat = p->getLatitude(); lon = p->getLongitude();
    return true;
  }
  if (max_age < UINT32_MAX - 1 || (sensors.node_lat == 0 && sensors.node_lon == 0)) return false;
  lat = (int32_t)(sensors.node_lat * 1e6); lon = (int32_t)(sensors.node_lon * 1e6);   // set by hand
  return true;
}

void UITask::saveSpot() {
  int32_t lat, lon;
  if (!getPosition(lat, lon, SHARE_MAX_FIX_AGE)) { showAlert("No GPS fix yet", 1500); return; }
  _node_prefs->ui_spot_lat = lat;
  _node_prefs->ui_spot_lon = lon;
  commitPrefs();
  showAlert("Spot saved", 1200);
}

void UITask::clearSpot() {
  _node_prefs->ui_spot_lat = _node_prefs->ui_spot_lon = 0;
  commitPrefs();
  showAlert("Spot cleared", 1200);
}

void UITask::setGps(bool on) {
  LocationProvider* p = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  if (p != NULL) p->setGpsOn(on);
}

// ---- SOS
void UITask::openSos() {
  if (_sos == SOS_OFF) {
    _sos = SOS_COUNTDOWN;
    _sos_at = millis() + SOS_COUNTDOWN_MS;
    _sos_tick = millis();
    _sos_sent = 0;
  }
  setCurrScreen(sos_screen);
}

void UITask::askStopSos() {
  static const char* const OPT[] = { "Keep sending", "Stop SOS" };
  ((PickerScreen *) picker)->open(sos_screen, PICK_SOS, "SOS is active", OPT, N_OF(OPT));
  setCurrScreen(picker);
}

void UITask::cancelSos() {
  bool active = _sos == SOS_ACTIVE;
  _sos = SOS_OFF;
  _sos_fav = -1;
  if (_sos_gps) { setGps(false); _sos_gps = false; }
  showAlert(active ? "SOS stopped" : "SOS cancelled", 1500);
  gotoHomeScreen();
}

int UITask::sosSecs() const {
  long left = (long)(_sos_at - millis());
  return left > 0 ? (int)((left + 999) / 1000) : 0;
}

void UITask::sosLoop() {
  if (_sos_heard) {
    _sos_heard = false;
    wakeDisplay();
    if (_sos == SOS_OFF && _ring_end == 0) openChat();   // never replaces the own SOS or a ringing alarm
    char msg[32], who[sizeof(_sos_from)];
    dash::latinize(who, _sos_from, sizeof(who));
    snprintf(msg, sizeof(msg), "SOS: %.16s", who);
    showAlert(msg, 6000);
    playTone(TONE_SOS);
  }
  if (_sos == SOS_OFF) return;

  if (_sos == SOS_COUNTDOWN) {
    if (!due(_sos_at)) {
      if (due(_sos_tick)) { _sos_tick += 1000; playTone(TONE_TICK); _next_refresh = 0; }
      return;
    }
    _sos = SOS_ACTIVE;
    if (!getGPSState() && _sensors != NULL && _sensors->getLocationProvider() != NULL) { setGps(true); _sos_gps = true; }
    _saver_on = false;
  }

  char msg[120];
  int32_t lat, lon;
  if (_sos_stale && getPosition(lat, lon, 60)) { _sos_stale = false; _sos_at = millis(); }   // GPS just got a fix: tell them now
  bool round = due(_sos_at);
  if (!round && (_sos_fav < 0 || !due(_sos_fav_at))) return;
  if (getPosition(lat, lon, SHARE_MAX_FIX_AGE))
    snprintf(msg, sizeof(msg), "SOS! %s needs help at %.5f,%.5f", _node_prefs->node_name, lat / 1e6, lon / 1e6);
  else if (getPosition(lat, lon, UINT32_MAX - 1))
    snprintf(msg, sizeof(msg), "SOS! %s needs help at %.5f,%.5f (old position)", _node_prefs->node_name, lat / 1e6, lon / 1e6);
  else
    snprintf(msg, sizeof(msg), "SOS! %s needs help, position unknown", _node_prefs->node_name);

  if (round) {
    _sos_stale = !getPosition(lat, lon, SHARE_MAX_FIX_AGE);
    MsgTarget to = sendTarget();
    bool ok = sendText(to, msg);
    _sos_counted = false;
    if (ok && _sos_sent == 0) ((ChatScreen *) msg_preview)->addSent(to, msg);
    if (ok) sosCounted();
    _sos_at = millis() + SOS_REPEAT_MS;
    _sos_fav = MAX_ANON_CONTACTS;
    _sos_fav_sent = 0;
    _sos_fav_at = millis() + (ok ? 4000 : 0);
    _next_refresh = 100;
    return;
  }
  // favourites one at a time, so the queue and the airtime budget are not flooded
  ContactInfo c;
  while (_sos_fav >= 0) {
    if (_sos_fav_sent >= SOS_MAX_FAVS || _sos_fav >= the_mesh->getTotalContactSlots() || !the_mesh->getContactByIdx(_sos_fav, c)) {
      _sos_fav = -1;
      break;
    }
    _sos_fav++;
    if (c.isEmptySlot() || c.type != ADV_TYPE_CHAT || !c.isFav()) continue;
    MsgTarget t;
    memcpy(t.key, c.id.pub_key, sizeof(t.key));
    t.valid = true;
    MsgTarget main = sendTarget();
    if (main.valid && main.ch < 0 && memcmp(main.key, t.key, sizeof(t.key)) == 0) continue;   // already sent in this round
    if (sendText(t, msg)) sosCounted();   // "Delivered" tells the sender that somebody got it
    _sos_fav_sent++;
    _sos_fav_at = millis() + 4000;
    break;
  }
}

// one round = one "time sent", whoever it reached first
void UITask::sosCounted() {
  if (_sos_counted) return;
  _sos_counted = true;
  if (_sos_sent++ == 0) playTone(TONE_ACK);
  _next_refresh = 100;
}

int UITask::sosTargets(char* out, int n) const {
  MsgTarget t = sendTarget();
  int favs = 0;
  ContactInfo c;
  for (int i = MAX_ANON_CONTACTS; favs < SOS_MAX_FAVS && i < the_mesh->getTotalContactSlots() && the_mesh->getContactByIdx(i, c); i++) {
    if (c.isEmptySlot() || c.type != ADV_TYPE_CHAT || !c.isFav()) continue;
    if (!(t.valid && t.ch < 0 && memcmp(t.key, c.id.pub_key, sizeof(t.key)) == 0)) favs++;
  }
  char name[18];
  dash::latinize(name, t.valid ? t.name : "", sizeof(name));
  if (t.valid && favs) snprintf(out, n, "%s + %d fav.", name, favs);
  else if (t.valid) snprintf(out, n, "%s", name);
  else snprintf(out, n, "%d favourite%s", favs, favs == 1 ? "" : "s");
  return favs + (t.valid ? 1 : 0);
}

// may run inside a display refresh: only note it, loop() does the rest.
// One ring a minute: the same SOS can arrive by channel and directly.
void UITask::sosHeard(const char* from) {
  if (_sos_ring_ms != 0 && millis() - _sos_ring_ms < 60000UL) return;
  _sos_ring_ms = millis();
  if (_sos_ring_ms == 0) _sos_ring_ms = 1;
  StrHelper::strncpy(_sos_from, from, sizeof(_sos_from));
  _sos_heard = true;
}

void UITask::wakeDisplay() {
  if (_display == NULL) return;
  if (!_display->isOn()) _display->turnOn(_node_prefs->ui_max_partial);
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _next_refresh = 0;
}

// ---- clock: quiet hours and alarm
int UITask::localMinutes(uint32_t* day) const {
  uint32_t now = rtc_clock.getCurrentTime();
  if (now < MIN_VALID_EPOCH) return -1;
  uint32_t local = (uint32_t)((int64_t)now + (int64_t)(_node_prefs->tz_offset * 3600.0f));
  if (day) *day = local / 86400;
  return (int)(local % 86400 / 60);
}

bool UITask::inQuietHours() const {
  int q = _node_prefs->ui_quiet_hours, m = localMinutes();
  if (q <= 0 || q >= N_OF(QUIET_NAMES) || m < 0) return false;
  int h = m / 60;
  if (QUIET_FROM[q] < QUIET_TO[q]) return h >= QUIET_FROM[q] && h < QUIET_TO[q];
  return h >= QUIET_FROM[q] || h < QUIET_TO[q];
}

void UITask::clockLoop() {
  if (_ring_end != 0) {
    if (due(_ring_end)) stopAlarm();
    else if (due(_ring_next)) { _ring_next = millis() + 4000; playTone(TONE_ALARM); }
    return;
  }
  if (!due(_next_clock)) return;
  _next_clock = millis() + 2000;
  uint32_t day = 0;
  int at = alarmMinutes(_node_prefs->ui_alarm);
  if (at >= 0 && localMinutes(&day) == at && day != _alarm_day) { _alarm_day = day; startAlarm(); }
}

void UITask::startAlarm() {
  _ring_end = millis() + 120000UL;
  if (_ring_end == 0) _ring_end = 1;
  _ring_next = millis();
  wakeDisplay();
  if (_sos != SOS_COUNTDOWN) setCurrScreen(alarm_screen);
}

void UITask::stopAlarm() {
  _ring_end = 0;
#ifdef PIN_BUZZER
  buzzer.stop();
#endif
  if (curr == alarm_screen) gotoHomeScreen();
  wakeDisplay();
}

// ---- battery: remaining time from the measured drain, GPS off when low
void UITask::battLoop() {
  if (!due(_next_batt_avg)) return;
  _next_batt_avg = millis() + 60000UL;
  int mv = getBattMilliVolts();
  if (mv <= 0) return;
  if (board.isExternalPowered()) {
    _batt_n = 0;
    _batt_mv = 0;
    _saver_skip = false;
    if (_saver_on) { _saver_on = false; setGps(true); }
    return;
  }
  if (_batt_mv == 0) { _batt_mv = mv; _next_batt_hist = millis() + 900000UL; }   // let the voltage settle first
  else _batt_mv = (_batt_mv * 7 + mv) / 8;
  if (due(_next_batt_hist)) {
    _next_batt_hist = millis() + 900000UL;
    if (_batt_n == BATT_HIST) { memmove(_batt_hist, _batt_hist + 1, (BATT_HIST - 1) * sizeof(_batt_hist[0])); _batt_n--; }
    _batt_hist[_batt_n++] = _batt_mv;
  }
  if (_node_prefs->ui_batt_saver && !_saver_on && !_saver_skip && _sos == SOS_OFF && _share_end == 0
      && battPercent(_batt_mv) < LOW_BATT_PCT && getGPSState()) {
    _saver_on = true;
    setGps(false);
    showAlert("Low battery: GPS off", 2500);
    _next_refresh = 0;
  }
}

int UITask::battHoursLeft() const {
  if (_batt_n < 4) return -1;   // 45 min of data
  int drop = _batt_hist[0] - _batt_hist[_batt_n - 1];
  if (drop < 12) return -1;     // below the ADC noise
#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  int left = _batt_hist[_batt_n - 1] - AUTO_SHUTDOWN_MILLIVOLTS;
#else
  int left = _batt_hist[_batt_n - 1] - BATT_MIN_MILLIVOLTS;
#endif
  return left <= 0 ? 0 : left * (_batt_n - 1) / (drop * 4);   // samples are 15 min apart
}

// ---- sounds and haptics. The piezo plays one note at a time, so each event has its own rhythm.
void UITask::playTone(uint8_t tone) {
  static const struct { const char* song; uint8_t fx[6]; } T[] = {
    /* ACK     */ { "ack:d=32,o=8,b=120:c", { 0 } },
    /* NODE    */ { NULL, { 8 } },                                              // soft bump
    /* CHANNEL */ { "ch:d=16,o=6,b=140:g,c", { 7 } },                           // single soft
    /* DM      */ { "dm:d=16,o=6,b=180:e,g,8b", { 10 } },                       // double click
    /* MENTION */ { "men:d=16,o=6,b=180:b,p,b,p,8e7", { 12 } },                 // triple click
    /* BUZZ    */ { "bz:d=32,o=5,b=140:c6,g,c6,g,c6,g,8p,c6,g,c6,g,c6,g", { 47, 0x80 | 15, 47 } },
    /* TICK    */ { "tk:d=32,o=7,b=120:a", { 1 } },
    /* SOS     */ { "sos:d=8,o=6,b=140:16a,16p,16a,16p,16a,8p,4a,16p,4a,16p,4a,8p,16a,16p,16a,16p,16a",
                    { 16, 0x80 | 40, 16, 0x80 | 40, 16 } },                     // three long alerts
    /* ALARM   */ { "al:d=8,o=6,b=160:c,e,g,4c7,8p,c,e,g,4c7", { 16 } },
  };
  if (tone >= N_OF(T)) return;
  if (tone < TONE_TICK && inQuietHours()) return;
  if (tone == TONE_BUZZ) {   // a peer spamming "*buzz*" cannot drive the motor continuously
    if (_last_buzz != 0 && millis() - _last_buzz < 3000UL) return;
    _last_buzz = millis();
  }
#ifdef PIN_BUZZER
  if (T[tone].song != NULL && (_ring_end == 0 || tone == TONE_ALARM)) {
    if (tone == TONE_ALARM) buzzer.quiet(false);   // an alarm set by the user also rings with the sound off
    buzzer.play(T[tone].song);
    buzzer.quiet(_node_prefs->buzzer_quiet);
  }
#endif
#if defined(HAS_DRV2605) && !defined(PIN_VIBRATION)
  if (T[tone].fx[0]) vibration.play(T[tone].fx, sizeof(T[tone].fx), tone >= TONE_DM);
#elif defined(UI_HAS_VIBRATION)
  if (T[tone].fx[0]) vibration.trigger();
#endif
}
#else
bool UITask::gotoMessages() {
  if (getUnreadCount() == 0) return false;
  setCurrScreen(msg_preview);
  return true;
}

int UITask::getUnreadCount() const {
  return ((MsgPreviewScreen *) msg_preview)->getUnread();
}

int UITask::getUnreadSenders(char names[][24], int max) const {
  return ((MsgPreviewScreen *) msg_preview)->getSenders(names, max);
}
#endif

void UITask::showAlert(const char* text, int duration_millis) {
  StrHelper::strncpy(_alert, text, sizeof(_alert));
  _alert_expiry = millis() + duration_millis;
}

void UITask::notify(UIEventType t) {
#if UI_EINK_DASHBOARD
  switch (t) {
    case UIEventType::contactMessage:
    case UIEventType::roomMessage:       playTone(TONE_DM); break;
    case UIEventType::channelMessage:    playTone(TONE_CHANNEL); break;
    case UIEventType::newContactMessage: playTone(TONE_NODE); break;
    case UIEventType::ack:               playTone(TONE_ACK); break;
    default: break;
  }
#else
#if defined(PIN_BUZZER)
switch(t){
  case UIEventType::contactMessage:
    // gemini's pick
    buzzer.play("MsgRcv3:d=4,o=6,b=200:32e,32g,32b,16c7");
    break;
  case UIEventType::channelMessage:
    buzzer.play("kerplop:d=16,o=6,b=120:32g#,32c#");
    break;
  case UIEventType::ack:
    buzzer.play("ack:d=32,o=8,b=120:c");
    break;
  case UIEventType::roomMessage:
  case UIEventType::newContactMessage:
  case UIEventType::none:
  default:
    break;
}
#endif

#ifdef UI_HAS_VIBRATION
  // Trigger vibration for all UI events except none
  if (t != UIEventType::none) {
    vibration.trigger();
  }
#endif
#endif
}

void UITask::onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  // we only want to show text messages on display, not cli data
  if (!(txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN)) return;

  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
#if UI_EINK_DASHBOARD
  // no screen jump: the Home card and Chats page show it; a buzz always rings, an SOS opens the chat
  auto added = ((ChatScreen *) msg_preview)->addMessage(path_count, from.name, from.id.pub_key, NULL, -1, text);
  const bool sos = strncmp(text, "SOS!", 4) == 0;
  int32_t lat, lon;
  if (dash::parseLoc(text, lat, lon)) {   // the radar shows where they are now
    ContactInfo* c = the_mesh->lookupContactByPubKey(from.id.pub_key, PUB_KEY_SIZE);
    if (c) { c->gps_lat = lat; c->gps_lon = lon; }
  }
  if (added == ChatScreen::LIVE_UPDATE) { _next_refresh = 100; return; }   // silent, does not wake the panel
  if (sos) sosHeard(from.name);
  else if (added == ChatScreen::NEW_BUZZ) playTone(TONE_BUZZ);
#else
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, from.name, text);
  setCurrScreen(msg_preview);
#endif

  if (_display != NULL) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
    }
    if (_display->isOn()) {
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
      _next_refresh = 100;  // trigger refresh
      if (_node_prefs->ui_backlight_on_msgs) {
        _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
      }
    }
  }

#if UI_EINK_DASHBOARD
  if (!hasConnection() && !sos && added == ChatScreen::NEW_MSG) playTone(TONE_DM);
#else
  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
#endif
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  char mention[sizeof(_node_prefs->node_name) + 4];
  snprintf(mention, sizeof(mention), "@[%s]", _node_prefs->node_name);   // app mention format
  const bool mentioned = strstr(text, mention) != NULL;
#if UI_EINK_DASHBOARD
  int ch = strcmp(channel_details.name, "Unknown") ? the_mesh->findChannelIdx(channel_details.channel) : -1;
  if (_node_prefs->isChannelOff(ch)) return;   // hidden on this device; the phone still gets it
#endif
  if (mentioned) _alerts++;

  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
#if UI_EINK_DASHBOARD
  ((ChatScreen *) msg_preview)->addMessage(path_count, NULL, NULL, channel_details.name, ch, text);
  const char* body = strstr(text, ": ");   // "Sender: message"
  const bool sos = body != NULL && strncmp(body + 2, "SOS!", 4) == 0;
  if (sos) {
    char who[sizeof(_sos_from)];
    size_t l = body - text;
    if (l >= sizeof(who)) l = sizeof(who) - 1;
    memcpy(who, text, l); who[l] = 0;
    sosHeard(who);
  }
#else
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, channel_details.name, text);
  setCurrScreen(msg_preview);
#endif

  if (_display != NULL) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
    }
    if (_display->isOn()) {
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
    _next_refresh = 100;  // trigger refresh
    }
  }

#if UI_EINK_DASHBOARD
  if (!hasConnection() && !sos) playTone(mentioned ? TONE_MENTION : TONE_CHANNEL);
#else
  if (!hasConnection()) {
    notify(UIEventType::channelMessage);
  }
#endif
}

void UITask::onQueueSizeChanged(int msgcount) {
  _msgcount = msgcount;
#if UI_EINK_DASHBOARD
  _next_refresh = 100;   // phone fetched the queue: just refresh, no screen jump
#else
  if (msgcount == 0) {
    gotoHomeScreen();
  }
#endif
}

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
#if !UI_EINK_DASHBOARD   // the dashboard signals companions only, at most every 10 min (below)
  if (!hasConnection()) {
    notify(UIEventType::newContactMessage);
  }
#endif

  ((HomeScreen *) home)->addToRecents(contact);
#if UI_EINK_DASHBOARD
  // companions' adverts show up in the chat as "pings"; a light tap at most every 10 min
  if (contact.type == ADV_TYPE_CHAT && ((ChatScreen *) msg_preview)->addPing(contact.name, contact.id.pub_key)) {
    if (!hasConnection() && (_last_ping_buzz == 0 || millis() - _last_ping_buzz > 600000UL)) {
      _last_ping_buzz = millis();
      playTone(TONE_NODE);
    }
    _next_refresh = 100;
  }
#endif
}

void UITask::onControlDataRecv(const mesh::Packet* packet) {
#if UI_DISCOVER_SCREEN
  if (packet->payload_len >= 14 && (packet->payload[0] & 0xF0) == CTL_TYPE_NODE_DISCOVER_RESP) {
    ((HomeScreen *) home)->handleDiscoverResponse(packet);
  }
#endif
}

void UITask::userLedHandler() {
#ifdef PIN_STATUS_LED
  int cur_time = millis();
  if (cur_time > next_led_change) {
    if (led_state == 0) {
      led_state = 1;
      if (_msgcount > 0) {
        last_led_increment = LED_ON_MSG_MILLIS;
      } else {
        last_led_increment = LED_ON_MILLIS;
      }
      next_led_change = cur_time + last_led_increment;
    } else {
      led_state = 0;
      next_led_change = cur_time + LED_CYCLE_MILLIS - last_led_increment;
    }
    digitalWrite(PIN_STATUS_LED, led_state == LED_STATE_ON);
  }
#endif
}

void UITask::setCurrScreen(UIScreen* c) {
#if UI_EINK_DASHBOARD
  if (curr == menu && c != menu && menu != NULL) ((ContextMenu *) menu)->leave();
#endif
  curr = c;
  _next_refresh = 100;
}

/*
  hardware-agnostic pre-shutdown activity should be done here
*/
#ifdef UI_EINK_DASHBOARD
// Hibernation screen: short 3-frame animation (partial refresh), then a clean full refresh of
// the final frame, then the panel is put to deep sleep without blanking it.
void UITask::showSleepScreen() {
  if (!_display->isOn()) _display->turnOn();
  dash::DashSleep z;
  memset(&z, 0, sizeof(z));
  char name[24];
  _display->translateUTF8ToBlocks(name, _node_prefs->node_name, sizeof(name));
  z.name = name;
  uint32_t now = rtc_clock.getCurrentTime();
  int mv = getBattMilliVolts();
  z.batt_pct = battPercent(mv);
  z.low_batt = _low_batt_shutdown;
  if (now >= 1735689600UL) {
    DateTime dt((uint32_t)((int64_t)now + (int64_t)(_node_prefs->tz_offset * 3600.0f)));
    snprintf(z.time_str, sizeof(z.time_str), "%02d:%02d", dt.hour(), dt.minute());
  }
  for (int f = 0; f < 3; f++) {
    if (f == 2) _display->forceFullRefresh();   // wipe ghosting of the animation frames
    _display->startFrame();
    _display->setNativeMode(true);
    dash::renderSleep(*_display, z, f);
    _display->endFrame();
    if (f < 2) delay(350);
  }
  _display->turnOffKeepImage();
}
#endif

void UITask::shutdown(bool restart){
  flushPrefs();

  #ifdef PIN_BUZZER
  /* note: we have a choice here -
     we can do a blocking buzzer.loop() with non-deterministic consequences
     or we can set a flag and delay the shutdown for a couple of seconds
     while a non-blocking buzzer.loop() plays out in UITask::loop()
  */
  buzzer.shutdown();
  uint32_t buzzer_timer = millis(); // fail-safe shutdown
  while (buzzer.isPlaying() && (millis() - 2500) < buzzer_timer)
    buzzer.loop();

  #endif // PIN_BUZZER

  if (restart) {
    _board->reboot();
  } else {
#ifdef UI_EINK_DASHBOARD
    if (_display != NULL && _display->isEink()) {
      showSleepScreen();      // leaves the ghost on the panel; e-ink keeps it at zero power
    }
#else
    if (_display->isEink()) {
      _display->turnOff(true);
    }
#endif
    // Power off board including radio, display, GPS and components
    _board->powerOff();
  }
}

bool UITask::isButtonPressed() const {
#ifdef PIN_USER_BTN
  return user_btn.isPressed();
#else
  return false;
#endif
}

void UITask::loop() {
  char c = 0;
#if UI_HAS_JOYSTICK
  int ev = user_btn.check();
  if (_locked) ev = handleLocked(ev, KEY_ENTER);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);  // REVISIT: could be mapped to different key code
  }
  ev = joystick_left.check();
  if (_locked) ev = handleLocked(ev, KEY_LEFT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_LEFT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_LEFT);
  }
  ev = joystick_right.check();
  if (_locked) ev = handleLocked(ev, KEY_RIGHT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_RIGHT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_RIGHT);
  }
  ev = back_btn.check();
  if (_locked && ev != BUTTON_EVENT_NONE
      && ev != BUTTON_EVENT_TRIPLE_CLICK) {   // buzzer toggle still works while locked
    checkDisplayOn(0);
    if (ev == BUTTON_EVENT_DOUBLE_CLICK) {   // unlock needs a joystick press within 3 sec
      _unlock_until = millis() + 3000;
      showAlert("Now press joystick", 3000);
    } else {
      showAlert("Locked: Menu x2", 1200);
    }
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    lockButtons(true);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
#elif defined(PIN_USER_BTN)
  #if UI_EINK_DASHBOARD
  const bool rescue_window = millis() - ui_started_at <= 8000;   // a long hold right after boot = CLI rescue
  if (!rescue_window) user_btn.setLongPress(UI_HOLD_MILLIS);
    #if defined(BACKLIGHT_BTN)
  if (!rescue_window) backlight_btn.setLongPress(UI_HOLD_MILLIS);
  c = navEvent(navSwapped() ? backlight_btn.check() : user_btn.check());   // touch pad or button navigates
    #else
  c = navEvent(user_btn.check());
    #endif
  int ev = BUTTON_EVENT_NONE;
  #else
  int ev = user_btn.check();
  #endif
  #ifdef UI_HAS_NAV_INPUT
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    display.turnOff(true);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_SELECT);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #else
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_NEXT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_PREV);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #endif  
#endif
#if defined(UI_HAS_ROTARY_INPUT)
  RotaryInputEvent rotaryEv = rotary_input.poll();
  if (c == 0 && _display != NULL) {
    if (rotaryEv == RotaryInputEvent::Next) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (rotaryEv == RotaryInputEvent::Prev) {
      c = checkDisplayOn(KEY_PREV);
    }
  }
#endif
#if defined(PIN_USER_BTN_ANA)
  if (abs(millis() - _analogue_pin_read_millis) > 10) {
    int ev = analog_btn.check();
    if (ev == BUTTON_EVENT_CLICK) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (ev == BUTTON_EVENT_LONG_PRESS) {
      c = handleLongPress(KEY_ENTER);
    } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
      c = handleDoubleClick(KEY_PREV);
    } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
      c = handleTripleClick(KEY_SELECT);
    }
    _analogue_pin_read_millis = millis();
  }
#endif
#if defined(DISP_BACKLIGHT) || defined(EXP_PIN_BACKLIGHT)
#if defined(BACKLIGHT_BTN)
  MomentaryButton& light_btn = navSwapped() ? user_btn : backlight_btn;
  if (millis() > next_backlight_btn_check) {
    if (light_btn.isPressed()) {
      if (!_display->isOn()) {
        _display->turnOn(_node_prefs->ui_max_partial);
        _next_refresh = 0;
      }
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000; // extend auto_off for backlight
    }
    next_backlight_btn_check = millis() + 100;
  }
  int bev = light_btn.check();
#if UI_EINK_DASHBOARD
  if (bev != BUTTON_EVENT_NONE && _ring_end != 0) {
    stopAlarm();
  } else if ((bev == BUTTON_EVENT_CLICK || bev == BUTTON_EVENT_DOUBLE_CLICK) && (isModal() || curr == contacts_screen)
             && (curr != sos_screen || navSwapped())) {   // the other button backs out; a stray touch must not stop an SOS
    c = KEY_CANCEL;
  } else if (bev == BUTTON_EVENT_DOUBLE_CLICK) {
    cycleLightMode();
  } else if (bev == BUTTON_EVENT_TRIPLE_CLICK) {   // fail-safe if the navigating control stops responding
    if (navSwapped() || (_swap_confirm != 0 && !due(_swap_confirm))) { _swap_confirm = 0; toggleNavSwap(); }
    else { _swap_confirm = millis() + 5000; showAlert("Again: pad navigates", 2000); _next_refresh = 0; }   // never by a stray touch
  }
#else
  if (bev == BUTTON_EVENT_DOUBLE_CLICK) {
    _display->forceFullRefresh();
  } else if (bev == BUTTON_EVENT_TRIPLE_CLICK) {
    _display->turnOff(true);
    _backlight_off = 0;
  }
#endif
#endif

  bool backlight_state;
  if (_node_prefs->ui_backlight_delay == -1) {
    backlight_state = true;
  } else if (_node_prefs->ui_backlight_delay < -1) {
    backlight_state = false;
  } else if (_node_prefs->ui_backlight_delay == 0) {
    backlight_state = false;
    #ifdef BACKLIGHT_BTN
      backlight_state = light_btn.isPressed();
    #endif
  } else {
    backlight_state = (millis() < _backlight_off);
  }
#if UI_EINK_DASHBOARD
  if (backlight_state != _light_lit) {   // status bar shows the light state
    _light_lit = backlight_state;
    if (_display->isOn()) _next_refresh = 0;
  }
#endif

#if defined(DISP_BACKLIGHT)
  digitalWrite(DISP_BACKLIGHT, backlight_state);
#elif defined(EXP_PIN_BACKLIGHT)
  expander.digitalWrite(EXP_PIN_BACKLIGHT, backlight_state);
#endif
#endif

  if (c != 0 && curr) {
    curr->handleInput(c);
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    _next_refresh = 100;  // trigger refresh
  }

  userLedHandler();

#ifdef PIN_BUZZER
  if (buzzer.isQuiet() != (bool)_node_prefs->buzzer_quiet) buzzer.quiet(_node_prefs->buzzer_quiet);
  if (buzzer.isPlaying())  buzzer.loop();
#endif

  if (_prefs_save_at != 0 && (long)(millis() - _prefs_save_at) >= 0) flushPrefs();

#if UI_EINK_DASHBOARD
  clockLoop();
  sosLoop();
  shareLoop();
  battLoop();
  cleanLoop();
  if (radio_driver.getPacketsRecv() != _last_n_recv) {   // feeds the "last heard" tile
    _last_n_recv = radio_driver.getPacketsRecv();
    _last_rx_ms = millis();
  }
#endif
  if (curr) curr->poll();
  if (_sleep_pending && !isButtonPressed() && millis() > _alert_expiry) {
    _sleep_pending = false;
    shutdown();
  }

  if (_display != NULL && _display->isOn()) {
    if (millis() >= _next_refresh && curr) {
      _display->startFrame();
      int delay_millis = curr->render(*_display);
      if (millis() < _alert_expiry
#if UI_EINK_DASHBOARD
          && !_display->setNativeMode(true)
#else
          && true
#endif
         ) {  // render alert popup
        _display->setTextSize(1);
        int y = _display->height() / 3;
        int p = _display->height() / 32;
        _display->setColor(UIColor::popup_bkg);
        _display->fillRect(p, y, _display->width() - p*2, y);
        _display->setColor(UIColor::popup_txt);  // draw box border
        _display->drawRect(p, y, _display->width() - p*2, y);
        _display->drawTextCentered(_display->width() / 2, y + p*3, _alert);
        _next_refresh = _alert_expiry;   // will need refresh when alert is dismissed
#if UI_EINK_DASHBOARD
      } else if (millis() < _alert_expiry) {   // HUD toast in native mode
        dash::renderToast(*_display, _alert);
        _next_refresh = _alert_expiry;
#endif
      } else {
        _next_refresh = millis() + delay_millis;
      }
      _display->endFrame();
    }
    if (_node_prefs->ui_auto_off_delay > 0) {
#ifdef KEEP_DISPLAY_ON_USB
      // Opt-in: refresh the auto-off deadline while externally powered, so the
      // timer counts from the moment external power is removed. Off by default
      // because OLED panels burn in quickly; only enable for LCD targets or
      // where the display is replaceable.
      if (board.isExternalPowered()) {
        _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
      }
#endif
      if (millis() > _auto_off) {
        if (_node_prefs->ui_auto_off_blank &&
              !(_node_prefs->ui_auto_off_keep_msgs 
                          && curr == msg_preview)) { 
            // don't blank if messages are waiting
            _display->turnOff(true);
        } else {
#if UI_EINK_DASHBOARD
          // park on the dashboard with a small sleeping ghost in the clock slot
          // (the stock top-right sleep icon would cover the battery)
          if (curr != home) setCurrScreen(home);
          ((HomeScreen *) home)->resetPage();
          dash::resting() = true;
          _display->startFrame();
          home->render(*_display);
          _display->endFrame();
          dash::resting() = false;
          _display->turnOffKeepImage();
#else
          _display->turnOff();
#endif
        }
      }
    }
  }

#ifdef UI_HAS_VIBRATION
  vibration.loop();
#endif

#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  if (millis() > next_batt_chck) {
    uint16_t milliVolts = getBattMilliVolts();
    if (milliVolts > 0 && milliVolts < AUTO_SHUTDOWN_MILLIVOLTS) {
      if(!board.isExternalPowered()) {
#ifdef UI_EINK_DASHBOARD
        _low_batt_shutdown = true;
        if (_display != NULL && !_display->isEink()) {
#else
        if (_display != NULL) {
#endif
          _display->startFrame();
          _display->setTextSize(2);
          _display->setColor(UIColor::warning_txt);
          _display->drawTextCentered(_display->width() / 2, 20, "Low Battery.");
          _display->drawTextCentered(_display->width() / 2, 40, "Shutting Down!");
          _display->endFrame();
          if (_display->isEink() == false) { delay(3000); }
        }
        shutdown();
      }
    }
    next_batt_chck = millis() + 8000;
  }
#endif
}

char UITask::checkDisplayOn(char c) {
  if (_display != NULL) {
    if (!_display->isOn()) {
      _display->turnOn(_node_prefs->ui_max_partial);   // turn display on and consume event
      c = 0;
#if UI_EINK_DASHBOARD
      if (curr == menu) setCurrScreen(home);
      if (curr == home) ((HomeScreen *) home)->resetPage();   // wake up on the dashboard
#endif
    }
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    if (_node_prefs->ui_backlight_on_keys) {
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
    }
    _next_refresh = 0;  // trigger refresh
  }
  return c;
}

char UITask::handleLongPress(char c) {
  if (millis() - ui_started_at < 8000) {   // long press in first 8 seconds since startup -> CLI/rescue
    the_mesh->enterCLIRescue();
    c = 0;   // consume event
  }
  return c;
}

char UITask::handleDoubleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: double-click triggered");
  checkDisplayOn(c);
  return c;
}

char UITask::handleTripleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: triple click triggered");
  checkDisplayOn(c);
  toggleBuzzer();
  c = 0;
  return c;
}

#if UI_HAS_JOYSTICK
// buttons locked: ignore the joystick, except a press just after Menu double-click (unlock)
int UITask::handleLocked(int ev, char key) {
  if (ev == BUTTON_EVENT_NONE) return ev;
  if (ev == BUTTON_EVENT_LONG_PRESS && millis() - ui_started_at < 8000) return ev;  // keep CLI/rescue

  if (_display != NULL && _display->isOn()) {   // if screen is off, leave it off
    if (key == KEY_ENTER && ev == BUTTON_EVENT_CLICK && millis() < _unlock_until) {
      lockButtons(false);
    } else {
      checkDisplayOn(0);
      showAlert("Locked: Menu x2", 1200);
    }
  }
  return BUTTON_EVENT_NONE;
}

void UITask::lockButtons(bool lock) {
  _locked = lock;
  _unlock_until = 0;
  checkDisplayOn(0);
  showAlert(lock ? "Keys locked" : "Unlocked", 800);
}
#endif

bool UITask::getGPSState() {
  if (_sensors != NULL) {
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        return !strcmp(_sensors->getSettingValue(i), "1");
      }
    }
  }
  return false;
}

void UITask::toggleGPS() {
    if (_sensors != NULL) {
    // toggle GPS on/off
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        if (strcmp(_sensors->getSettingValue(i), "1") == 0) {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, false);
          notify(UIEventType::ack);
        } else {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, true);
          notify(UIEventType::ack);
        }
#if UI_EINK_DASHBOARD
        if (_saver_on) _saver_skip = true;   // switched by hand while saving: leave it alone until charged
        _saver_on = false;
        _sos_gps = false;
#endif
        commitPrefs();
        showAlert(_node_prefs->getGpsPrefs()->isGpsEnabled() ? "GPS: Enabled" : "GPS: Disabled", 800);
        _next_refresh = 0;
        break;
      }
    }
  }
}

void UITask::triggerGPS() {
  LocationProvider* location = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  if (location != NULL && !(location->hasHardwareEnableState() && !location->isHardwareEnabled())
      && location->startOnce()) {
    notify(UIEventType::ack);
  }
  _next_refresh = 0;
}

#if UI_EINK_DASHBOARD
int UITask::lightMode() const {
  int32_t v = _node_prefs->ui_backlight_delay;
  return v > 0 ? DASH_LIGHT_TIMED : v == 0 ? DASH_LIGHT_HOLD : v == -1 ? DASH_LIGHT_ON : DASH_LIGHT_OFF;
}

int UITask::lightBadge() const {
#if defined(DISP_BACKLIGHT) || defined(EXP_PIN_BACKLIGHT)
  int m = lightMode();
  if (m == DASH_LIGHT_ON || m == DASH_LIGHT_OFF) return m;   // locked modes always shown
  return _light_lit ? m : DASH_LIGHT_NONE;                   // temporary modes only while lit
#else
  return DASH_LIGHT_NONE;
#endif
}

void UITask::cycleLightMode(bool quiet) {   // timed -> hold -> always on -> always off -> timed
  int32_t& v = _node_prefs->ui_backlight_delay;
  const char* msg;
  if (v > 0) { _bl_secs = v; v = 0; msg = "Light: while pressed"; }
  else if (v == 0) { v = -1; msg = "Light: always on"; }
  else if (v == -1) { v = -2; msg = "Light: always off"; }
  else { v = _bl_secs > 0 ? _bl_secs : 5; msg = "Light: auto off"; _backlight_off = millis() + v * 1000; }
  if (!quiet) { commitPrefs(); showAlert(msg, 1200); }
  _next_refresh = 0;
}

bool UITask::navSwapped() const {
#if defined(BACKLIGHT_BTN)
  return _node_prefs->ui_swap_buttons != 0;
#else
  return false;
#endif
}

void UITask::toggleNavSwap() {
#if defined(BACKLIGHT_BTN)
  _node_prefs->ui_swap_buttons = !_node_prefs->ui_swap_buttons;
  commitPrefs();
  showAlert(_node_prefs->ui_swap_buttons ? "Touch pad navigates" : "Button navigates", 1500);
  _next_refresh = 0;
#endif
}
#endif

void UITask::commitPrefs() {
  _prefs_save_at = millis() + 2500;
  if (_prefs_save_at == 0) _prefs_save_at = 1;
}

void UITask::flushPrefs() {
  if (_prefs_save_at == 0) return;
  _prefs_save_at = 0;
  the_mesh->savePrefs();
}

void UITask::toggleBuzzer() {
    // Toggle buzzer quiet mode
  #ifdef PIN_BUZZER
    if (buzzer.isQuiet()) {
      buzzer.quiet(false);
      notify(UIEventType::ack);
    } else {
      buzzer.quiet(true);
    }
    _node_prefs->buzzer_quiet = buzzer.isQuiet();
    commitPrefs();
    showAlert(buzzer.isQuiet() ? "Buzzer: OFF" : "Buzzer: ON", 800);
    _next_refresh = 0;  // trigger refresh
  #endif
}
