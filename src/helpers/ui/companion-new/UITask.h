#pragma once

#include <MeshCore.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/ui/UIScreen.h>
#include <helpers/SensorManager.h>
#include <helpers/BaseChatMesh.h>
#include <helpers/MultiSerialInterface.h>
#include <Arduino.h>
#include <helpers/sensors/LPPDataHelpers.h>

#ifndef LED_STATE_ON
  #define LED_STATE_ON 1
#endif

#ifdef PIN_BUZZER
  #include <helpers/ui/buzzer.h>
#endif
#ifdef PIN_VIBRATION
  #include <helpers/ui/GenericVibration.h>
  #define UI_HAS_VIBRATION 1
#elif defined(HAS_DRV2605)
  #include <helpers/ui/DRV2605Vibration.h>
  #define UI_HAS_VIBRATION 1
#endif

#include <helpers/ui/AbstractUITask.h>
#include <helpers/CompanionNodePrefs.h>

#ifdef UI_NO_DISCOVER_SCREEN
  #error "UI_NO_DISCOVER_SCREEN is obsolete - use -D UI_DISCOVER_SCREEN=0 instead"
#endif

#ifndef UI_DISCOVER_SCREEN
  #define UI_DISCOVER_SCREEN  1
#endif

#if UI_DISCOVER_SCREEN
  #ifdef UI_RECENT_LIST_SIZE
    #define DISCOVERED_NODES_TABLE_SIZE UI_RECENT_LIST_SIZE
  #else
    #define DISCOVERED_NODES_TABLE_SIZE 4
  #endif

struct DiscoveredNode {
  float snr_in;
  float snr_out;
  uint8_t pubkey_prefix[9];
  uint8_t type;
  char name[32];
};
#endif

struct FeedItem;

#if UI_EINK_DASHBOARD
// who a message typed on the device goes to: a channel (ch >= 0) or a contact (key prefix)
struct MsgTarget {
  char name[32];
  uint8_t key[6];
  int8_t ch = -1;
  bool valid = false;
};

enum UiTone : uint8_t { TONE_ACK, TONE_NODE, TONE_CHANNEL, TONE_DM, TONE_MENTION, TONE_BUZZ,
                        TONE_TICK, TONE_SOS, TONE_ALARM };   // from TICK on: not silenced by quiet hours
enum UiPick : uint8_t { PICK_REPLY, PICK_SHARE, PICK_SOS, PICK_CAST };
enum UiSos  : uint8_t { SOS_OFF, SOS_COUNTDOWN, SOS_ACTIVE };
#endif

class UITask : public AbstractUITask {
  DisplayDriver* _display;
  SensorManager* _sensors;
  BaseChatMesh* the_mesh;
  uint32_t _ble_pin;
#ifdef PIN_BUZZER
  genericBuzzer buzzer;
#endif
#ifdef PIN_VIBRATION
  GenericVibration vibration;
#elif defined(HAS_DRV2605)
  DRV2605Vibration vibration;
#endif
  unsigned long _next_refresh, _auto_off;
  NodePrefs* _node_prefs;
  char _alert[80];
  unsigned long _alert_expiry;
  int _msgcount;
  int _alerts = 0;     // channel messages that @mention this node
  unsigned long ui_started_at, next_batt_chck;
  unsigned long next_backlight_btn_check = 0;
  unsigned long _backlight_off = 0;
  int _bl_secs = 5;                // last timed backlight duration
  bool _light_lit = false;
  unsigned long _prefs_save_at = 0;   // 0 = nothing pending; groups quick changes into one flash write
#ifdef PIN_STATUS_LED
  int led_state = 0;
  int next_led_change = 0;
  int last_led_increment = 0;
#endif

#ifdef PIN_USER_BTN_ANA
  unsigned long _analogue_pin_read_millis = millis();
#endif
#if UI_HAS_JOYSTICK
  bool _locked = false;
  unsigned long _unlock_until = 0;
#endif

  UIScreen* splash;
  UIScreen* home;
  UIScreen* msg_preview;
  UIScreen* menu;
  UIScreen* curr;
#if UI_EINK_DASHBOARD
  UIScreen* bt_screen = NULL;
  UIScreen* qr_screen = NULL;
  UIScreen* picker = NULL;
  UIScreen* contacts_screen = NULL;
  UIScreen* sos_screen = NULL;
  UIScreen* alarm_screen = NULL;

  MsgTarget _reply_to;
  uint32_t _ack_wait = 0;          // ack of the last message sent from the device

  // own SOS
  uint8_t _sos = SOS_OFF;
  unsigned long _sos_at = 0;       // end of the countdown, then the next repeat
  unsigned long _sos_tick = 0, _sos_fav_at = 0;
  int _sos_fav = -1;               // contact slot to continue with, -1 = round finished
  int _sos_fav_sent = 0, _sos_sent = 0;
  bool _sos_counted = false;   // this round already reached somebody
  void sosCounted();
  int _cast_reply = 0;         // quick reply waiting for the "everyone can read" confirmation
  bool _sos_stale = false;         // last round went out without a current fix
  bool _sos_gps = false;           // GPS was switched on by the SOS
  // SOS heard from others; set by the receive callback, handled in loop()
  volatile bool _sos_heard = false;
  char _sos_from[24];
  unsigned long _sos_ring_ms = 0;

  // live location share, one contact at a time
  MsgTarget _share_to;
  unsigned long _share_end = 0, _share_next = 0;

  // alarm
  unsigned long _next_clock = 0, _ring_end = 0, _ring_next = 0;   // _ring_end 0 = not ringing
  uint32_t _alarm_day = 0;

  // battery: smoothed voltage and one sample per 15 min while discharging
  static const int BATT_HIST = 13;
  uint16_t _batt_hist[BATT_HIST];
  int _batt_n = 0, _batt_mv = 0;
  unsigned long _next_batt_avg = 0, _next_batt_hist = 0;
  bool _saver_on = false, _saver_skip = false;   // GPS switched off by the saver / user overruled it

  void playTone(uint8_t tone);
  void clockLoop();
  void sosLoop();
  void shareLoop();
  void battLoop();
  void stopAlarm();
  void startAlarm();
  void wakeDisplay();
  void sosHeard(const char* from);
  void setGps(bool on);            // without touching the saved setting
  unsigned long _swap_confirm = 0;
  uint8_t _clean_cycles = 0;       // deep clean of the panel waiting to run
  unsigned long _clean_at = 0;
  void cleanLoop();
  char navEvent(int ev);           // the one-button scheme, same on every screen
  void goHome();                   // dashboard, from anywhere
  bool isModal() const { return curr == menu || curr == picker || curr == sos_screen || curr == alarm_screen; }
  const char* _version = "";
  unsigned long _last_ping_buzz = 0;
  unsigned long _last_buzz = 0;
  uint32_t _last_n_recv = 0;
  unsigned long _last_rx_ms = 0;   // 0 = nothing heard yet
#endif
  bool _sleep_pending = false;
  bool _low_batt_shutdown = false;

  void userLedHandler();

  // Button action handlers
  char checkDisplayOn(char c);
  char handleLongPress(char c);
  char handleDoubleClick(char c);
  char handleTripleClick(char c);
#if UI_HAS_JOYSTICK
  int handleLocked(int ev, char key);
  void lockButtons(bool lock);
#endif

  void setCurrScreen(UIScreen* c);

public:

  UITask(mesh::MainBoard* board, DisplayDriver* display = NULL) : AbstractUITask(board), _display(display), _sensors(NULL) {
    next_batt_chck = _next_refresh = 0;
    ui_started_at = 0;
    curr = NULL;
  }
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
             BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date);

  void gotoHomeScreen() { setCurrScreen(home); }
  bool gotoMessages();
  int  getUnreadCount() const;
  int  getUnreadSenders(char names[][24], int max) const;
  int  getAlertCount() const { return _alerts; }
  void clearAlerts() { _alerts = 0; }
  void sendAdvert();
  void openMenu();
  void closeMenu(UIScreen* back);
#if UI_EINK_DASHBOARD
  void closeOverlay(UIScreen* back);    // picker
  bool isContactsScreen(const UIScreen* s) const { return s == contacts_screen; }
  int getChannelUnread(struct DashChan* out, int max) const;
#endif
  void requestSleep() { _sleep_pending = true; }
  void forceFullRefresh() { if (_display) _display->forceFullRefresh(); }
#if UI_EINK_DASHBOARD
  void cleanPanel(int cycles) { _clean_cycles = cycles; _clean_at = millis() + 1500; showAlert("Cleaning screen", 1500); }
  bool openChat();                      // full-screen chat, even without unread messages
  void openBluetooth();
  void openContactQR();
  void pairNewPhone();                  // forget bonded phones, advertise again with the PIN
  void sendBuzz(const uint8_t* key);
  void sendReply(int idx);
  void openReply(const MsgTarget& to, UIScreen* back);    // quick reply picker
  MsgTarget sendTarget() const;         // "Send to" setting: a contact, a channel or nobody
  MsgTarget contactTarget(const uint8_t* key) const;
  MsgTarget channelTarget(int ch) const;   // not valid for hidden or deleted channels
  void askSendTo(UIScreen* back);       // first message: choose who, then write
  bool isOpenChannel(int ch) const;     // anybody can read it: Public and #channels
  void channelsHidden();                // drops what hidden channels left in the feed
  int sosTargets(char* out, int n) const;   // who an SOS goes to; returns how many recipients
  bool sendText(const MsgTarget& to, const char* text);
  void openContacts();
  void openShare(const MsgTarget& to, UIScreen* back);    // location share picker
  bool isSharingWith(const uint8_t* key) const { return _share_end != 0 && memcmp(_share_to.key, key, 6) == 0; }
  void pickerDone(uint8_t kind, int idx);
  void openSos();
  void cancelSos();
  void askStopSos();
  uint8_t sosState() const { return _sos; }
  int sosSecs() const;                  // countdown: seconds left; active: seconds to the next repeat
  int sosSent() const { return _sos_sent; }
  bool getPosition(int32_t& lat, int32_t& lon, uint32_t max_age) const;   // 1e-6 degrees
  void saveSpot();
  void clearSpot();
  int localMinutes(uint32_t* day = NULL) const;           // minutes since local midnight, -1 = clock not set
  bool inQuietHours() const;
  int battHoursLeft() const;            // -1 = not known yet
  uint8_t bleState() const { return !isBluetoothEnabled() ? 0 : (hasConnection() ? 2 : 1); }
  uint32_t getBLEPinValue() const { return _ble_pin; }
  const char* getVersion() const { return _version; }
  const char* getModelName() const;   // board name without the vendor, e.g. "T-Echo Plus"
  int getFeed(const FeedItem** out, int max, int start = 0) const;
  int getFeedCount() const;
#endif
  NodePrefs* getPrefs() const { return _node_prefs; }
  UIScreen* msgScreen() const { return msg_preview; }
  void showAlert(const char* text, int duration_millis);
  int  getMsgCount() const { return _msgcount; }
  bool hasDisplay() const { return _display != NULL; }
  bool isButtonPressed() const;
#if UI_HAS_JOYSTICK
  bool isLocked() const { return _locked; }
#endif

  BaseChatMesh* getMesh() const { return the_mesh; }
  uint32_t getBLEPin() const  { return _ble_pin; }

  bool isBuzzerQuiet() { 
#ifdef PIN_BUZZER
    return buzzer.isQuiet();
#else
    return true;
#endif
  }

  void toggleBuzzer();
  void commitPrefs();              // saves shortly after the last change
  void flushPrefs();
#if UI_EINK_DASHBOARD
  // backlight mode, stored in ui_backlight_delay: >0 timed (seconds), 0 hold, -1 always on, < -1 always off
  int lightMode() const;           // DASH_LIGHT_TIMED / HOLD / ON / OFF
  int lightSecs() const { return _bl_secs; }
  int lightBadge() const;          // what the status bar shows now
  void cycleLightMode(bool quiet = false);   // quiet: no alert, no save (settings edit commits once)
  bool navSwapped() const;
  void toggleNavSwap();
  int heardSecs() const { return _last_rx_ms ? (int)((millis() - _last_rx_ms) / 1000) : -1; }
#endif
  bool getGPSState();
  void toggleGPS();
  void triggerGPS();

  // MeshEventListener
  void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) override;
  void onQueueSizeChanged(int offline_queue_size) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onControlDataRecv(const mesh::Packet* pkt) override;
#if UI_EINK_DASHBOARD
  void onACKRecv(uint32_t ack_crc) override;
#endif

  // from AbstractUITask
  void notify(UIEventType t = UIEventType::none) override;
  void loop() override;

  void shutdown(bool restart = false);
#ifdef UI_EINK_DASHBOARD
  void showSleepScreen();
#endif
};
