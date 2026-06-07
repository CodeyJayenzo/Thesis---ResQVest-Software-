// 🗜️ MINIZ COMPRESSION LIFEVEST VERSION
// New Display Flow: Bootup → Device Info → Registration → Lifevest Mode

#include <Arduino.h>
#include <TinyGPS++.h>
#include <Wire.h>
#include <ArduinoJson.h>
#include <heltec_unofficial.h>
#include <SPI.h>
#include <Preferences.h>   // ✅ NVS: persist last battery voltage across reboots
#include "miniz.h"
#include "soc/rtc_cntl_reg.h"  // ✅ Brownout detector disable

extern SX1262 radio;

// ✅ Dedicated I2C bus for magnetometer (bus 1) — keeps display (bus 0) clean
TwoWire MagWire = TwoWire(1);

// --- COLOR / DEBUG MACROS ---
#define COLOR_RESET   "\033[0m"
#define COLOR_RED     "\033[31m"
#define COLOR_GREEN   "\033[32m"
#define COLOR_YELLOW  "\033[33m"
#define COLOR_BLUE    "\033[34m"
#define COLOR_MAGENTA "\033[35m"
#define COLOR_CYAN    "\033[36m"
#define COLOR_WHITE   "\033[37m"
#define COLOR_GRAY    "\033[90m"

#define DEBUG true
#define debugPrintln(x) if(DEBUG) Serial.println(x)

// -------- Configuration --------
static const char* DEVICE_ID = "Lifevest01";
static const char* DEVICE_KEY = "Passcode123";
static const uint8_t DEVICE_ID_NUM = 1;

// ✅ LoRa Configuration
static const float  LORA_FREQUENCY         = 915.0f;
static const float  LORA_BANDWIDTH         = 125.0f;  // 125 kHz — good sensitivity
static const int    LORA_SPREADING_FACTOR  = 7;        // SF8: ~4x faster than SF10, still 3-4km at 21dBm
static const int    LORA_POWER             = 21;       // Max TX power for SX1262 (21 dBm)
static const int    LORA_CODING_RATE       = 5;        // CR5 — good balance of speed & redundancy
static const uint16_t LORA_PREAMBLE_LENGTH = 8;        // Must match receiver
static const uint8_t  LORA_SYNC_WORD       = 0x14;

static const size_t MAX_PACKET_SIZE = 255;
static const uint32_t TELEMETRY_CHECK_INTERVAL_MS = 1000;  // Check every 1s, but only send on change
static const uint32_t HEARTBEAT_INTERVAL_MS = 3000;   // ⚡ 3s heartbeat — smooth map updates & fast online detection
static const uint32_t DISPLAY_REFRESH_MS = 500;
static const uint32_t MAG_READ_INTERVAL_MS = 100;

// GPS (UART2)
static const int GPS_RX_PIN = 6;
static const int GPS_TX_PIN = 7;
static const int GPS_BAUD      = 9600;    // Initial baud (PMTK uses this)
static const int GPS_BAUD_FAST = 115200;  // ⚡ Switch to this after PMTK config

// GSM (UART1)
static const int GSM_RX_PIN = 19;
static const int GSM_TX_PIN = 20;
static const int GSM_RESET_PIN = 1;

// Magnetometer I2C
static const int I2C_SDA_PIN = 41;
static const int I2C_SCL_PIN = 42;
#define HMC5883L_ADDR 0x1E

static const int BUZZER_PIN = 2;
static const int BUZZER_FREQ_HZ = 2500;  // ⬆️ Resonant freq for max volume
static const int LIFEVEST_LED = 3;   // ⚠️ Was 21 — conflicts with RST_OLED (OLED reset pin)!
static const int VIBRATOR_PIN = 4;
static const int SOS_BUTTON_PIN = 38;

// ⬆️ Louder buzzer: drives at resonant frequency instead of DC on/off
inline void buzzerBeep(uint32_t ms) {
  tone(BUZZER_PIN, BUZZER_FREQ_HZ, ms);
  delay(ms);
  noTone(BUZZER_PIN);
}

// Non-blocking buzzer — starts tone and returns immediately
inline void buzzerBeepNonBlocking(uint32_t ms) {
  tone(BUZZER_PIN, BUZZER_FREQ_HZ, ms);  // tone() auto-stops after ms
}

// ────────────────────────────────────────────────────────────────────────────
// ✅ NEW BATTERY SYSTEM — Subtracts charging offset for TRUE voltage
// ────────────────────────────────────────────────────────────────────────────
//   Real battery range: 3.53V (0%) → 3.95V (100%)
//   Charging adds ~0.22V to VBAT → subtract it to get true level
//   Result: plug/unplug charger does NOT change the displayed %
// ────────────────────────────────────────────────────────────────────────────
static constexpr float VBAT_CALIBRATION      = 0.07f;  // ADC reads low by ~70mV — add this to match multimeter
static constexpr float VBAT_MIN              = 2.50f;  // True battery voltage at 0%
static constexpr float VBAT_MAX              = 3.95f;  // True battery voltage at 100%
static constexpr float CHARGING_VBAT_OFFSET  = 0.22f;  // Charger inflates VBAT by this much
static constexpr float CHARGING_DETECT_VBAT  = 3.93f;  // Raw VBAT above this = charger present
static constexpr float UNPLUG_DETECT_VBAT    = 3.88f;  // Raw VBAT must drop below this to confirm unplug
static constexpr int   BATTERY_UPDATE_INTERVAL_MS = 2000;
static constexpr float LOW_BATTERY_PCT       = 15.0f;

static constexpr float VOLTAGE_EMA_ALPHA = 0.10f;  // EMA on corrected voltage
static constexpr float DISPLAY_EMA_ALPHA = 0.12f;  // EMA on displayed %

float    rawVBAT              = 0.0f;  // Unmodified reading from heltec_vbat()
float    correctedVoltage     = 0.0f;  // After subtracting charging offset
float    filteredVoltage      = 0.0f;  // EMA-smoothed corrected voltage
float    lastFilteredVoltage  = 0.0f;
float    rawPercent           = 0.0f;  // Direct map from corrected voltage
float    displayedPercent     = 0.0f;  // Smoothed % shown on screen (float)
int      displayedBatteryPercent = 0;  // Integer alias used by display/telemetry
bool     isCharging           = false;
bool     wasCharging          = false;
uint32_t lastBatteryUpdateMs  = 0;

// ✅ NVS: persist last displayed % across reboots
Preferences batteryPrefs;
static uint32_t lastVoltageSaveMs = 0;
static const uint32_t VOLTAGE_SAVE_INTERVAL_MS = 30000;  // save every 30 s

// ═══════════════════════════════════════════════════
// 🔐 REGISTRATION STATE (Persisted in NVS)
// States: "system_check" → "unregistered" → "registered"
// ═══════════════════════════════════════════════════
Preferences regPrefs;
String registrationState = "system_check";
bool deviceRegistered = false;
bool receiverDeregistered = false;  // ✅ Flag: receiver was deregistered (show on display)
static const uint32_t REG_CHECK_INTERVAL_MS = 15000;  // LoRa registration poll every 15s
static uint32_t lastRegCheckMs = 0;

static const int VOLTAGE_HISTORY_SIZE = 10;
float voltageHistory[VOLTAGE_HISTORY_SIZE];
int voltageHistoryIndex = 0;

// ☀ Charging Trend Detection
// Tracks raw voltage over a 60s window to detect steady rise (charging)
// or steady fall (not charging)
enum SolarChargeState { SOLAR_UNKNOWN, SOLAR_CHARGING, SOLAR_NOT_CHARGING, SOLAR_STABLE };
SolarChargeState solarChargeState = SOLAR_UNKNOWN;
static const int SOLAR_TREND_WINDOW = 30;  // 30 samples × 2s = 60s analysis window
static float solarVoltageBuffer[SOLAR_TREND_WINDOW];
static int solarBufIndex = 0;
static int solarBufCount = 0;
static const float SOLAR_TREND_THRESHOLD = 0.008f;  // 8mV delta over window = significant trend
static SolarChargeState lastLoggedSolarState = SOLAR_UNKNOWN;

// -------- NEW DISPLAY STATE SYSTEM --------
enum DisplayState {
  STATE_DEVICE_INFO,     // Show Device ID & Key
  STATE_SYSTEM_STATUS,   // Show all system status
  STATE_GPS_INFO,        // GPS detailed info
  STATE_REGISTRATION,    // 🔐 Waiting for admin registration
  STATE_LIFEVEST_MODE    // Main operational mode
};

DisplayState currentState = STATE_DEVICE_INFO;
bool inLifevestMode = false;  // ✅ Track if in operational mode
uint32_t lastDisplayUpdate = 0;

// -------- State Variables --------
TinyGPSPlus gps;
bool   gpsValid = false;
double gpsLat = 0.0, gpsLng = 0.0;
String gpsFixStatus = "No Fix";
uint32_t lastGpsUpdateMs = 0;

// ✅ GPS Data Reception Monitoring
uint32_t gpsCharsReceived = 0;
uint32_t lastGpsCharsCount = 0;
uint32_t lastGpsCharCheckMs = 0;
bool gpsModuleResponding = false;

String gsmStatus = "init";
String gsmNumber = "Unavailable";
String gsmSignal = "No Signal";
int    gsmCSQ    = -1;
uint32_t lastGsmMs = 0;
uint8_t gsmStep = 0;
String gsmLine;

// SIM Status Tracking
String simStatus = "UNKNOWN";
int networkRegistration = -1;
bool simReady = false;
String smscNumber = "";  // SMS Service Center - if empty, cannot send SMS
bool smsCapable = false;  // TRUE only if SMSC is configured

int16_t magX = 0, magY = 0, magZ = 0;
bool magDataValid = false;
uint32_t lastMagReadMs = 0;

uint32_t nextTelemetryMs = 0;
String lastError = "None";
bool loraInitialized = false;

bool emergencyModeActive = false;
uint32_t emergencyStartTime = 0;
uint32_t emergencySendCount = 0;
bool sosAlertSent = false;
uint32_t lastSOSBroadcastMs = 0;
static const uint32_t SOS_BROADCAST_INTERVAL = 7000;  // 7s between SOS TX — leaves longer RX window for reset commands
String receiverPhoneCache = "";

// ✅ Deferred telemetry flag — avoids stack overflow when called from loraTask()
bool pendingSendTelemetry = false;

// ✅ GEOFENCE BREACH TRACKING
bool geofenceBreached = false;
bool lastGeofenceState = false;  // Track previous state to detect changes
uint32_t geofenceBreachStartTime = 0;
static const uint32_t GEOFENCE_CHECK_INTERVAL = 5000;  // Check every 5 seconds
uint32_t lastGeofenceCheckMs = 0;

// ✅ GPS SATELLITE TRACKING
struct GPSSatelliteInfo {
  int prn;
  int snr;
  bool tracked;
};

#define MAX_GPS_SATELLITES 16
GPSSatelliteInfo gpsSatellites[MAX_GPS_SATELLITES];
int gpsSatelliteCount = 0;
int gpsAverageSNR = 0;
int gpsFixQuality = 0;  // 0=No Fix, 1=GPS, 2=DGPS

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ PACKET OPTIMIZATION: CHANGE DETECTION SYSTEM
// ═══════════════════════════════════════════════════════════════════════════
// Only transmit when data actually changes. Prevents packet waste.
struct DataSnapshot {
  double lat;
  double lng;
  int battery;
  int csq;
  String simStatus;
  bool emergency;
  bool geofence;
  int satelliteCount;
  bool gpsValid;
  uint32_t lastHeartbeat;
};

DataSnapshot lastSent = {0, 0, 0, -1, "UNKNOWN", false, false, 0, false, 0};
uint32_t packetsSentCount = 0;
uint32_t packetsSkippedCount = 0;
uint32_t lastPacketMs = 0;

// ✅ SMS flags (test removed — load check not needed)
bool smsServiceAvailable = false;  // Passive check via AT+CPMS?

bool hasDataChanged() {
  // Distance threshold: ~3 meters (~0.00003 degrees) — smoother map tracking
  const double  DISTANCE_THRESHOLD = 0.00003;
  bool changed = false;
  
  // GPS changed significantly?
  if (gpsValid && (abs(gpsLat - lastSent.lat) > DISTANCE_THRESHOLD ||
                   abs(gpsLng - lastSent.lng) > DISTANCE_THRESHOLD)) {
    changed = true;
  }
  
  // GPS fix status changed?
  if (gpsValid != lastSent.gpsValid) {
    changed = true;
  }
  
  // Battery changed by 3% or more?
  if (abs(displayedBatteryPercent - lastSent.battery) >= 3) {
    changed = true;
  }
  
  // GSM signal changed significantly?
  if (abs(gsmCSQ - lastSent.csq) >= 3) {
    changed = true;
  }
  
  // SIM status changed?
  if (simStatus != lastSent.simStatus) {
    changed = true;
  }
  
  // Emergency mode toggled?
  if (emergencyModeActive != lastSent.emergency) {
    changed = true;
  }
  
  // Geofence breach toggled?
  if (geofenceBreached != lastSent.geofence) {
    changed = true;
  }
  
  // Satellite count changed?
  if (gpsSatelliteCount != lastSent.satelliteCount) {
    changed = true;
  }
  
  // Heartbeat timeout (force send every 30s)?
  if (millis() - lastSent.lastHeartbeat >= HEARTBEAT_INTERVAL_MS) {
    changed = true;
  }
  
  return changed;
}

void updateDataSnapshot() {
  lastSent.lat = gpsLat;
  lastSent.lng = gpsLng;
  lastSent.battery = displayedBatteryPercent;
  lastSent.csq = gsmCSQ;
  lastSent.simStatus = simStatus;
  lastSent.emergency = emergencyModeActive;
  lastSent.geofence = geofenceBreached;
  lastSent.satelliteCount = gpsSatelliteCount;
  lastSent.gpsValid = gpsValid;
  lastSent.lastHeartbeat = millis();
}

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ HEALTH MONITORING SYSTEM
// ═══════════════════════════════════════════════════════════════════════════
struct SystemHealth {
  bool gpsActive;
  bool gsmRegistered;
  bool loraConnected;
  bool batteryValid;
  int satelliteCount;
};

SystemHealth health = {false, false, false, false, 0};

void updateSystemHealth() {
  health.gpsActive = (gpsValid && millis() - lastGpsUpdateMs < 5000);
  health.gsmRegistered = (networkRegistration == 1 || networkRegistration == 5);
  health.loraConnected = loraInitialized;
  health.batteryValid = (filteredVoltage > 2.5f && filteredVoltage < 5.0f);
  health.satelliteCount = gpsSatelliteCount;
}

String getHealthStatus() {
  String status = "";
  status += health.gpsActive ? "GPS:OK " : "GPS:-- ";
  status += health.satelliteCount > 0 ? String(health.satelliteCount) + "sat " : "0sat ";
  status += health.gsmRegistered ? "GSM:REG " : "GSM:--- ";
  status += health.loraConnected ? "LoRa:OK " : "LoRa:-- ";
  status += health.batteryValid ? "Bat:OK" : "Bat:--";
  return status;
}

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ BUTTON STATE MACHINE (NON-BLOCKING DEBOUNCE)
// ═══════════════════════════════════════════════════════════════════════════
enum ButtonState {
  BTN_IDLE,
  BTN_PRESSED,
  BTN_HELD,
  BTN_RELEASED
};

ButtonState btnState = BTN_IDLE;
uint32_t btnPressStartMs = 0;
uint32_t btnLastPressMs = 0;
uint8_t btnPressCount = 0;
const uint32_t BTN_DEBOUNCE_MS = 50;
const uint32_t BTN_LONG_PRESS_MS = 1500;  // ✅ Reduced from 2000ms
const uint32_t BTN_TRIPLE_WINDOW_MS = 600;
bool btnLongPressHandled = false;

// ✅ GPS Health Monitoring
bool gpsHealthy = false;
uint32_t lastGpsDataReceivedMs = 0;
const uint32_t GPS_TIMEOUT_MS = 5000;
const uint32_t GPS_FAILURE_TIMEOUT_MS = 10000;
bool showGpsError = false;

// ✅ NON-BLOCKING GSM STATE MACHINE (same as REC)
enum GSMState {
  GSM_IDLE,
  GSM_WAIT_CNUM,
  GSM_WAIT_CSQ,
  GSM_WAIT_CREG,
  GSM_WAIT_CPIN,
  GSM_WAIT_CSCA,
  GSM_WAIT_CPMS   // SMS storage check
};

GSMState gsmState = GSM_IDLE;
uint32_t gsmStateStartMs = 0;
const uint32_t GSM_RESPONSE_TIMEOUT = 2000;
uint32_t lastGsmCycleMs = 0;
const uint32_t GSM_CYCLE_INTERVAL = 30000;  // ⚡ Was 10s — full GSM poll every 30s
uint32_t lastGsmDebugMs = 0;

volatile bool loraRxFlag = false;
uint32_t packetsSent = 0;
String lastLoraStatus = "Idle";

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ COMMUNICATION MODE STATE MACHINE — LoRa Primary / GSM Fallback
// ═══════════════════════════════════════════════════════════════════════════
enum CommMode {
  COMM_LORA_PRIMARY,   // Normal: LoRa is active primary link
  COMM_GSM_FALLBACK    // LoRa failed: GSM sending emergency data
};

// ── Configurable failover parameters ──────────────────────────────────────
static const uint8_t  LORA_FAIL_THRESHOLD     = 3;      // Consec TX fails → switch to GSM
static const uint8_t  LORA_RECOVER_THRESHOLD  = 2;      // Consec TX successes → recover to LoRa
static const uint32_t LORA_SILENCE_TIMEOUT_MS = 45000;  // 45 s no TX → consider dead
static const uint32_t GSM_FALLBACK_INTERVAL_MS = 30000; // ⚡ 30s emergency redundancy (was 60s)
static const uint32_t COMM_HYSTERESIS_MS       = 15000; // Min time in mode before allowed to switch

CommMode commMode           = COMM_LORA_PRIMARY;
uint8_t  loraConsecFails    = 0;   // Consecutive LoRa TX failures
uint8_t  loraConsecSuccess  = 0;   // Consecutive LoRa TX successes (recovery)
uint32_t lastLoraSuccessMs  = 0;   // Last successful LoRa TX
uint32_t lastGsmFallbackMs  = 0;   // Last GSM fallback send
uint32_t commModeEnteredMs  = 0;   // When current comm mode was entered

// Snapshot used to detect meaningful state changes for GSM throttling
struct GsmSnapshot { bool emergency; bool geofence; double lat; double lng; };
GsmSnapshot lastGsmSent = {false, false, 0.0, 0.0};

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ TDMA SCHEDULED TRANSMISSION SLOTS — Collision Avoidance
// ═══════════════════════════════════════════════════════════════════════════
// Each lifevest gets a dedicated time window based on DEVICE_ID_NUM.
// LV01=0-10s, LV02=10-20s, LV03=20-30s. Emergency bypasses TDMA.
static const uint32_t TDMA_SLOT_DURATION_MS = 10000;  // 10 seconds per slot
static const uint8_t  TDMA_TOTAL_SLOTS      = 3;      // Support up to 3 lifevests
static const uint32_t TDMA_CYCLE_MS = TDMA_SLOT_DURATION_MS * TDMA_TOTAL_SLOTS;  // 30s full cycle
static const uint32_t TDMA_GUARD_MS = 500;  // 500ms guard time at slot boundaries

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ ACK PROTOCOL — Reliable Delivery Detection
// ═══════════════════════════════════════════════════════════════════════════
// After TX, lifevest waits for small ACK from receiver.
// No ACK = count as failed. Multiple failures → GSM failover.
static const uint32_t ACK_TIMEOUT_MS = 2000;      // Wait 2s for ACK after TX
static uint8_t  ackConsecFails     = 0;            // Consecutive ACK misses
static const uint8_t ACK_FAIL_THRESHOLD = 3;       // 3 missed ACKs → signal degradation
int16_t lastReceivedRSSI = 0;                      // RSSI from last received ACK
float   lastReceivedSNR  = 0.0f;                   // SNR from last received ACK

// ═══════════════════════════════════════════════════════════════════════════
// 📊 RSSI THRESHOLD STRATEGY — Signal Quality Classification
// ═══════════════════════════════════════════════════════════════════════════
enum RSSILevel { RSSI_STRONG, RSSI_MEDIUM, RSSI_WEAK, RSSI_CRITICAL, RSSI_NONE };
static const int16_t RSSI_STRONG_THRESHOLD   = -70;   // Excellent signal
static const int16_t RSSI_MEDIUM_THRESHOLD   = -100;  // Good signal
static const int16_t RSSI_WEAK_THRESHOLD     = -120;  // Marginal signal
// Below -120 = CRITICAL: failover candidate
RSSILevel currentRSSILevel = RSSI_NONE;

// 🗜️ COMPRESSION STATISTICS
uint32_t lastOriginalSize = 0;
uint32_t lastCompressedSize = 0;

// -------- Forward Declarations --------
void gpsTask();
void handleGSM(uint32_t now);
bool readMagnetometer();
bool initMagnetometer();
void loraInit();
void loraTask();
void updateDisplay();
void handleCommand(String cmd);
void triggerPin(int pin, uint32_t durationMs);
String getBatteryStatus();
String getSolarStateStr();
void updateBatteryState();
void IRAM_ATTR onDio1();
void processButton();
void sendTelemetryCompressed();
void sendSOSAlert();
void sendGeofenceBreach();
void runSystemCheck();
size_t minizCompress(const uint8_t* input, size_t inputLen, uint8_t* output, size_t maxOutputLen);
size_t minizDecompress(const uint8_t* input, size_t inputLen, uint8_t* output, size_t maxOutputLen);
void handleButton();
void drawBattery();
void addVoltageToHistory(float voltage);
void drawSimplifiedScreen();
void sendGSMCommand(String cmd);
bool sendSMS(String phoneNumber, String message);

// ✅ PART 3: New function declarations
void checkGPSHealth();
void parseGPGSV(String sentence);
void parseGPGGA(String sentence);
void drawGPSErrorNotification();
void saveRegistrationState();
void clearRegistration();
bool hasDataChanged();
void updateDataSnapshot();
void updateSystemHealth();
String getHealthStatus();
void enterSleepMode();
// ── Comm-mode helpers ──────────────────────────────────────────────────────
void   recordLoraResult(bool success);
void   sendGsmFallbackPacket();
String getCommModeStr();
// ── TDMA + ACK + RSSI helpers ─────────────────────────────────────────────
bool       isMyTDMASlot();
bool       waitForAck();
RSSILevel  classifyRSSI(int16_t rssi);
String     getRSSILevelStr(RSSILevel level);
bool       shouldFailoverToGSM();

// -------- Utility Functions --------
String getDirection(float x, float y) {
  float heading = atan2(y, x) * 180.0f / PI;
  if (heading < 0) heading += 360;
  if (heading >= 337.5 || heading < 22.5) return "N";
  if (heading >= 22.5 && heading < 67.5) return "NE";
  if (heading >= 67.5 && heading < 112.5) return "E";
  if (heading >= 112.5 && heading < 157.5) return "SE";
  if (heading >= 157.5 && heading < 202.5) return "S";
  if (heading >= 202.5 && heading < 247.5) return "SW";
  if (heading >= 247.5 && heading < 292.5) return "W";
  if (heading >= 292.5 && heading < 337.5) return "NW";
  return "?";
}

String getOrientation(float z) {
  if (z > 500) return "Up";
  else if (z < -500) return "Dn";
  else return "Lvl";
}

// ✅ NEW: Linear map — 3.53V→0%, 3.95V→100%
static float voltageToPercent(float v) {
  if (v <= VBAT_MIN) return 0.0f;
  if (v >= VBAT_MAX) return 100.0f;
  return ((v - VBAT_MIN) / (VBAT_MAX - VBAT_MIN)) * 100.0f;
}

static String csqToDbm(int csq) {
  if (csq < 0 || csq > 31) return "NoSig";
  int dbm = (2 * csq) - 113;
  char buf[16];
  snprintf(buf, sizeof(buf), "%ddBm", dbm);
  return String(buf);
}

// ────────────────────────────────────────────────────────────────────────────
// ✅ NEW BATTERY UPDATE — offset-corrected voltage → percentage
// ────────────────────────────────────────────────────────────────────────────
void addVoltageToHistory(float voltage) {
  voltageHistory[voltageHistoryIndex] = voltage;
  voltageHistoryIndex = (voltageHistoryIndex + 1) % VOLTAGE_HISTORY_SIZE;
}

void updateBatteryState() {
  if (millis() - lastBatteryUpdateMs < (uint32_t)BATTERY_UPDATE_INTERVAL_MS) return;
  lastBatteryUpdateMs = millis();

  rawVBAT = heltec_vbat() + VBAT_CALIBRATION;  // Calibrate ADC to match multimeter

  // Reject garbage
  if (rawVBAT < 2.5f || rawVBAT > 4.5f) return;

  // ── Charging detection (hysteresis on RAW vbat) ──
  if (!isCharging && rawVBAT >= CHARGING_DETECT_VBAT) {
    isCharging = true;
    Serial.printf("[BAT] Charger DETECTED  (raw %.2fV)\n", rawVBAT);
  } else if (isCharging && rawVBAT < UNPLUG_DETECT_VBAT) {
    isCharging = false;
    Serial.printf("[BAT] Charger REMOVED   (raw %.2fV)\n", rawVBAT);
  }

  // ── Subtract charging offset to get TRUE battery voltage ──
  correctedVoltage = rawVBAT;
  if (isCharging) {
    correctedVoltage = rawVBAT - CHARGING_VBAT_OFFSET;
  }

  // ── EMA on corrected voltage ──
  if (lastFilteredVoltage == 0.0f || fabsf(correctedVoltage - lastFilteredVoltage) > 0.4f) {
    filteredVoltage = correctedVoltage;        // Seed on first read or huge jump
  } else {
    filteredVoltage = lastFilteredVoltage * (1.0f - VOLTAGE_EMA_ALPHA)
                    + correctedVoltage    * VOLTAGE_EMA_ALPHA;
  }
  lastFilteredVoltage = filteredVoltage;
  addVoltageToHistory(filteredVoltage);

  // ── Percentage from corrected & filtered voltage ──
  rawPercent = voltageToPercent(filteredVoltage);

  // ── Smooth displayed percentage (prevents small jitter) ──
  if (displayedPercent == 0.0f && rawPercent > 0.0f) {
    displayedPercent = rawPercent;              // First valid → seed
  } else {
    displayedPercent += (rawPercent - displayedPercent) * DISPLAY_EMA_ALPHA;
  }

  // Clamp
  if (displayedPercent < 0.0f)   displayedPercent = 0.0f;
  if (displayedPercent > 100.0f) displayedPercent = 100.0f;

  // ── Update integer alias used by display/telemetry ──
  displayedBatteryPercent = (int)(displayedPercent + 0.5f);

  // ── NVS save every 30 s ──
  if (millis() - lastVoltageSaveMs >= VOLTAGE_SAVE_INTERVAL_MS) {
    lastVoltageSaveMs = millis();
    if (batteryPrefs.begin("bat", false)) {
      batteryPrefs.putFloat("pct", displayedPercent);
      batteryPrefs.putFloat("v",   filteredVoltage);
      batteryPrefs.end();
    }
  }
}

String getSolarStateStr() {
  switch (solarChargeState) {
    case SOLAR_CHARGING:     return "CHG";
    case SOLAR_NOT_CHARGING: return "OFF";
    case SOLAR_STABLE:       return "OK";
    default:                 return "--";
  }
}

String getBatteryStatus() {
  if (isCharging) return "Chrg";
  else if (solarChargeState == SOLAR_CHARGING) return "Chrg";
  else if (solarChargeState == SOLAR_NOT_CHARGING) return "Disc";
  else if (displayedBatteryPercent >= 100) return "Full";
  else if (displayedBatteryPercent <= 10) return "Low";
  else return "Norm";
}

void drawBattery() {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_RIGHT);
  String batText = String(displayedBatteryPercent) + "%";
  if (isCharging) batText = "^" + batText;
  else if (solarChargeState == SOLAR_CHARGING) batText = "+" + batText;      // Charging
  else if (solarChargeState == SOLAR_NOT_CHARGING) batText = "-" + batText;  // Not charging
  display.drawString(128, 0, batText);
}

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ SIMPLIFIED OLED DISPLAY - SINGLE SCREEN
// ═══════════════════════════════════════════════════════════════════════════
// Shows all critical info on one screen:
// - Battery %
// - GPS satellite count  
// - GSM signal
// - Load status
// - LoRa connection
// - SOS status
// ═══════════════════════════════════════════════════════════════════════════

void drawSimplifiedScreen() {
  display.clear();
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  
  // ═══════════════════════════════════════════════════
  // 🔐 REGISTRATION SCREEN
  // ═══════════════════════════════════════════════════
  if (currentState == STATE_REGISTRATION) {
    display.setFont(ArialMT_Plain_10);
    display.setTextAlignment(TEXT_ALIGN_CENTER);
    
    if (receiverDeregistered) {
      // ✅ Special screen: receiver was deregistered
      display.drawString(64, 0, "! REC Deregistered !");
      display.drawLine(0, 12, 128, 12);
      display.setTextAlignment(TEXT_ALIGN_LEFT);
      display.drawString(0, 16, "ID:  " + String(DEVICE_ID));
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 32, "Receiver removed.");
      display.drawString(64, 44, "Re-register device");
      display.drawString(64, 54, "from dashboard.");
    } else {
      // Normal registration / setup screen
      display.drawString(64, 0, "-- Lifevest Setup --");
      display.drawLine(0, 12, 128, 12);
      display.setTextAlignment(TEXT_ALIGN_LEFT);
      display.drawString(0, 16, "ID:  " + String(DEVICE_ID));
      display.drawString(0, 28, "Key: " + String(DEVICE_KEY));
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 42, "Waiting for admin");
      display.drawString(64, 54, "registration...");
    }
    
    display.display();
    return;
  }
  
  if (emergencyModeActive) {
    // ✅ DEDICATED EMERGENCY SCREEN - no overlap
    display.setFont(ArialMT_Plain_16);
    display.setTextAlignment(TEXT_ALIGN_CENTER);
    display.drawString(64, 0, "! SOS !");
    display.setFont(ArialMT_Plain_10);
    display.setTextAlignment(TEXT_ALIGN_CENTER);
    display.drawString(64, 17, String(DEVICE_ID));
    display.setTextAlignment(TEXT_ALIGN_LEFT);
    display.drawLine(0, 28, 128, 28);
    
    // GPS coords or NO FIX
    display.setTextAlignment(TEXT_ALIGN_LEFT);
    if (gpsValid) {
      display.drawString(0, 30, "Lat:" + String(gpsLat, 4));
      display.drawString(0, 42, "Lng:" + String(gpsLng, 4));
    } else {
      display.drawString(0, 30, "GPS: NO FIX (" + String(gpsSatelliteCount) + "sat)");
      display.drawString(0, 42, "Hold 1.5s to cancel");
    }
    
    // Duration + comm mode
    uint32_t sosSeconds = (millis() - emergencyStartTime) / 1000;
    display.drawString(0, 54, "T+" + String(sosSeconds) + "s  [" + getCommModeStr() + "]");
    
    display.display();
    return;
  }
  
  // ✅ NORMAL SCREEN — Device name centered, battery right
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, String(DEVICE_ID));
  drawBattery();

  // ✅ Reset text alignment after drawBattery()
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  
  // Separator
  display.drawLine(0, 12, 128, 12);
  
  // ✅ Row 1: GPS Satellite count
  String satLine = "Satellite: ";
  if (gpsValid) {
    satLine += String(gpsSatelliteCount) + " (FIX)";
  } else if (gpsSatelliteCount > 0) {
    satLine += String(gpsSatelliteCount) + " (NO FIX)";
  } else {
    satLine += "None";
  }
  display.drawString(0, 16, satLine);
  
  // ✅ Row 2: GSM Signal strength
  String gsmLine = "GSM: ";
  if (gsmCSQ >= 20) {
    gsmLine += "EXCELLENT (" + String(gsmCSQ) + ")";
  } else if (gsmCSQ >= 15) {
    gsmLine += "GOOD (" + String(gsmCSQ) + ")";
  } else if (gsmCSQ >= 10) {
    gsmLine += "FAIR (" + String(gsmCSQ) + ")";
  } else if (gsmCSQ >= 2) {
    gsmLine += "WEAK (" + String(gsmCSQ) + ")";
  } else {
    gsmLine += "NO SIGNAL";
  }
  display.drawString(0, 28, gsmLine);
  
  // ✅ Row 3: Communication Mode
  String commLine = "Mode: ";
  commLine += (commMode == COMM_GSM_FALLBACK) ? "GSM" : (loraInitialized ? "LoRa" : "!LoRa");
  display.drawString(0, 40, commLine);
  
  // ✅ Row 4: Status (Normal / SOS / Geofence Alert)
  String statusLine = "Status: ";
  if (emergencyModeActive) {
    statusLine += "SOS ACTIVE";
  } else if (geofenceBreached) {
    statusLine += "GEOFENCE ALERT";
  } else {
    statusLine += "Normal";
  }
  display.drawString(0, 52, statusLine);
  //display.flipScreenVertically();
  display.display();
}

void updateDisplay() {
  drawSimplifiedScreen();  // ✅ Single screen for all modes
}

// -------- Button Handling --------
void handleButton() {
  if (button.isSingleClick()) {
    // Ignore in lifevest mode
    if (inLifevestMode) return;
    
    // Navigate between setting screens
    switch (currentState) {
      case STATE_DEVICE_INFO:
        currentState = STATE_SYSTEM_STATUS;
        break;
      case STATE_SYSTEM_STATUS:
        currentState = STATE_GPS_INFO;
        break;
      case STATE_GPS_INFO:
        currentState = STATE_DEVICE_INFO;
        break;
    }
    
    buzzerBeep(30);
    
    updateDisplay();
  }
}

// ✅ Button state variables (moved outside function for sleep reset)
static uint32_t lastDebounceTime = 0;
static int lastStableState = HIGH;
static int buttonPressCount = 0;
static uint32_t firstPressTime = 0;
static uint32_t lastPressTime = 0;
static bool buttonWasPressed = false;
static uint32_t buttonPressStartTime = 0;
static bool longPressDetected = false;

// ✅ IMPROVED SOS BUTTON WITH MODE TOGGLE (5 PRESSES) AND LONG PRESS SLEEP
// ═══════════════════════════════════════════════════════════════════════════
// ⚡ NON-BLOCKING BUTTON STATE MACHINE
// ═══════════════════════════════════════════════════════════════════════════
// Replaces blocking checkSOSButton() with proper debounce and timing
//
// Actions:
// - Long Press (2s) → Toggle SOS On/Off
// - Triple Press (within 600ms) → Sleep Mode
// - Single Press (in sleep) → Wake Up
// ═══════════════════════════════════════════════════════════════════════════

void processButton() {
  uint32_t now = millis();
  int reading = digitalRead(SOS_BUTTON_PIN);
  
  // ✅ Debounce
  if (reading != digitalRead(SOS_BUTTON_PIN)) {
    return;  // Unstable, skip this iteration
  }
  
  switch(btnState) {
    case BTN_IDLE:
      if (reading == LOW) {  // Button pressed
        btnState = BTN_PRESSED;
        btnPressStartMs = now;
        btnPressCount++;
        btnLastPressMs = now;
        btnLongPressHandled = false;
        
        // Instant feedback beep
        buzzerBeep(15);
        
        // Reset multi-press timer on first press
        if (btnPressCount == 1) {
          btnLastPressMs = now;
        }
      }
      
      // Multi-press timeout (reset counter after 600ms)
      if (btnPressCount > 0 && (now - btnLastPressMs) > BTN_TRIPLE_WINDOW_MS) {
        if (btnPressCount >= 3) {
          // ✅ TRIPLE PRESS → SLEEP MODE
          Serial.println(COLOR_MAGENTA "💤 Triple press detected - entering sleep mode" COLOR_RESET);
          enterSleepMode();
        }
        btnPressCount = 0;
      }
      break;
      
    case BTN_PRESSED: {
      static uint8_t holdBeepCount = 0;  // tracks hold-beeps; reset on every release/activation
      if (reading == HIGH) {  // Button released
        btnState = BTN_IDLE;
        holdBeepCount = 0;  // reset for next press
        uint32_t pressDuration = now - btnPressStartMs;
        
        // Short press (< 500ms) - count for multi-press detection
        if (pressDuration < 500 && !btnLongPressHandled) {
          btnLastPressMs = now;
        }
        
      } else if (reading == LOW) {  // Still pressed
        uint32_t pressDuration = now - btnPressStartMs;
        
        // ✅ PROGRESSIVE BEEPS: one beep every 500ms of hold time
        // Uses a counter so NO narrow window — never missed regardless of loop speed
        uint8_t expectedBeeps = (uint8_t)(pressDuration / 500);  // 1 at 500ms, 2 at 1000ms, 3 at 1500ms…
        if (expectedBeeps > holdBeepCount && expectedBeeps < 4) {  // cap at 3 beeps (1500ms = activation)
          holdBeepCount = expectedBeeps;
          buzzerBeep(50);
        }
        
        // ✅ LONG PRESS (1.5s) → TOGGLE SOS
        if (pressDuration >= BTN_LONG_PRESS_MS && !btnLongPressHandled) {
          btnLongPressHandled = true;
          btnState = BTN_HELD;
          btnPressCount = 0;   // Reset counter
          holdBeepCount = 0;   // Reset beep tracker
          
          // Toggle SOS
          if (!emergencyModeActive) {
            // Activate SOS
            emergencyModeActive = true;
            emergencyStartTime = now;
            sosAlertSent = false;
            lastSOSBroadcastMs = 0;
            
            Serial.println(COLOR_RED "\n🚨 SOS ACTIVATED (long press)!" COLOR_RESET);
            
            // ✅ Activation: 3 rapid beeps
            for (int i = 0; i < 3; i++) {
              buzzerBeep(80);
              delay(60);
            }
            digitalWrite(LIFEVEST_LED, HIGH);

            // ✅ Immediately switch display to emergency screen — don't wait for next timer tick
            updateDisplay();
            lastDisplayUpdate = millis();

            // sendSOSAlert() will be called in main loop on next cycle
            
          } else {
            // Deactivate SOS
            emergencyModeActive = false;
            sosAlertSent = false;
            
            Serial.println(COLOR_GREEN "\n✅ SOS DEACTIVATED (long press)" COLOR_RESET);
            
            // ✅ Deactivation: 3 rapid beeps
            for (int i = 0; i < 3; i++) {
              buzzerBeep(80);
              delay(60);
            }
            
            digitalWrite(LIFEVEST_LED, LOW);

            // ✅ Update display immediately — don't let sendTelemetryCompressed() delay the screen
            updateDisplay();
            lastDisplayUpdate = millis();

            sendTelemetryCompressed();
          }
        }
      }
      }
      break;
      
    case BTN_HELD:
      if (reading == HIGH) {  // Released after long press
        btnState = BTN_IDLE;
      }
      break;
      
    case BTN_RELEASED:
      btnState = BTN_IDLE;
      break;
  }
}

// ✅ Sleep Mode (Simplified)
void enterSleepMode() {
  Serial.println(COLOR_MAGENTA "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_MAGENTA "║  💤 ENTERING SLEEP MODE...             ║" COLOR_RESET);
  Serial.println(COLOR_MAGENTA "╚════════════════════════════════════════╝" COLOR_RESET);
  
  // Beep confirmation
  for (int i = 0; i < 3; i++) {
    buzzerBeep(80);
    delay(120);
  }
  
  // Clear display
  display.clear();
  display.setFont(ArialMT_Plain_16);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 24, "SLEEP MODE");
  display.display();
  delay(1000);
  
  // Turn off peripherals
  display.displayOff();
  digitalWrite(LIFEVEST_LED, LOW);
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(VIBRATOR_PIN, LOW);
  radio.sleep();
  
  Serial.println(COLOR_GRAY "💤 Sleeping... Press button to wake" COLOR_RESET);
  Serial.flush();
  
  // Sleep loop with button check
  bool wokenUp = false;
  while (!wokenUp) {
    delay(100);
    if (digitalRead(SOS_BUTTON_PIN) == LOW) {
      delay(50);  // Debounce
      while (digitalRead(SOS_BUTTON_PIN) == LOW) delay(10);
      wokenUp = true;
    }
  }
  
  // Wake up
  Serial.println(COLOR_GREEN "✅ WAKING UP!" COLOR_RESET);
  buzzerBeep(200);
  
  display.displayOn();
  radio.standby();
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  
  // Reset button state
  btnState = BTN_IDLE;
  btnPressCount = 0;
}

// -------- GSM SMS Functions --------
void sendGSMCommand(String cmd) {
  Serial1.println(cmd);
  delay(500);
}

bool sendSMS(String phoneNumber, String message) {
  Serial.println(COLOR_CYAN "📱 [SMS] Attempting to send to: " + phoneNumber + COLOR_RESET);
  
  // Check if network is registered
  if (networkRegistration != 1 && networkRegistration != 5) {
    Serial.printf(COLOR_RED "❌ [SMS] Network not registered (Reg:%d) - cannot send SMS\n" COLOR_RESET, networkRegistration);
    return false;
  }
  
  // Check if SIM is ready
  if (simStatus != "OK") {
    Serial.printf(COLOR_RED "❌ [SMS] SIM not ready (Status:%s) - cannot send SMS\n" COLOR_RESET, simStatus.c_str());
    return false;
  }
  
  // Check if SMSC is configured
  if (smscNumber.length() == 0) {
    Serial.println(COLOR_RED "❌ [SMS] SMSC not configured - SIM has no load?" COLOR_RESET);
    return false;
  }
  
  Serial.println(COLOR_CYAN "📱 [SMS] Prerequisites OK - sending..." COLOR_RESET);
  
  // Clear serial buffer
  while (Serial1.available()) Serial1.read();
  
  // Set SMS text mode
  Serial1.println("AT+CMGF=1");
  delay(500);
  
  // Set recipient
  Serial1.print("AT+CMGS=\"");
  Serial1.print(phoneNumber);
  Serial1.println("\"");
  delay(500);
  
  // Wait for '>' prompt — pump processButton so buttons stay live
  uint32_t startTime = millis();
  bool gotPrompt = false;
  while (millis() - startTime < 3000) {
    processButton();
    if (Serial1.available()) {
      char c = Serial1.read();
      Serial.print(c);  // Echo response
      if (c == '>') {
        gotPrompt = true;
        break;
      }
    }
  }
  
  if (!gotPrompt) {
    Serial.println(COLOR_RED "\n❌ [SMS] No '>' prompt from GSM - SMS failed" COLOR_RESET);
    return false;
  }
  
  Serial.println(COLOR_CYAN "\n📱 [SMS] Got prompt, sending message..." COLOR_RESET);
  
  // Send message
  Serial1.print(message);
  delay(200);
  Serial1.write(26);  // Ctrl+Z to send
  
  // Wait for response — pump processButton so buttons stay live
  startTime = millis();
  String response = "";
  bool success = false;
  bool gotError = false;
  
  while (millis() - startTime < 15000) {
    processButton();
    if (Serial1.available()) {
      char c = Serial1.read();
      Serial.print(c);  // Echo response
      response += c;
      
      if (response.indexOf("+CMGS:") >= 0) {
        success = true;
        break;
      }
      if (response.indexOf("ERROR") >= 0 || response.indexOf("+CMS ERROR:") >= 0) {
        gotError = true;
        break;
      }
    }
  }
  
  Serial.println();  // New line after response
  
  if (success) {
    Serial.println(COLOR_GREEN "✅ [SMS] Message sent successfully!" COLOR_RESET);
    return true;
  } else {
    if (gotError) {
      Serial.println(COLOR_RED "❌ [SMS] GSM returned ERROR - SIM likely has no load/credit!" COLOR_RESET);
      Serial.println(COLOR_YELLOW "💡 Add load to your SIM to enable SMS" COLOR_RESET);
    } else {
      Serial.println(COLOR_RED "❌ [SMS] Timeout waiting for +CMGS response (15s)" COLOR_RESET);
      Serial.println(COLOR_YELLOW "⚠️ Response received: " + response + COLOR_RESET);
    }
    return false;
  }
}

// -------- Magnetometer --------
bool initMagnetometer() {
  Serial.println(COLOR_CYAN "🧭 [Mag] Initializing HMC5883L..." COLOR_RESET);
  MagWire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
  delay(100);
  MagWire.beginTransmission(HMC5883L_ADDR);
  MagWire.write(0x00);
  MagWire.write(0x78);
  if (MagWire.endTransmission() != 0) {
    Serial.println(COLOR_RED "❌ [Mag] FAIL - No response" COLOR_RESET);
    return false;
  }
  delay(10);
  MagWire.beginTransmission(HMC5883L_ADDR);
  MagWire.write(0x01);
  MagWire.write(0x20);
  MagWire.endTransmission();
  delay(10);
  MagWire.beginTransmission(HMC5883L_ADDR);
  MagWire.write(0x02);
  MagWire.write(0x00);
  MagWire.endTransmission();
  delay(10);
  Serial.println(COLOR_GREEN "✅ [Mag] HMC5883L initialized" COLOR_RESET);
  return true;
}

bool readMagnetometer() {
  MagWire.beginTransmission(HMC5883L_ADDR);
  MagWire.write(0x03);
  if (MagWire.endTransmission() != 0) {
    magDataValid = false;
    return false;
  }
  MagWire.requestFrom(HMC5883L_ADDR, 6);
  if (MagWire.available() >= 6) {
    int16_t x = (MagWire.read() << 8) | MagWire.read();
    int16_t z = (MagWire.read() << 8) | MagWire.read();
    int16_t y = (MagWire.read() << 8) | MagWire.read();
    magX = x;
    magY = y;
    magZ = z;
    magDataValid = true;
    return true;
  }
  magDataValid = false;
  return false;
}

// -------- LoRa --------
void IRAM_ATTR onDio1() {
  loraRxFlag = true;
}

void loraInit() {
  Serial.println(COLOR_CYAN "📡 [LoRa] Initializing..." COLOR_RESET);
  int state = radio.begin();
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf(COLOR_RED "❌ [LoRa] Init failed: %d\n" COLOR_RESET, state);
    lastError = "LoRaFail";
    loraInitialized = false;
    return;
  }
  radio.setFrequency(LORA_FREQUENCY);
  radio.setBandwidth(LORA_BANDWIDTH);
  radio.setSpreadingFactor(LORA_SPREADING_FACTOR);
  radio.setOutputPower(LORA_POWER);
  radio.setCodingRate(LORA_CODING_RATE);
  radio.setPreambleLength(LORA_PREAMBLE_LENGTH);
  radio.setSyncWord(LORA_SYNC_WORD);
  radio.setCRC(true);
  radio.setDio1Action(onDio1);
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  loraInitialized = true;
  Serial.println(COLOR_GREEN "✅ LoRa initialized" COLOR_RESET);
}

void loraTask() {
  if (loraRxFlag) {
    loraRxFlag = false;
    uint8_t buffer[MAX_PACKET_SIZE];
    memset(buffer, 0, MAX_PACKET_SIZE);  // ✅ Zero buffer before read
    int st = radio.readData(buffer, MAX_PACKET_SIZE);
    if (st == RADIOLIB_ERR_NONE) {
      int len = radio.getPacketLength();
      if (len > 0 && len < MAX_PACKET_SIZE) {
        buffer[len] = '\0';  // ✅ Null-terminate at actual length
        
        // ⚡ Skip non-JSON packets (compressed binary from other lifevests)
        // JSON always starts with '{', binary compressed packets start with device ID byte
        if (buffer[0] != '{') {
          Serial.printf(COLOR_CYAN "📡 [LORA RX] %d bytes: binary/compressed — skipping\n" COLOR_RESET, len);
          radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
          return;
        }
        
        String rx = String((char*)buffer);
        rx.trim();
        
        Serial.printf(COLOR_CYAN "📡 [LORA RX] %d bytes: %s\n" COLOR_RESET, len, rx.c_str());
        
        JsonDocument cmdDoc;
        DeserializationError jsonErr = deserializeJson(cmdDoc, rx);
        if (jsonErr != DeserializationError::Ok) {
          Serial.printf(COLOR_RED "❌ [LORA] JSON parse failed: %s\n" COLOR_RESET, jsonErr.c_str());
          radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
          return;
        }
        if (true) {
          
          // Handle receiver phone update
          if (cmdDoc["type"].as<String>() == "receiver_phone") {
            String newPhone = cmdDoc["phone"].as<String>();
            if (newPhone.length() > 0) {
              receiverPhoneCache = newPhone;
              Serial.println(COLOR_GREEN "📞 [PHONE] Receiver: " + receiverPhoneCache + COLOR_RESET);
            }
          }
          
          // ═══════════════════════════════════════════════════
          // 📡 BROADCAST: RECEIVER_DEREGISTERED — no target check needed
          // When the receiver is deregistered, it broadcasts this to ALL lifevests
          // ═══════════════════════════════════════════════════
          String broadcastCmd = cmdDoc["command"].as<String>();
          if (broadcastCmd == "RECEIVER_DEREGISTERED") {
            String recId = cmdDoc["receiver_id"] | "unknown";
            Serial.println(COLOR_RED "\n╔════════════════════════════════════════╗" COLOR_RESET);
            Serial.println(COLOR_RED "║  📡 RECEIVER DEREGISTERED              ║" COLOR_RESET);
            Serial.printf(COLOR_RED  "║  Receiver: %-26s  ║\n" COLOR_RESET, recId.c_str());
            Serial.println(COLOR_RED "║  Returning to setup mode...            ║" COLOR_RESET);
            Serial.println(COLOR_RED "╚════════════════════════════════════════╝\n" COLOR_RESET);
            
            clearRegistration();
            inLifevestMode = false;
            emergencyModeActive = false;
            sosAlertSent = false;
            receiverDeregistered = true;  // Show "REC Deregistered" on display
            currentState = STATE_REGISTRATION;
            updateDisplay();
            
            // Alert beep pattern (3 short beeps)
            for (int i = 0; i < 3; i++) { buzzerBeep(150); delay(100); }
            
            radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
            return;
          }
          
          // ═══════════════════════════════════════════════════
          // 📡 BROADCAST: RECEIVER_REGISTERED — receiver is back online
          // Lifevest clears "REC Deregistered" and waits for its own re-registration
          // ═══════════════════════════════════════════════════
          if (broadcastCmd == "RECEIVER_REGISTERED") {
            String recId = cmdDoc["receiver_id"] | "unknown";
            Serial.println(COLOR_GREEN "\n╔════════════════════════════════════════╗" COLOR_RESET);
            Serial.println(COLOR_GREEN "║  📡 RECEIVER BACK ONLINE               ║" COLOR_RESET);
            Serial.printf(COLOR_GREEN  "║  Receiver: %-26s  ║\n" COLOR_RESET, recId.c_str());
            Serial.println(COLOR_GREEN "║  Waiting for re-registration...        ║" COLOR_RESET);
            Serial.println(COLOR_GREEN "╚════════════════════════════════════════╝\n" COLOR_RESET);
            
            receiverDeregistered = false;  // Clear the deregistered message
            
            // If already in registration mode, just refresh display
            if (currentState == STATE_REGISTRATION) {
              updateDisplay();
            }
            
            // Confirmation beep (2 quick beeps)
            for (int i = 0; i < 2; i++) { buzzerBeep(80); delay(60); }
            
            radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
            return;
          }
          
          // Handle commands
          String targetId = cmdDoc["target_id"].as<String>();
          String targetKey = cmdDoc["target_key"].as<String>();
          Serial.printf(COLOR_CYAN "📡 [LORA] target_id=%s target_key=%s (mine: %s / %s)\n" COLOR_RESET,
                        targetId.c_str(), targetKey.c_str(), DEVICE_ID, DEVICE_KEY);
          if (targetId == DEVICE_ID && targetKey == DEVICE_KEY) {
            String command = cmdDoc["command"].as<String>();
            Serial.printf(COLOR_GREEN "✅ [LORA] Command matched! command=%s\n" COLOR_RESET, command.c_str());
            
            // Remote SOS cancel
            if (command == "reset_sos" || command == "false_alarm") {
              Serial.println(COLOR_GREEN "\n📡 [LORA] Received SOS reset from server" COLOR_RESET);
              emergencyModeActive = false;
              sosAlertSent = false;
              
              // ✅ Short confirmation beep
              buzzerBeep(200);
              
              // ✅ Flag deferred telemetry send — DO NOT call sendTelemetryCompressed() here!
              // Calling it inside loraTask() causes stack overflow (both use large buffers)
              pendingSendTelemetry = true;
              
              Serial.println(COLOR_GREEN "✅ Emergency mode deactivated remotely" COLOR_RESET);
            }
            // ✅ GEOFENCE BREACH COMMAND
            else if (command == "geofence_breach") {
              Serial.println(COLOR_YELLOW "\n╔════════════════════════════════════════╗" COLOR_RESET);
              Serial.println(COLOR_YELLOW "║  ⚠️  GEOFENCE BREACH ALERT RECEIVED    ║" COLOR_RESET);
              Serial.println(COLOR_YELLOW "╚════════════════════════════════════════╝" COLOR_RESET);
              
              geofenceBreached = true;
              
              // Vibrate alert
              digitalWrite(VIBRATOR_PIN, HIGH);
              delay(500);
              digitalWrite(VIBRATOR_PIN, LOW);
              
              // Beep alert
              for (int i = 0; i < 2; i++) {
                buzzerBeep(100);
                delay(150);
              }
              
              // Show breach location if available
              if (cmdDoc["breach_location"].is<JsonObject>()) {
                double lat = cmdDoc["breach_location"]["lat"];
                double lng = cmdDoc["breach_location"]["lng"];
                Serial.printf(COLOR_YELLOW "⚠️  You are outside the safe zone!\n" COLOR_RESET);
                Serial.printf(COLOR_YELLOW "   Current location: %.6f, %.6f\n" COLOR_RESET, lat, lng);
              }
              
              Serial.println(COLOR_YELLOW "🔔 Return to safe zone to stop alerts" COLOR_RESET);
            }
            // ✅ GEOFENCE CLEAR COMMAND
            else if (command == "geofence_clear") {
              Serial.println(COLOR_GREEN "\n╔════════════════════════════════════════╗" COLOR_RESET);
              Serial.println(COLOR_GREEN "║  ✅ BACK IN SAFE ZONE                  ║" COLOR_RESET);
              Serial.println(COLOR_GREEN "╚════════════════════════════════════════╝" COLOR_RESET);
              
              geofenceBreached = false;
              
              // Success beep (short)
              buzzerBeep(200);
              
              Serial.println(COLOR_GREEN "✓ Geofence breach cleared!" COLOR_RESET);
            }
            // ═══════════════════════════════════════════════════
            // 🔐 DEVICE_DEREGISTERED — remote deletion from server
            // ═══════════════════════════════════════════════════
            else if (command == "DEVICE_DEREGISTERED") {
              Serial.println(COLOR_RED "\n╔════════════════════════════════════════╗" COLOR_RESET);
              Serial.println(COLOR_RED "║  🚫 DEVICE DEREGISTERED BY SERVER      ║" COLOR_RESET);
              Serial.println(COLOR_RED "╚════════════════════════════════════════╝\n" COLOR_RESET);
              
              clearRegistration();
              inLifevestMode = false;
              emergencyModeActive = false;
              currentState = STATE_REGISTRATION;
              updateDisplay();
              
              buzzerBeep(500);
            }
            // ═══════════════════════════════════════════════════
            // ✅ REGISTRATION_CONFIRMED — admin approved this device
            // ═══════════════════════════════════════════════════
            else if (command == "REGISTRATION_CONFIRMED") {
              Serial.println(COLOR_GREEN "\n╔════════════════════════════════════════╗" COLOR_RESET);
              Serial.println(COLOR_GREEN "║  ✅ DEVICE REGISTERED SUCCESSFULLY!    ║" COLOR_RESET);
              Serial.println(COLOR_GREEN "╚════════════════════════════════════════╝\n" COLOR_RESET);
              
              deviceRegistered = true;
              registrationState = "registered";
              receiverDeregistered = false;  // ✅ Clear the deregistered flag
              saveRegistrationState();
              
              inLifevestMode = true;
              currentState = STATE_LIFEVEST_MODE;
              updateDisplay();
              
              // Celebration beep
              for (int i = 0; i < 3; i++) { buzzerBeep(80); delay(60); }
            }
            else {
              handleCommand(command);
            }
          }
        }
      }
    }
    radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  }
}

// -------- GPS --------
void gpsTask() {
  static String nmeaSentence = "";
  static bool inSentence = false;
  
  // ✅ PART 3: Enhanced GPS task with health monitoring and satellite parsing
  while (Serial2.available() > 0) {
    char c = Serial2.read();
    
    // ✅ Count characters received
    gpsCharsReceived++;
    
    // ✅ Update health timestamp on ANY data received
    lastGpsDataReceivedMs = millis();
    if (!gpsHealthy) gpsHealthy = true;
    
    // ✅ Parse NMEA sentences for satellite info
    if (c == '$') {
      inSentence = true;
      nmeaSentence = "$";
    } else if (inSentence) {
      nmeaSentence += c;
      
      if (c == '\n') {
        inSentence = false;
        
        // Parse GPGSV for satellite data
        if (nmeaSentence.startsWith("$GPGSV") || nmeaSentence.startsWith("$GNGSV")) {
          parseGPGSV(nmeaSentence);
        }
        // Parse GPGGA for fix quality
        else if (nmeaSentence.startsWith("$GPGGA") || nmeaSentence.startsWith("$GNGGA")) {
          parseGPGGA(nmeaSentence);
        }
        
        nmeaSentence = "";
      }
    }
    
    gps.encode(c);
  }
  
  // Update GPS fix status
  if (gps.location.isValid() && gps.location.age() < 1000) {
    gpsLat = gps.location.lat();
    gpsLng = gps.location.lng();
    gpsValid = true;
    
    // Set fix status based on fix quality
    if (gpsFixQuality == 2) {
      gpsFixStatus = "DGPS";
    } else if (gpsFixQuality == 1) {
      gpsFixStatus = "3DFix";
    } else {
      gpsFixStatus = "2DFix";
    }
    
    lastGpsUpdateMs = millis();
  } else {
    if (millis() - lastGpsUpdateMs > 2000) {
      gpsValid = false;
      gpsFixStatus = gpsSatelliteCount > 0 ? "NoFix" : "Lost";
    }
  }
  
  // ✅ PART 3: Check GPS health (non-blocking)
  checkGPSHealth();
}

// -------- GSM --------
// -------- GSM Functions (NON-BLOCKING) --------
void handleGSM(uint32_t now) {
  // ✅ NON-BLOCKING: Read ONE character if available
  if (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      gsmLine.trim();
      if (gsmLine.length() > 0) {
        // Parse phone number
        if (gsmLine.startsWith("+CNUM:")) {
          int firstQuote = gsmLine.indexOf('"', 6);
          int secondQuote = gsmLine.indexOf('"', firstQuote + 1);
          int thirdQuote = gsmLine.indexOf('"', secondQuote + 1);
          int fourthQuote = gsmLine.indexOf('"', thirdQuote + 1);
          if (thirdQuote > 0 && fourthQuote > thirdQuote) {
            gsmNumber = gsmLine.substring(thirdQuote + 1, fourthQuote);
            Serial.println(COLOR_GREEN "╔═══════════════════════════════════════════╗" COLOR_RESET);
            Serial.printf(COLOR_GREEN "║  📱 SIM PHONE NUMBER: %-20s ║\n" COLOR_RESET, gsmNumber.c_str());
            Serial.println(COLOR_GREEN "╚═══════════════════════════════════════════╝" COLOR_RESET);
          } else {
            Serial.println(COLOR_YELLOW "⚠️  [GSM] CNUM: Phone number not available from SIM" COLOR_RESET);
          }
          // ✅ Immediately advance to next command
          gsmState = GSM_WAIT_CSQ;
          gsmStateStartMs = now;
          Serial1.println("AT+CSQ");
        }
        // Parse signal quality
        else if (gsmLine.startsWith("+CSQ:")) {
          int commaPos = gsmLine.indexOf(',');
          if (commaPos > 0) {
            String csqStr = gsmLine.substring(6, commaPos);
            gsmCSQ = csqStr.toInt();
            gsmSignal = csqToDbm(gsmCSQ);
          }
          // ✅ Immediately advance to next command
          gsmState = GSM_WAIT_CREG;
          gsmStateStartMs = now;
          Serial1.println("AT+CREG?");
        }
        // Parse network registration
        else if (gsmLine.startsWith("+CREG:")) {
          int lastComma = gsmLine.lastIndexOf(',');
          if (lastComma > 0) {
            String regStr = gsmLine.substring(lastComma + 1);
            networkRegistration = regStr.toInt();
          }
          // ✅ Eagerly update simStatus for reg failures — don't wait for +CPMS.
          // Prevents nr=0 / ss="OK" mismatch in telemetry packets sent mid-cycle.
          if      (networkRegistration == 0) simStatus = "NOT_REGISTERED";
          else if (networkRegistration == 3) simStatus = "DENIED";
          // ✅ Immediately advance to next command
          gsmState = GSM_WAIT_CPIN;
          gsmStateStartMs = now;
          Serial1.println("AT+CPIN?");
        }
        // Parse SIM status
        else if (gsmLine.startsWith("+CPIN:")) {
          String pin = gsmLine.substring(7);
          pin.trim();
          simReady = (pin == "READY");
         // ✅ Immediately advance to next command
          gsmState = GSM_WAIT_CSCA;
          gsmStateStartMs = now;
          Serial1.println("AT+CSCA?");
        }
        // Parse SMS Service Center (SMSC)
        else if (gsmLine.startsWith("+CSCA:")) {
          int firstQuote = gsmLine.indexOf('"');
          int secondQuote = gsmLine.indexOf('"', firstQuote + 1);
          if (firstQuote >= 0 && secondQuote > firstQuote) {
            smscNumber = gsmLine.substring(firstQuote + 1, secondQuote);
            smsCapable = (smscNumber.length() > 0);
          } else {
            smscNumber = "";
            smsCapable = false;
          }
          // ✅ Advance to CPMS check
          gsmState = GSM_WAIT_CPMS;
          gsmStateStartMs = now;
          Serial1.println("AT+CPMS?");
        }
        // Parse SMS storage (AT+CPMS?) - tells us if SMS subsystem is functional
        else if (gsmLine.startsWith("+CPMS:")) {
          // +CPMS: "SM",0,50,"SM",0,50,"SM",0,50 = SMS service available
          smsServiceAvailable = true;
          // ✅ Cycle complete
          gsmState = GSM_IDLE;
          
          // Update overall SIM status
          if (!simReady) {
            simStatus = "NO_SIM";
          } else if (!smsCapable || smscNumber.length() == 0) {
            simStatus = "NO_LOAD";
          } else if (gsmCSQ == 99 || gsmCSQ < 2) {
            simStatus = "NO_SIGNAL";
          } else if (networkRegistration == 0) {
            simStatus = "NOT_REGISTERED";
          } else if (networkRegistration == 3) {
            simStatus = "DENIED";
          } else if (networkRegistration == 1 || networkRegistration == 5) {
            simStatus = "OK";
          } else {
            simStatus = "UNKNOWN";
          }
        }
      }
      gsmLine = "";
    } else if (c != '\r') {
      gsmLine += c;
    }
  }
  
  // ✅ STATE MACHINE: Handle command cycle
  unsigned long elapsed = now - gsmStateStartMs;
  
  switch(gsmState) {
    case GSM_IDLE:
      // Start new cycle every 10 seconds
      if (now - lastGsmCycleMs >= GSM_CYCLE_INTERVAL) {
        lastGsmCycleMs = now;
        gsmState = GSM_WAIT_CNUM;
        gsmStateStartMs = now;
        Serial1.println("AT+CNUM");
        Serial.println(COLOR_CYAN "GSM→ AT+CNUM" COLOR_RESET);
      }
      break;
      
    case GSM_WAIT_CNUM:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        gsmState = GSM_WAIT_CSQ;
        gsmStateStartMs = now;
        Serial1.println("AT+CSQ");
      }
      break;
      
    case GSM_WAIT_CSQ:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        gsmState = GSM_WAIT_CREG;
        gsmStateStartMs = now;
        Serial1.println("AT+CREG?");
      }
      break;
      
    case GSM_WAIT_CREG:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        gsmState = GSM_WAIT_CPIN;
        gsmStateStartMs = now;
        Serial1.println("AT+CPIN?");
      }
      break;
      
    case GSM_WAIT_CPIN:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        gsmState = GSM_WAIT_CSCA;
        gsmStateStartMs = now;
        Serial1.println("AT+CSCA?");
      }
      break;
      
    case GSM_WAIT_CSCA:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        // Advance to CPMS
        gsmState = GSM_WAIT_CPMS;
        gsmStateStartMs = now;
        Serial1.println("AT+CPMS?");
      }
      break;
      
    case GSM_WAIT_CPMS:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        // No +CPMS response = SMS subsystem not available
        smsServiceAvailable = false;
        
        // ✅ Timeout - calculate status with what we have
        gsmState = GSM_IDLE;
        
        if (!simReady) {
          simStatus = "NO_SIM";
        } else if (!smsCapable || smscNumber.length() == 0) {
          simStatus = "NO_LOAD";
        } else if (gsmCSQ == 99 || gsmCSQ < 2) {
          simStatus = "NO_SIGNAL";
        } else if (networkRegistration == 0) {
          simStatus = "NOT_REGISTERED";
        } else if (networkRegistration == 3) {
          simStatus = "DENIED";
        } else if (networkRegistration == 1 || networkRegistration == 5) {
          simStatus = "OK";
        } else {
          simStatus = "UNKNOWN";
        }
        
        Serial.printf(COLOR_YELLOW "GSM Timeout | Status: %s | Number: %s | Signal: %d | Reg: %d\n" COLOR_RESET,
                      simStatus.c_str(), gsmNumber.c_str(), gsmCSQ, networkRegistration);
      }
      break;
  }
}

// -------- Command Functions --------
void triggerPin(int pin, uint32_t durationMs) {
  digitalWrite(pin, HIGH);
  uint32_t startMs = millis();
  while (millis() - startMs < durationMs) {
    delay(10);
  }
  digitalWrite(pin, LOW);
}

void handleCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (cmd == "trigger pin 1" || cmd == "buzzer") {
    triggerPin(BUZZER_PIN, 3000);
  }
  else if (cmd == "trigger pin 3" || cmd == "led") {
    triggerPin(LIFEVEST_LED, 5000);
  }
  else if (cmd == "trigger pin 4" || cmd == "vibrator") {
    triggerPin(VIBRATOR_PIN, 3000);
  }
  else if (cmd.startsWith("phone:")) {
    receiverPhoneCache = cmd.substring(6);
    receiverPhoneCache.trim();
  }
}

// 🗜️ MINIZ COMPRESSION WRAPPER
size_t minizCompress(const uint8_t* input, size_t inputLen, uint8_t* output, size_t maxOutputLen) {
  mz_ulong compressedSize = (mz_ulong)maxOutputLen;
  
  int status = mz_compress2(
    output, 
    &compressedSize, 
    input, 
    (mz_ulong)inputLen, 
    6
  );
  
  if (status != MZ_OK) {
    Serial.printf(COLOR_RED "❌ Miniz compression failed: %d\n" COLOR_RESET, status);
    return 0;
  }
  
  return (size_t)compressedSize;
}

size_t minizDecompress(const uint8_t* input, size_t inputLen, uint8_t* output, size_t maxOutputLen) {
  mz_ulong decompressedSize = (mz_ulong)maxOutputLen;
  
  int status = mz_uncompress(
    output,
    &decompressedSize,
    input,
    (mz_ulong)inputLen
  );
  
  if (status != MZ_OK) {
    Serial.printf(COLOR_RED "❌ Miniz decompression failed: %d\n" COLOR_RESET, status);
    return 0;
  }
  
  return (size_t)decompressedSize;
}

// 🗜️ MINIZ COMPRESSED TELEMETRY TRANSMISSION
// ═══════════════════════════════════════════════════════════════════════════
// ⚡ TDMA + ACK + RSSI FUNCTIONS
// ═══════════════════════════════════════════════════════════════════════════

// ── TDMA: Check if current time falls in this device's transmission slot ──
// Emergency packets BYPASS TDMA — always allowed to send immediately.
bool isMyTDMASlot() {
  uint32_t cyclePos = millis() % TDMA_CYCLE_MS;
  uint32_t mySlotStart = (DEVICE_ID_NUM - 1) * TDMA_SLOT_DURATION_MS + TDMA_GUARD_MS;
  uint32_t mySlotEnd   = DEVICE_ID_NUM * TDMA_SLOT_DURATION_MS - TDMA_GUARD_MS;
  return (cyclePos >= mySlotStart && cyclePos < mySlotEnd);
}

// ── RSSI Classification ──────────────────────────────────────────────────
RSSILevel classifyRSSI(int16_t rssi) {
  if (rssi == 0) return RSSI_NONE;
  if (rssi >= RSSI_STRONG_THRESHOLD)  return RSSI_STRONG;
  if (rssi >= RSSI_MEDIUM_THRESHOLD)  return RSSI_MEDIUM;
  if (rssi >= RSSI_WEAK_THRESHOLD)    return RSSI_WEAK;
  return RSSI_CRITICAL;
}

String getRSSILevelStr(RSSILevel level) {
  switch (level) {
    case RSSI_STRONG:   return "STRONG";
    case RSSI_MEDIUM:   return "MEDIUM";
    case RSSI_WEAK:     return "WEAK";
    case RSSI_CRITICAL: return "CRITICAL";
    default:            return "NONE";
  }
}

// ── ACK: Wait for receiver acknowledgment after TX ───────────────────────
// Returns true if ACK received within timeout. Updates RSSI from ACK packet.
bool waitForAck() {
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  uint32_t start = millis();
  
  while (millis() - start < ACK_TIMEOUT_MS) {
    if (loraRxFlag) {
      loraRxFlag = false;
      uint8_t buf[80];
      memset(buf, 0, sizeof(buf));
      int st = radio.readData(buf, sizeof(buf) - 1);
      
      if (st == RADIOLIB_ERR_NONE) {
        int len = radio.getPacketLength();
        if (len > 0 && len < (int)sizeof(buf)) {
          buf[len] = '\0';
          
          JsonDocument ackDoc;
          if (!deserializeJson(ackDoc, (char*)buf)) {
            String ackType = ackDoc["type"] | "";
            String ackTo   = ackDoc["to"] | "";
            
            if (ackType == "ack" && ackTo == String(DEVICE_ID)) {
              // Extract RSSI/SNR the receiver measured on OUR packet
              int16_t rxRssi = ackDoc["rssi"] | 0;
              float   rxSnr  = ackDoc["snr"]  | 0.0f;
              
              // Also capture what WE measured on the ACK packet
              lastReceivedRSSI = radio.getRSSI();
              lastReceivedSNR  = radio.getSNR();
              currentRSSILevel = classifyRSSI(lastReceivedRSSI);
              
              Serial.printf(COLOR_GREEN "✅ [ACK] Received! OurRSSI=%ddBm RecRSSI=%ddBm Level=%s\n" COLOR_RESET,
                            lastReceivedRSSI, rxRssi, getRSSILevelStr(currentRSSILevel).c_str());
              
              ackConsecFails = 0;
              radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
              return true;
            }
          }
        }
      }
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
    }
    delay(5);  // Small yield — keep watchdog happy
  }
  
  // ACK timeout
  ackConsecFails++;
  Serial.printf(COLOR_YELLOW "⚠️ [ACK] Timeout! Consecutive fails: %d/%d\n" COLOR_RESET,
                ackConsecFails, ACK_FAIL_THRESHOLD);
  return false;
}

// ── Failover Decision: Should we switch to GSM? ──────────────────────────
// Triggers when RSSI is Critical OR multiple ACK failures.
// Does NOT trigger in idle/normal state unless fully disconnected.
bool shouldFailoverToGSM() {
  // Multiple ACK failures = link degradation
  if (ackConsecFails >= ACK_FAIL_THRESHOLD) return true;
  
  // RSSI Critical AND at least one ACK failure = signal too weak
  if (currentRSSILevel == RSSI_CRITICAL && ackConsecFails >= 1) return true;
  
  // LoRa silence timeout (no successful TX for 45s)
  if (lastLoraSuccessMs > 0 && millis() - lastLoraSuccessMs >= LORA_SILENCE_TIMEOUT_MS) return true;
  
  return false;
}

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ COMM MODE HELPERS — Non-blocking, no delay()
// ═══════════════════════════════════════════════════════════════════════════

// Called once after EVERY LoRa TX attempt with the result (true=success)
void recordLoraResult(bool success) {
  uint32_t now = millis();
  if (success) {
    loraConsecFails  = 0;
    loraConsecSuccess++;
    lastLoraSuccessMs = now;
    // Recover to LoRa if in GSM fallback and threshold + hysteresis passed
    if (commMode == COMM_GSM_FALLBACK &&
        loraConsecSuccess >= LORA_RECOVER_THRESHOLD &&
        now - commModeEnteredMs >= COMM_HYSTERESIS_MS) {
      commMode = COMM_LORA_PRIMARY;
      commModeEnteredMs = now;
      loraConsecSuccess = 0;
      ackConsecFails = 0;  // ✅ Reset ACK counter on recovery
      Serial.println(COLOR_GREEN "📡 [COMM] LoRa recovered → LORA_PRIMARY" COLOR_RESET);
    }
  } else {
    loraConsecFails++;
    loraConsecSuccess = 0;
    // ✅ ENHANCED: Use shouldFailoverToGSM() which combines RSSI + ACK + silence
    if (commMode == COMM_LORA_PRIMARY &&
        shouldFailoverToGSM() &&
        now - commModeEnteredMs >= COMM_HYSTERESIS_MS) {
      commMode = COMM_GSM_FALLBACK;
      commModeEnteredMs = now;
      loraConsecFails = 0;
      Serial.printf(COLOR_RED "⚠️ [COMM] Failover → GSM_FALLBACK (RSSI=%s ACKfails=%d LoRAfails=%d)\n" COLOR_RESET,
                    getRSSILevelStr(currentRSSILevel).c_str(), ackConsecFails, loraConsecFails);
    }
  }
  // Silence timeout: if LoRa has been quiet for too long, switch to GSM
  if (commMode == COMM_LORA_PRIMARY &&
      lastLoraSuccessMs > 0 &&
      now - lastLoraSuccessMs >= LORA_SILENCE_TIMEOUT_MS &&
      now - commModeEnteredMs >= COMM_HYSTERESIS_MS) {
    commMode = COMM_GSM_FALLBACK;
    commModeEnteredMs = now;
    Serial.println(COLOR_RED "⚠️ [COMM] LoRa silence timeout → GSM_FALLBACK" COLOR_RESET);
  }
}

// Returns true when state has changed enough to warrant a GSM fallback send
bool gsmFallbackStateChanged() {
  const double DIST = 0.0002;  // ~20 m
  if (emergencyModeActive != lastGsmSent.emergency) return true;
  if (geofenceBreached    != lastGsmSent.geofence)  return true;
  if (gpsValid && (fabs(gpsLat - lastGsmSent.lat) > DIST ||
                   fabs(gpsLng - lastGsmSent.lng) > DIST)) return true;
  return false;
}

// GSM fallback: throttled emergency send — 30s during SOS, 60s otherwise
// ✅ ENHANCED: Structured SMS format with RSSI, SOS status, timestamp
// Sends only when: interval elapsed AND (SOS active OR state changed)
void sendGsmFallbackPacket() {
  uint32_t now = millis();
  bool intervalOk = (now - lastGsmFallbackMs >= GSM_FALLBACK_INTERVAL_MS);
  bool shouldSend = (emergencyModeActive || gsmFallbackStateChanged());
  
  // ✅ Failover should NOT trigger in idle/normal state unless fully disconnected
  if (!emergencyModeActive && !geofenceBreached && ackConsecFails < ACK_FAIL_THRESHOLD) {
    return;  // Not emergency + LoRa not fully dead → don't waste GSM credit
  }
  
  if (!intervalOk || !shouldSend) return;

  if (!smsCapable || receiverPhoneCache.length() == 0) {
    Serial.println(COLOR_YELLOW "⚠️ [GSM FALLBACK] Not ready (no load/phone)" COLOR_RESET);
    return;
  }

  // ✅ Build structured GSM failsafe SMS (<160 chars)
  // Format matches receiver parser expectations
  String msg = "SOS-FALLBACK\n";
  msg += "ID:" + String(DEVICE_ID) + "\n";
  if (gpsValid) {
    msg += "LAT:" + String(gpsLat, 5) + "\n";
    msg += "LON:" + String(gpsLng, 5) + "\n";
  } else {
    msg += "LAT:0\nLON:0\n";
  }
  msg += "SOS:" + String(emergencyModeActive ? "ACTIVE" : "IDLE") + "\n";
  msg += "RSSI:" + String(lastReceivedRSSI) + "\n";
  msg += "BAT:" + String(displayedBatteryPercent) + "\n";
  msg += "CSQ:" + String(gsmCSQ) + "\n";
  // Uptime as rough timestamp (seconds since boot)
  msg += "TIME:" + String(millis() / 1000);

  Serial.println(COLOR_RED "📱 [GSM FALLBACK] Sending structured SMS (LoRa down)" COLOR_RESET);
  Serial.println(COLOR_CYAN + msg + COLOR_RESET);
  sendSMS(receiverPhoneCache, msg);

  lastGsmFallbackMs     = now;
  lastGsmSent.emergency = emergencyModeActive;
  lastGsmSent.geofence  = geofenceBreached;
  lastGsmSent.lat       = gpsLat;
  lastGsmSent.lng       = gpsLng;
}

String getCommModeStr() {
  return (commMode == COMM_LORA_PRIMARY) ? "LORA" : "GSM *";
}

// ══════════════════════════════════════════════════════════════════════════
// ✅ Helper: cap a String to maxLen to prevent GSM garbage from bloating JSON
static String safeStr(const String& s, size_t maxLen = 32) {
  return s.length() <= maxLen ? s : s.substring(0, maxLen);
}

void sendTelemetryCompressed() {
  // ⚡ PACKET OPTIMIZATION: Only send if data changed
  if (!hasDataChanged()) {
    packetsSkippedCount++;
    return;
  }
  
  // ⚡ SLIM PAYLOAD — only essential fields to fit within 255-byte LoRa packet
  JsonDocument doc;
  doc["d"] = DEVICE_ID;
  doc["k"] = DEVICE_KEY;
  doc["em"] = emergencyModeActive ? 1 : 0;
  doc["gb"] = geofenceBreached ? 1 : 0;
  
  // ✅ GPS
  if (gpsValid) {
    doc["lt"] = serialized(String(gpsLat, 6));
    doc["ln"] = serialized(String(gpsLng, 6));
  }
  doc["fx"] = gpsFixStatus;
  doc["sc_count"] = gpsSatelliteCount;
  
  // ✅ GSM — only signal strength & phone number
  doc["ph"] = safeStr(gsmNumber, 15);
  doc["sg"] = gsmCSQ;
  
  // ✅ Magnetometer — direction & orientation only (no raw XYZ/heading)
  if (magDataValid) {
    doc["dr"] = getDirection(magY, magX);
    doc["or"] = getOrientation(magZ);
  }
  
  // ✅ Battery
  doc["bt"] = serialized(String(filteredVoltage, 2));
  doc["bp"] = displayedBatteryPercent;
  doc["ch"] = isCharging ? 1 : 0;
  doc["ts"] = millis();
  doc["cm"] = (commMode == COMM_LORA_PRIMARY) ? "L" : "G";
  
  // ✅ LoRa link quality
  doc["lrssi"] = lastReceivedRSSI;
  doc["lsnr"]  = serialized(String(lastReceivedSNR, 1));
  doc["rlvl"]  = (int)currentRSSILevel;
  doc["ackf"]  = ackConsecFails;

  String payload;
  serializeJson(doc, payload);
  
  size_t originalSize = payload.length();
  
  // ✅ GUARD: If JSON is bloated (>300 bytes), something is wrong — skip send
  if (originalSize > 300) {
    Serial.printf(COLOR_RED "❌ Telemetry JSON too large: %d bytes — skipping send\n" COLOR_RESET, originalSize);
    recordLoraResult(false);
    return;
  }
  
  uint8_t compressedBuffer[MAX_PACKET_SIZE - 4];  // Max data area after 4-byte header
  bool useCompression = false;
  size_t compressedSize = 0;
  
  // Try compression first
  compressedSize = minizCompress(
    (const uint8_t*)payload.c_str(), 
    originalSize, 
    compressedBuffer, 
    sizeof(compressedBuffer)
  );
  
  if (compressedSize > 0 && compressedSize < originalSize) {
    useCompression = true;
  } else {
    // ⚡ Fallback: send raw (uncompressed) if compression fails or expands
    useCompression = false;
    compressedSize = min(originalSize, sizeof(compressedBuffer));
    memcpy(compressedBuffer, payload.c_str(), compressedSize);
    if (compressedSize > 0) {
      Serial.println(COLOR_YELLOW "⚠️ Compression skipped — sending raw" COLOR_RESET);
    } else {
      Serial.println(COLOR_RED "❌ Payload too large even for raw send" COLOR_RESET);
      recordLoraResult(false);
      return;
    }
  }
  
  lastOriginalSize = originalSize;
  lastCompressedSize = compressedSize;
  
  uint8_t packet[MAX_PACKET_SIZE];
  size_t packetIdx = 0;
  
  packet[packetIdx++] = DEVICE_ID_NUM;
  packet[packetIdx++] = (originalSize >> 8) & 0xFF;
  packet[packetIdx++] = originalSize & 0xFF;
  packet[packetIdx++] = useCompression ? 0x01 : 0x00;
  
  memcpy(packet + packetIdx, compressedBuffer, compressedSize);
  packetIdx += compressedSize;
  
  int state = radio.transmit(packet, packetIdx);
  
  if (state == RADIOLIB_ERR_NONE) {
    packetsSent++;
    packetsSentCount++;
    lastLoraStatus = "OK";
    lastPacketMs = millis();
    
    // ✅ ACK PROTOCOL: Wait for receiver acknowledgment
    bool acked = waitForAck();
    recordLoraResult(acked);  // ✅ ACK result feeds comm-mode state machine
    
    if (acked) {
      // ✅ Update snapshot only after confirmed delivery
      updateDataSnapshot();
    } else {
      Serial.println(COLOR_YELLOW "⚠️ [TX] Packet sent but no ACK — delivery unconfirmed" COLOR_RESET);
    }
  } else {
    lastLoraStatus = "Fail";
    Serial.printf(COLOR_RED "[NET] Transmission failed: %d\n" COLOR_RESET, state);
    recordLoraResult(false);  // ✅ feeds comm-mode state machine
  }
  
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
}

// ✅ SEND SOS ALERT
void sendSOSAlert() {
  JsonDocument doc;
  doc["type"] = "sos_alert";
  doc["d"] = DEVICE_ID;
  doc["k"] = DEVICE_KEY;
  doc["em"] = 1;
  doc["so"] = "Emergency";
  
  if (gpsValid) {
    doc["lt"] = serialized(String(gpsLat, 6));
    doc["ln"] = serialized(String(gpsLng, 6));
    doc["fx"] = gpsFixStatus;
  } else {
    doc["lt"] = 0.0;
    doc["ln"] = 0.0;
    doc["fx"] = "No GPS";
  }
  
  doc["bt"] = serialized(String(filteredVoltage, 2));
  doc["bp"] = displayedBatteryPercent;
  doc["ch"] = isCharging ? 1 : 0;
  doc["sol"] = (int)solarChargeState;
  doc["ph"] = safeStr(gsmNumber, 15);
  doc["sg"] = gsmCSQ;
  
  if (magDataValid) {
    float heading = atan2(magY, magX);
    if (heading < 0) heading += 2 * PI;
    float headingDegrees = heading * 180.0f / PI;
    doc["hd"] = serialized(String(headingDegrees, 1));
    doc["dr"] = getDirection(magY, magX);
    doc["or"] = getOrientation(magZ);
  }
  
  doc["ts"] = millis();
  doc["em_duration"] = (millis() - emergencyStartTime) / 1000;
  doc["cm"] = (commMode == COMM_LORA_PRIMARY) ? "L" : "G";  // comm mode tag

  String payload;
  serializeJson(doc, payload);
  
  size_t originalSize = payload.length();
  
  // ✅ GUARD: prevent bloated JSON from going over the air
  if (originalSize > 450) {
    Serial.printf(COLOR_RED "❌ SOS JSON too large: %d bytes — skipping\n" COLOR_RESET, originalSize);
    recordLoraResult(false);
    return;
  }
  
  uint8_t compressedBuffer[MAX_PACKET_SIZE - 10];
  
  size_t compressedSize = minizCompress(
    (const uint8_t*)payload.c_str(), 
    originalSize, 
    compressedBuffer, 
    sizeof(compressedBuffer)
  );
  
  if (compressedSize == 0 || compressedSize >= originalSize) {
    compressedSize = min(originalSize, sizeof(compressedBuffer));
    memcpy(compressedBuffer, payload.c_str(), compressedSize);
  }
  
  uint8_t packet[MAX_PACKET_SIZE];
  size_t packetIdx = 0;
  
  packet[packetIdx++] = DEVICE_ID_NUM;
  packet[packetIdx++] = (originalSize >> 8) & 0xFF;
  packet[packetIdx++] = originalSize & 0xFF;
  packet[packetIdx++] = (compressedSize < originalSize) ? 0x01 : 0x00;
  
  memcpy(packet + packetIdx, compressedBuffer, compressedSize);
  packetIdx += compressedSize;
  
  radio.setOutputPower(22);
  
  int state = radio.transmit(packet, packetIdx);
  
  radio.setOutputPower(LORA_POWER);
  
  if (state == RADIOLIB_ERR_NONE) {
    packetsSent++;
    sosAlertSent = true;
    Serial.println(COLOR_GREEN "✅ SOS Alert sent!" COLOR_RESET);
    lastLoraStatus = "SOS Sent";
    recordLoraResult(true);   // ✅ feeds comm-mode state machine
    // ✅ Quick single LED flash — NO blocking beeps during SOS (maximizes LoRa RX window)
    digitalWrite(LIFEVEST_LED, HIGH);
    delayMicroseconds(50000);  // 50ms flash
    digitalWrite(LIFEVEST_LED, LOW);
  } else {
    Serial.printf(COLOR_RED "❌ SOS Send failed: %d\n" COLOR_RESET, state);
    lastLoraStatus = "SOS Fail";
    recordLoraResult(false);  // ✅ feeds comm-mode state machine
  }
  
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
}

// ✅ SEND GEOFENCE BREACH ALERT
void sendGeofenceBreach() {
  Serial.println(COLOR_YELLOW "\n⚠️ SENDING GEOFENCE BREACH ALERT!" COLOR_RESET);
  
  JsonDocument doc;
  doc["type"] = "geofence_breach";
  doc["d"] = DEVICE_ID;
  doc["k"] = DEVICE_KEY;
  doc["gb"] = 1;  // Geofence breached
  doc["so"] = "Geofence";  // Special status for breach
  
  if (gpsValid) {
    doc["lt"] = serialized(String(gpsLat, 6));
    doc["ln"] = serialized(String(gpsLng, 6));
    doc["fx"] = gpsFixStatus;
  } else {
    doc["lt"] = 0.0;
    doc["ln"] = 0.0;
    doc["fx"] = "No GPS";
  }
  
  doc["bt"] = serialized(String(filteredVoltage, 2));
  doc["bp"] = displayedBatteryPercent;
  doc["ph"] = safeStr(gsmNumber, 15);
  doc["ts"] = millis();
  
  String payload;
  serializeJson(doc, payload);
  
  size_t originalSize = payload.length();
  
  // ✅ GUARD: prevent bloated JSON from going over the air
  if (originalSize > 450) {
    Serial.printf(COLOR_RED "❌ Geofence JSON too large: %d bytes — skipping\n" COLOR_RESET, originalSize);
    return;
  }
  
  uint8_t compressedBuffer[MAX_PACKET_SIZE - 10];
  
  size_t compressedSize = minizCompress(
    (const uint8_t*)payload.c_str(), 
    originalSize, 
    compressedBuffer, 
    sizeof(compressedBuffer)
  );
  
  if (compressedSize == 0 || compressedSize >= originalSize) {
    compressedSize = min(originalSize, sizeof(compressedBuffer));
    memcpy(compressedBuffer, payload.c_str(), compressedSize);
  }
  
  uint8_t packet[MAX_PACKET_SIZE];
  size_t packetIdx = 0;
  
  packet[packetIdx++] = DEVICE_ID_NUM;
  packet[packetIdx++] = (originalSize >> 8) & 0xFF;
  packet[packetIdx++] = originalSize & 0xFF;
  packet[packetIdx++] = (compressedSize < originalSize) ? 0x01 : 0x00;
  
  memcpy(packet + packetIdx, compressedBuffer, compressedSize);
  packetIdx += compressedSize;
  
  int state = radio.transmit(packet, packetIdx);
  
  if (state == RADIOLIB_ERR_NONE) {
    packetsSent++;
    Serial.println(COLOR_GREEN "✅ Geofence breach alert sent!" COLOR_RESET);
    lastLoraStatus = "Breach Sent";
    
    // Single beep for breach notification
    buzzerBeep(200);
  } else {
    Serial.printf(COLOR_RED "❌ Breach alert send failed: %d\n" COLOR_RESET, state);
    lastLoraStatus = "Breach Fail";
  }
  
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
}

// ========================================================================
// ✅ PART 3: GPS HEALTH MONITORING & SATELLITE PARSING FUNCTIONS
// ========================================================================

// Parse GPGSV sentence for satellite information
void parseGPGSV(String sentence) {
  // GPGSV format: $GPGSV,totalMsg,msgNum,totalSats,prn,elev,azim,snr,...*checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) sentence = sentence.substring(0, checksumIndex);
  
  int fieldIndex = 0, startIndex = 0;
  String fields[20];
  
  // Split by commas
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  if (fieldIndex < 4) return;
  
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset count on first message
  if (sentenceNumber == 1) {
    gpsSatelliteCount = 0;
    gpsAverageSNR = 0;
  }
  
  // Parse satellite info (up to 4 satellites per sentence)
  int snrSum = 0;
  int snrCount = 0;
  
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    if (baseIndex + 3 >= fieldIndex) break;
    
    if (fields[baseIndex].length() > 0 && gpsSatelliteCount < MAX_GPS_SATELLITES) {
      gpsSatellites[gpsSatelliteCount].prn = fields[baseIndex].toInt();
      gpsSatellites[gpsSatelliteCount].snr = fields[baseIndex + 3].toInt();
      gpsSatellites[gpsSatelliteCount].tracked = (gpsSatellites[gpsSatelliteCount].snr > 0);
      
      if (gpsSatellites[gpsSatelliteCount].snr > 0) {
        snrSum += gpsSatellites[gpsSatelliteCount].snr;
        snrCount++;
      }
      
      gpsSatelliteCount++;
    }
  }
  
  // Calculate average SNR
  if (snrCount > 0) {
    gpsAverageSNR = snrSum / snrCount;
  }
}

// Parse GPGGA sentence for fix quality
void parseGPGGA(String sentence) {
  // GPGGA format: $GPGGA,time,lat,N,lon,W,fixQuality,numSats,hdop,alt,M,...*checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) sentence = sentence.substring(0, checksumIndex);
  
  int fieldIndex = 0, startIndex = 0;
  String fields[15];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 15) break;
    }
  }
  
  if (fieldIndex >= 7) {
    gpsFixQuality = fields[6].toInt();  // 0=No fix, 1=GPS, 2=DGPS
  }
}

// Check GPS health based on data reception
void checkGPSHealth() {
  uint32_t now = millis();
  
  // Check if GPS data timeout exceeded
  if (lastGpsDataReceivedMs > 0 && (now - lastGpsDataReceivedMs) > GPS_FAILURE_TIMEOUT_MS) {
    if (gpsHealthy) {
      Serial.println(COLOR_RED "❌ GPS HEALTH: NO DATA - GPS DISCONNECTED!" COLOR_RESET);
      gpsHealthy = false;
      showGpsError = true;
    }
  } else {
    if (!gpsHealthy && lastGpsDataReceivedMs > 0) {
      Serial.println(COLOR_GREEN "✅ GPS HEALTH: Data receiving again" COLOR_RESET);
      gpsHealthy = true;
      showGpsError = false;
    }
  }
}

// Draw GPS error notification (small overlay)
void drawGPSErrorNotification() {
  if (!showGpsError) return;
  
  // Draw small error box at bottom
  display.setColor(WHITE);
  display.fillRect(0, 54, 128, 10);
  display.setColor(BLACK);
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  
  // Blink effect
  if ((millis() / 500) % 2 == 0) {
    display.drawString(64, 54, "GPS DISCONNECTED");
  }
  
  display.setColor(WHITE);  // Reset color
}

// ✅ updateBatteryStateImproved() removed — replaced by new updateBatteryState() above

// ───────────────────────────────────────────────────────────────────────────
// SYSTEM CHECK — runs once at boot, before entering lifevest mode
// Checks: Battery · GPS · GSM · Magnetometer · LoRa
// ───────────────────────────────────────────────────────────────────────────
void runSystemCheck() {
  // 1. Battery (already measured by updateBatteryState in setup)
  bool batOk = (displayedBatteryPercent > 5 && filteredVoltage > 3.0f);
  char batBuf[20];
  snprintf(batBuf, sizeof(batBuf), "%d%%  %.2fV", displayedBatteryPercent, filteredVoltage);

  // 2. GPS — sniff Serial2 for 1 second
  uint32_t t0 = millis();
  uint32_t gpsChars = 0;
  while (millis() - t0 < 1000) {
    while (Serial2.available()) { Serial2.read(); gpsChars++; }
  }
  bool gpsOk = (gpsChars > 0);

  // 3. GSM — quick AT ping (safe: state machine hasn't started yet)
  Serial1.println("AT");
  t0 = millis();
  String gsmResp;
  while (millis() - t0 < 500) {
    while (Serial1.available()) gsmResp += (char)Serial1.read();
  }
  bool gsmOk = (gsmResp.indexOf("OK") >= 0);

  // 4. Magnetometer — I2C address probe
  MagWire.beginTransmission(HMC5883L_ADDR);
  bool magOk = (MagWire.endTransmission() == 0);

  // 5. LoRa — set by loraInit()
  bool loraOk = loraInitialized;

  int fails = (!batOk) + (!gpsOk) + (!gsmOk) + (!magOk) + (!loraOk);

  // ── Serial output ────────────────────────────────────────────────────
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║       ⚙️  SYSTEM CHECK                 ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
  Serial.print(batOk  ? COLOR_GREEN : COLOR_RED);
  Serial.printf("  BAT  [%s]  %s\n" COLOR_RESET, batOk  ? "OK" : "!!", batBuf);
  Serial.print(gpsOk  ? COLOR_GREEN : COLOR_YELLOW);
  Serial.printf("  GPS  [%s]  %s\n" COLOR_RESET, gpsOk  ? "OK" : "??", gpsOk  ? "Receiving NMEA" : "No data yet");
  Serial.print(gsmOk  ? COLOR_GREEN : COLOR_RED);
  Serial.printf("  GSM  [%s]  %s\n" COLOR_RESET, gsmOk  ? "OK" : "!!", gsmOk  ? "AT responsive"  : "No response");
  Serial.print(magOk  ? COLOR_GREEN : COLOR_RED);
  Serial.printf("  MAG  [%s]  %s\n" COLOR_RESET, magOk  ? "OK" : "!!", magOk  ? "HMC5883L found" : "I2C not found");
  Serial.print(loraOk ? COLOR_GREEN : COLOR_RED);
  Serial.printf("  LORA [%s]  %s\n" COLOR_RESET, loraOk ? "OK" : "!!", loraOk ? "SF7 BW250 915MHz" : "Init FAILED");
  Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
  if (fails == 0) Serial.println(COLOR_GREEN "  All systems ready!" COLOR_RESET);
  else            Serial.printf(COLOR_YELLOW "  %d issue(s) detected\n" COLOR_RESET, fails);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);

  // ── OLED page 1: BAT · GPS · GSM · MAG ─────────────────────────────
  display.clear();
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "-- System Check --");
  display.drawHorizontalLine(0, 12, 128);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(2, 14, String(batOk  ? "[OK]" : "[!!]") + " BAT: " + batBuf);
  display.drawString(2, 26, String(gpsOk  ? "[OK]" : "[??]") + " GPS: " + (gpsOk ? "Active"  : "No data"));
  display.drawString(2, 38, String(gsmOk  ? "[OK]" : "[!!]") + " GSM: " + (gsmOk ? "AT OK"   : "No resp"));
  display.drawString(2, 50, String(magOk  ? "[OK]" : "[!!]") + " MAG: " + (magOk ? "Found"   : "Missing"));
  display.display();
  delay(2500);

  // ── OLED page 2: LoRa + summary ─────────────────────────────────────
  display.clear();
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "-- System Check --");
  display.drawHorizontalLine(0, 12, 128);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(2, 14, String(loraOk ? "[OK]" : "[!!]") + " LoRa: " + (loraOk ? "Ready"  : "FAILED"));
  if (loraOk) {
    display.drawString(2, 26, "     SF7  BW250  CR5");
    display.drawString(2, 38, "     915MHz  21dBm");
  }
  display.drawHorizontalLine(0, 51, 128);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 53, fails == 0 ? "All Systems OK" : String(fails) + " issue(s)");
  display.display();
  delay(2000);
}

// ═══════════════════════════════════════════════════
// 🔐 REGISTRATION STATE MANAGEMENT (NVS)
// ═══════════════════════════════════════════════════
void loadRegistrationState() {
  if (regPrefs.begin("lifereg", true)) {  // read-only
    String saved = regPrefs.getString("reg_state", "system_check");
    bool savedReg = regPrefs.getBool("device_reg", false);
    regPrefs.end();
    
    registrationState = saved;
    deviceRegistered = savedReg;
    
    // Validate consistency
    if (deviceRegistered && registrationState != "registered") {
      registrationState = "registered";
    }
    if (!deviceRegistered && registrationState == "registered") {
      registrationState = "unregistered";
    }
    
    Serial.printf(COLOR_CYAN "🔐 [REG] Loaded state: %s (registered=%d)\n" COLOR_RESET,
                  registrationState.c_str(), deviceRegistered);
  }
}

void saveRegistrationState() {
  if (regPrefs.begin("lifereg", false)) {
    regPrefs.putString("reg_state", registrationState);
    regPrefs.putBool("device_reg", deviceRegistered);
    regPrefs.end();
    Serial.printf(COLOR_GREEN "✅ [REG] Saved state: %s\n" COLOR_RESET, registrationState.c_str());
  }
}

void clearRegistration() {
  deviceRegistered = false;
  registrationState = "unregistered";
  saveRegistrationState();
  Serial.println(COLOR_YELLOW "⚠️ [REG] Registration cleared" COLOR_RESET);
}

// Send registration check packet via LoRa (receiver will relay to server)
void sendRegistrationCheck() {
  JsonDocument doc;
  doc["type"] = "reg_check";
  doc["device_id"] = DEVICE_ID;
  doc["device_key"] = DEVICE_KEY;
  
  String json;
  serializeJson(doc, json);
  
  int state = radio.transmit((uint8_t*)json.c_str(), json.length());
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  
  if (state == RADIOLIB_ERR_NONE) {
    Serial.println(COLOR_CYAN "📡 [REG] Sent registration check via LoRa" COLOR_RESET);
  } else {
    Serial.printf(COLOR_RED "❌ [REG] LoRa send failed: %d\n" COLOR_RESET, state);
  }
}

// -------- Setup --------
void setup() {
  // ✅ Disable brownout detector - prevents restart when plugging in charger
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);
  
  Serial.begin(115200);
  delay(2000);
  
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║    LIFEVEST MINIZ v2.0                 ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "║    Auto-Start Lifevest Mode            ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
  
  randomSeed(micros() + millis());
  
  for (int i = 0; i < VOLTAGE_HISTORY_SIZE; i++) voltageHistory[i] = 0;
  
  // GPS INIT: 9600 baud
  Serial2.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(200);
  Serial2.println("$PMTK220,1000*1F");    // 1Hz fix rate (default)
  delay(150);
  Serial.println(COLOR_GREEN "✅ [GPS] Initialized at 9600 baud, 1Hz fix rate" COLOR_RESET);

  pinMode(GSM_RESET_PIN, OUTPUT);
  digitalWrite(GSM_RESET_PIN, HIGH);
  delay(40);
  digitalWrite(GSM_RESET_PIN, LOW);
  delay(150);
  digitalWrite(GSM_RESET_PIN, HIGH);
  delay(2000);
  
  Serial1.begin(9600, SERIAL_8N1, GSM_RX_PIN, GSM_TX_PIN);
  gsmStatus = "Conn";
  delay(200);
  
  heltec_setup();
  delay(500);
  
  // ✅ Flip display 180° (corrects upside-down screen)
  
  pinMode(Vext, OUTPUT);
  digitalWrite(Vext, LOW);
  delay(500);
  

  display.setContrast(255);
  
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(LIFEVEST_LED, OUTPUT);
  pinMode(VIBRATOR_PIN, OUTPUT);
  pinMode(SOS_BUTTON_PIN, INPUT_PULLUP);
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(LIFEVEST_LED, LOW);
  digitalWrite(VIBRATOR_PIN, LOW);
  
  triggerPin(LIFEVEST_LED, 500);
  triggerPin(BUZZER_PIN, 200);
  
  // ✅ NEW BATTERY: Restore last displayed % from NVS
  if (batteryPrefs.begin("bat", true)) {  // read-only
    float savedPct = batteryPrefs.getFloat("pct", 0.0f);
    float savedV   = batteryPrefs.getFloat("v",   0.0f);
    batteryPrefs.end();
    if (savedPct > 0.0f && savedPct <= 100.0f && savedV >= 3.0f) {
      displayedPercent    = savedPct;
      filteredVoltage     = savedV;
      lastFilteredVoltage = savedV;
      displayedBatteryPercent = (int)(savedPct + 0.5f);
      Serial.printf(COLOR_CYAN "🔋 [BAT] Restored %.0f%% / %.2fV from NVS\n" COLOR_RESET, savedPct, savedV);
    }
  }
  lastBatteryUpdateMs = 0;
  updateBatteryState();
  Serial.printf(COLOR_CYAN "🔋 [BAT] Initial: raw=%.2fV true=%.2fV %d%% %s\n" COLOR_RESET,
                rawVBAT, filteredVoltage, displayedBatteryPercent,
                isCharging ? "(charging)" : "(discharging)");
  
  initMagnetometer();
  loraInit();
  
  // ✅ Re-init display AFTER all peripherals — fixes blank screen on some boards
  // (GPS/GSM/Wire1 init can disrupt the OLED I2C bus on certain Heltec V3 units)
  display.init();
  //display.flipScreenVertically();
  display.setContrast(255);
  display.clear();
  display.display();
  delay(100);
  
  runSystemCheck();  // Show hardware status before entering lifevest mode

  for (int i = 0; i < 20; i++) {
    gpsTask();
    handleGSM(millis());
    readMagnetometer();
    delay(100);
  }
  
  // ═══════════════════════════════════════════════════
  // 🔐 REGISTRATION STATE-BASED BOOT FLOW
  // ═══════════════════════════════════════════════════
  loadRegistrationState();
  
  if (registrationState == "registered") {
    // Previously registered — go straight to lifevest mode
    Serial.println(COLOR_GREEN "✅ Device registered — entering Lifevest Mode" COLOR_RESET);
    inLifevestMode = true;
    currentState = STATE_LIFEVEST_MODE;
  } else {
    // Not registered — show registration screen
    registrationState = "unregistered";
    saveRegistrationState();
    Serial.println(COLOR_YELLOW "⚠️  Device not registered — entering Registration Mode" COLOR_RESET);
    Serial.printf(COLOR_CYAN "   Device ID:  %s\n" COLOR_RESET, DEVICE_ID);
    Serial.printf(COLOR_CYAN "   Device Key: %s\n" COLOR_RESET, DEVICE_KEY);
    inLifevestMode = false;
    currentState = STATE_REGISTRATION;
  }
  
  updateDisplay();
  
  lastDisplayUpdate = millis();
  nextTelemetryMs = millis() + TELEMETRY_CHECK_INTERVAL_MS;
  lastGpsUpdateMs = millis();
  
  Serial.println(COLOR_GREEN "\n✅ Setup complete" COLOR_RESET);
  
  Serial.printf(COLOR_CYAN "🔘 [TEST] Initial button state (PIN %d): %s\n" COLOR_RESET, 
                SOS_BUTTON_PIN, 
                digitalRead(SOS_BUTTON_PIN) == HIGH ? "HIGH (not pressed)" : "LOW (pressed)");
}

// -------- Loop --------
void loop() {
  uint32_t now = millis();

  // ⚡ ALWAYS FIRST: keep buttons responsive regardless of any blocking work below
  processButton();
  heltec_loop();

  gpsTask();
  handleGSM(now);  // ✅ Non-blocking GSM state machine
  loraTask();
  
  // ═══════════════════════════════════════════════════
  // 🔐 REGISTRATION MODE — block normal operation until registered
  //    BUT still allow SOS to work for unregistered devices!
  // ═══════════════════════════════════════════════════
  if (currentState == STATE_REGISTRATION) {
    // Just wait — receiver will send REGISTRATION_CONFIRMED via LoRa
    // when admin registers this device on the web portal.
    // loraTask() above already listens for incoming commands.
    
    // Update display periodically
    if (now - lastDisplayUpdate >= DISPLAY_REFRESH_MS) {
      lastDisplayUpdate = now;
      updateDisplay();
    }

    // ✅ EVEN UNREGISTERED: SOS broadcasting must still work!
    if (emergencyModeActive) {
      if (now - lastSOSBroadcastMs >= SOS_BROADCAST_INTERVAL) {
        lastSOSBroadcastMs = now;
        sendSOSAlert();
        emergencySendCount++;
        
        // Non-blocking LED flash
        digitalWrite(LIFEVEST_LED, HIGH);
        delayMicroseconds(50000);
        digitalWrite(LIFEVEST_LED, LOW);
      }
      
      // Quick LED flash every second
      static uint32_t lastBlinkMsReg = 0;
      if (now - lastBlinkMsReg >= 1000) {
        lastBlinkMsReg = now;
        digitalWrite(LIFEVEST_LED, HIGH);
        delayMicroseconds(30000);
        digitalWrite(LIFEVEST_LED, LOW);
        buzzerBeepNonBlocking(80);
      }
    }

    // ✅ Magnetometer reading during registration (for SOS detection)
    if (now - lastMagReadMs >= MAG_READ_INTERVAL_MS) {
      lastMagReadMs = now;
      readMagnetometer();
    }

    // ✅ GSM fallback during registration (for emergency SMS)
    if (commMode == COMM_GSM_FALLBACK && emergencyModeActive) {
      sendGsmFallbackPacket();
    }

    // ✅ Deferred telemetry for SOS reset
    if (pendingSendTelemetry) {
      pendingSendTelemetry = false;
      sendTelemetryCompressed();
    }
    
    return;  // Skip normal telemetry/geofence operation until registered
  }

  // ✅ Deferred telemetry send — safely outside loraTask() stack
  if (pendingSendTelemetry) {
    pendingSendTelemetry = false;
    Serial.println(COLOR_GREEN "📡 [DEFERRED] Sending telemetry with em=0..." COLOR_RESET);
    sendTelemetryCompressed();
  }

  // ✅ GSM FALLBACK: If LoRa is down, send emergency data via GSM (throttled)
  if (commMode == COMM_GSM_FALLBACK) {
    sendGsmFallbackPacket();  // Internal throttle: 60 s, only on SOS/state change
  }
  
  // SOS Broadcasting
  if (emergencyModeActive) {
    if (now - lastSOSBroadcastMs >= SOS_BROADCAST_INTERVAL) {
      lastSOSBroadcastMs = now;
      sendSOSAlert();
      emergencySendCount++;
      
      // Non-blocking LED flash
      digitalWrite(LIFEVEST_LED, HIGH);
      delayMicroseconds(50000);
      digitalWrite(LIFEVEST_LED, LOW);
    }
    
    // Quick LED flash every second — NON-BLOCKING to keep LoRa RX alive
    static uint32_t lastBlinkMs = 0;
    if (now - lastBlinkMs >= 1000) {
      lastBlinkMs = now;
      digitalWrite(LIFEVEST_LED, HIGH);
      delayMicroseconds(30000);  // 30ms flash
      digitalWrite(LIFEVEST_LED, LOW);
      buzzerBeepNonBlocking(80);  // ✅ Non-blocking beep — doesn't stall LoRa RX
    }
  }
  
  // ✅ Update battery monitoring
  updateBatteryState();
  
  // ✅ Health monitoring
  updateSystemHealth();
  
  // ✅ SYSTEM STATUS REPORT (every 5 seconds)
  static uint32_t lastStatusReportMs = 0;
  if (now - lastStatusReportMs >= 5000) {
    lastStatusReportMs = now;
    
    // ✅ Check GPS data reception rate
    uint32_t charsReceivedThisPeriod = gpsCharsReceived - lastGpsCharsCount;
    lastGpsCharsCount = gpsCharsReceived;
    gpsModuleResponding = (charsReceivedThisPeriod > 0);
    
    Serial.println(COLOR_CYAN "\n╔═══════════════ SYSTEM STATUS ═══════════════╗" COLOR_RESET);
    
    // GPS Status with character reception
    Serial.print(COLOR_YELLOW "📍 GPS: " COLOR_RESET);
    if (gpsValid) {
      Serial.printf(COLOR_GREEN "VALID | %.6f, %.6f | %d sats | SNR: %d | %lu chars/5s\n" COLOR_RESET,
                    gpsLat, gpsLng, gpsSatelliteCount, gpsAverageSNR, charsReceivedThisPeriod);
    } else if (gpsModuleResponding) {
      Serial.printf(COLOR_YELLOW "NO FIX | %d sats | %s | RX: %lu chars/5s\n" COLOR_RESET,
                    gpsSatelliteCount, gpsFixStatus.c_str(), charsReceivedThisPeriod);
    } else {
      Serial.printf(COLOR_RED "OFFLINE | No data received | Check wiring!\n" COLOR_RESET);
    }
    
    // GSM Status with clearer registration info
    Serial.print(COLOR_YELLOW "📶 GSM: " COLOR_RESET);
    String regStatusText = "";
    bool canSendSMS = false;
    
    switch(networkRegistration) {
      case 0: regStatusText = "NOT_REG"; break;
      case 1: regStatusText = "HOME"; canSendSMS = true; break;
      case 2: regStatusText = "SEARCHING"; break;
      case 3: regStatusText = "DENIED"; break;
      case 5: regStatusText = "ROAMING"; canSendSMS = true; break;
      default: regStatusText = "UNKNOWN"; break;
    }
    
    // GSM status display (load test removed)
    if (gsmCSQ >= 0 && gsmCSQ < 99) {
      if (canSendSMS) {
        Serial.printf(COLOR_GREEN "Sig:%d (%s) | Net:%s ✅ | SIM:%s\n" COLOR_RESET,
                      gsmCSQ, csqToDbm(gsmCSQ).c_str(), regStatusText.c_str(), simStatus.c_str());
      } else {
        Serial.printf(COLOR_YELLOW "Sig:%d (%s) | Net:%s ❌ | SIM:%s\n" COLOR_RESET,
                      gsmCSQ, csqToDbm(gsmCSQ).c_str(), regStatusText.c_str(), simStatus.c_str());
      }
    } else {
      Serial.printf(COLOR_RED "NO SIGNAL | Net:%s | SIM:%s\n" COLOR_RESET,
                    regStatusText.c_str(), simStatus.c_str());
    }
    
    // Magnetometer Status
    Serial.print(COLOR_YELLOW "🧭 MAG: " COLOR_RESET);
    if (magDataValid) {
      Serial.printf(COLOR_GREEN "X:%d Y:%d Z:%d | Dir: %s | Orient: %s\n" COLOR_RESET,
                    magX, magY, magZ, getDirection(magX, magY).c_str(), getOrientation(magZ).c_str());
    } else {
      Serial.println(COLOR_RED "NO DATA" COLOR_RESET);
    }
    
    // LoRa Status
    Serial.print(COLOR_YELLOW "📡 LoRa: " COLOR_RESET);
    if (loraInitialized) {
      Serial.printf(COLOR_GREEN "READY | Sent: %lu | Skipped: %lu | Last: %s\n" COLOR_RESET,
                    packetsSentCount, packetsSkippedCount, lastLoraStatus.c_str());
      Serial.printf(COLOR_CYAN "         RSSI: %ddBm (%s) | SNR: %.1fdB | ACK fails: %d\n" COLOR_RESET,
                    lastReceivedRSSI, getRSSILevelStr(currentRSSILevel).c_str(),
                    lastReceivedSNR, ackConsecFails);
      Serial.printf(COLOR_CYAN "         TDMA: Slot %d/%d | Cycle: %lums\n" COLOR_RESET,
                    DEVICE_ID_NUM, TDMA_TOTAL_SLOTS, millis() % TDMA_CYCLE_MS);
    } else {
      Serial.println(COLOR_RED "NOT INITIALIZED" COLOR_RESET);
    }
    
    // Battery Status
    Serial.printf(COLOR_YELLOW "🔋 BAT: " COLOR_RESET);
    Serial.printf(COLOR_GREEN "%.2fV | %d%% | %s\n" COLOR_RESET,
                  filteredVoltage, displayedBatteryPercent, isCharging ? "CHARGING" : "DISCHARGING");
    
    // Mode Status
    Serial.printf(COLOR_YELLOW "🎯 MODE: " COLOR_RESET);
    if (emergencyModeActive) {
      Serial.printf(COLOR_RED "SOS ACTIVE | Count: %lu\n" COLOR_RESET, emergencySendCount);
    } else if (inLifevestMode) {
      Serial.println(COLOR_GREEN "LIFEVEST OPERATIONAL" COLOR_RESET);
    } else {
      Serial.println(COLOR_GRAY "STANDBY" COLOR_RESET);
    }

    // ── Comm Mode ───────────────────────────────────────────────────────────
    Serial.print(COLOR_YELLOW "📡 COMM: " COLOR_RESET);
    if (commMode == COMM_LORA_PRIMARY) {
      Serial.printf(COLOR_GREEN "LORA_PRIMARY | Fails:%u | Successes:%u\n" COLOR_RESET,
                    loraConsecFails, loraConsecSuccess);
    } else {
      Serial.printf(COLOR_RED "GSM_FALLBACK | LoRa silent for %lus | GSM sends:%lums ago\n" COLOR_RESET,
                    (millis() - lastLoraSuccessMs) / 1000,
                    (millis() - lastGsmFallbackMs));
    }
    
    Serial.println(COLOR_CYAN "╚═══════════════════════════════════════════════╝\n" COLOR_RESET);
  }
  
  // ✅ Magnetometer reading
  if (now - lastMagReadMs >= MAG_READ_INTERVAL_MS) {
    lastMagReadMs = now;
    readMagnetometer();
  }
  
  // ✅ Display update
  if (now - lastDisplayUpdate >= DISPLAY_REFRESH_MS) {
    lastDisplayUpdate = now;
    updateDisplay();
  }
  
  // ✅ Telemetry: Check every 1s, but only send on change + TDMA slot
  if (inLifevestMode && !emergencyModeActive && now >= nextTelemetryMs) {
    // ✅ TDMA: Only send during this device's allocated time slot
    if (isMyTDMASlot()) {
      sendTelemetryCompressed();  // Has internal change detection + ACK wait
    } else {
      // Not our slot — skip but don't penalize
      static uint32_t lastTdmaSkipLog = 0;
      if (now - lastTdmaSkipLog >= 5000) {
        lastTdmaSkipLog = now;
        uint32_t cyclePos = now % TDMA_CYCLE_MS;
        uint32_t myStart = (DEVICE_ID_NUM - 1) * TDMA_SLOT_DURATION_MS;
        Serial.printf(COLOR_GRAY "⏳ [TDMA] Not my slot (cycle=%lums, mySlot=%lu-%lums)\n" COLOR_RESET,
                      cyclePos, myStart, myStart + TDMA_SLOT_DURATION_MS);
      }
    }
    nextTelemetryMs = now + TELEMETRY_CHECK_INTERVAL_MS;
  }
  
  // ✅ GEOFENCE BREACH CHECK - Only send when state changes
  if (inLifevestMode && now - lastGeofenceCheckMs >= GEOFENCE_CHECK_INTERVAL) {
    lastGeofenceCheckMs = now;
    
    if (geofenceBreached != lastGeofenceState) {
      lastGeofenceState = geofenceBreached;
      
      if (geofenceBreached) {
        Serial.println(COLOR_YELLOW "⚠️ GEOFENCE BREACH DETECTED!" COLOR_RESET);
        sendGeofenceBreach();
        geofenceBreachStartTime = now;
      } else {
        Serial.println(COLOR_GREEN "✅ Back inside geofence" COLOR_RESET);
        sendTelemetryCompressed();  // Send update to clear breach
      }
    }
  }
  
  // ✅ NON-BLOCKING: Minimal yield for system tasks (no delay needed)
}
