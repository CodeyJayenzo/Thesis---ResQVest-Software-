// 🗜️ MINIZ DECOMPRESSION RECEIVER
// Receives Miniz-compressed packets from main.cpp and decompresses them
//
// ═══════════════════════════════════════════════════════════════════════════
// ⚡ NON-BLOCKING COOPERATIVE MULTITASKING ARCHITECTURE
// ═══════════════════════════════════════════════════════════════════════════
// 
// This firmware implements TRUE PARALLEL EXECUTION on single-core ESP32 using
// cooperative multitasking. All subsystems run simultaneously without blocking.
//
// 🎯 DESIGN PRINCIPLES:
//   ✅ ZERO delay() calls in main loop operation
//   ✅ ZERO while() loops waiting for serial data
//   ✅ ONE character read per loop iteration per UART
//   ✅ State machines with millis() timing for all sequential operations
//   ✅ Continuous GPS parsing even during GSM operations
//   ✅ WebSocket stays connected during GPS/GSM operations
//   ✅ LoRa packets received without drops
//
// 📡 SUBSYSTEMS (All Non-Blocking):
//   • handleGPS(now)   - Parse GPS NMEA data (1 char/iteration)
//   • handleGSM(now)   - GSM state machine (AT command cycle)
//   • ws.poll()        - WebSocket message polling
//   • receiveAndDecompress() - LoRa packet reception
//
// ⏱️ TIMING:
//   • GPS debug output: Every 1 second
//   • GSM AT cycle: Every 10 seconds (2s timeout per command)
//   • WebSocket upload: Every 30 seconds
//   • Display refresh: Every 100ms
//
// ⚠️ KNOWN LIMITATIONS:
//   • sendSMSCommand() IS BLOCKING (~5-30s) but only called during emergencies
//   • WiFi.reconnect() blocks briefly but happens rarely
//   • Display transitions use heltec_delay() (acceptable for UX)
//
// 🔧 DEBUGGING:
//   • Color-coded serial output shows parallel execution
//   • GPS: Cyan (location, satellites, HDOP every 1s)
//   • GSM: Cyan/Green (commands sent, responses parsed)
//   • GSM Status: Magenta (SIM status after each cycle)
//
// ═══════════════════════════════════════════════════════════════════════════

#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoWebsockets.h>
#include <ArduinoJson.h>
#include <heltec_unofficial.h>
#include <TinyGPS++.h>
#include <SPI.h>
#include <time.h>
#include <Preferences.h>

// 🗜️ Miniz 3.1.0 decompression (already in Heltec library)
#include "miniz.h"

extern SX1262 radio;
using namespace websockets;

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
static const char* DEVICE_ID = "Receiver01";
static const char* DEVICE_KEY = "Password123";

// ✅ MATCH LIFEVEST LoRa Settings
static const float  LORA_FREQUENCY         = 915.0f;
static const float  LORA_BANDWIDTH         = 125.0f;  // 125 kHz — must match LIFE
static const int    LORA_SPREADING_FACTOR  = 7;        // SF8: ~4x faster than SF10, still 3-4km — must match LIFE
static const int    LORA_POWER             = 21;
static const int    LORA_CODING_RATE       = 5;        // CR5 — must match LIFE
static const uint16_t LORA_PREAMBLE_LENGTH = 8;        // Must match LIFE
static const uint8_t  LORA_SYNC_WORD       = 0x14;

static const size_t MAX_PACKET_SIZE = 255;

// ✅ Configuration Storage
Preferences preferences;
// WebServer and DNSServer REMOVED — ESP-Touch only (no web portal)

bool wifiConfigured = false;
bool deviceRegistered = false;

// ✅ Registration state machine: wifi_unconfigured → wifi_connected → unregistered → registered
String registrationState = "wifi_unconfigured"; // Persisted in NVS

String saved_ssid = "";
String saved_password = "";
String saved_device_id = "";
String saved_device_key = "";

// ✅ WiFi & WebSocket Configuration
const char* WS_SERVER = "192.168.137.1";
const int WS_PORT = 8765;
static const char* WS_PATH = "/ws";

WebsocketsClient ws;
bool wsConnected = false;
uint32_t lastWsTry = 0;

// GPS (UART2)
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD      = 9600;    // Initial baud (PMTK uses this)
static const int GPS_BAUD_FAST = 115200;  // ⚡ Switch to this after PMTK config

// GSM (UART1)
static const int GSM_RX_PIN = 19;
static const int GSM_TX_PIN = 20;
static const int GSM_RESET_PIN = 21;

// Vibrator Pin
static const int VIBRATOR_PIN = 4;

TinyGPSPlus gps;
bool gpsValid = false;
double gpsLat = 0.0, gpsLng = 0.0;
String gpsFixStatus = "No Fix";

// ✅ NON-BLOCKING GSM STATE MACHINE
enum GSMState {
  GSM_IDLE,
  GSM_WAIT_CNUM,
  GSM_WAIT_CSQ,
  GSM_WAIT_CREG,
  GSM_WAIT_CPIN
};

GSMState gsmState = GSM_IDLE;
uint32_t gsmStateStartMs = 0;
const uint32_t GSM_RESPONSE_TIMEOUT = 2000;  // 2 second timeout per command
uint32_t lastGsmCycleMs = 0;
const uint32_t GSM_CYCLE_INTERVAL = 30000;  // ⚡ Was 10s — full GSM poll every 30s
uint32_t lastGsmDebugMs = 0;

String gsmNumber = "N/A";
int gsmCSQ = -1;
String gsmLine;
bool gsmBusy = false;  // Pause polling during SMS

// ✅ PART 2: SIM Status Tracking
String simStatus = "UNKNOWN";  // OK, NO_SIGNAL, NOT_REGISTERED, NO_SIM, ERROR
int networkRegistration = -1;  // 0=not searching, 1=registered, 2=searching, 3=denied, 5=roaming
bool simReady = false;
String smscNumber = "";  // SMS Service Center - if empty, cannot send SMS
bool smsCapable = false;  // TRUE only if SMSC is configured

uint32_t gsmInitTime = 0;

// ✅ SOS ALERT HANDLING
struct SOSAlert {
  String deviceID;
  double latitude;
  double longitude;
  String gpsStatus;
  int batteryPercent;
  String phone;
  uint32_t timestamp;
  bool active;
};

SOSAlert currentSOS;
bool sosInProgress = false;

// ✅ SMS COMMAND QUEUE
struct SMSCommand {
  String phoneNumber;
  String message;
  bool sent;
};

#define MAX_SMS_QUEUE 10
SMSCommand smsQueue[MAX_SMS_QUEUE];
int smsQueueHead = 0;
int smsQueueTail = 0;

bool loraInitialized = false;  // set true by loraInit() on success

// ✅ GEOFENCE BREACH VIBRATION TRACKING
bool geofenceBreachActive = false;
String breachDeviceID = "";
uint32_t lastVibrateMs = 0;
static const uint32_t VIBRATE_INTERVAL_MS = 3000;  // Vibrate every 3 seconds

// ✅ LORA COMMAND RETRY QUEUE — resend reset_sos/false_alarm until LIFE acknowledges
struct PendingLoRaCmd {
  bool active = false;
  String targetId;
  String targetKey;
  String command;
  uint32_t lastSendMs = 0;
  uint8_t attempts = 0;
};
PendingLoRaCmd pendingCmd;
static const uint32_t LORA_CMD_RETRY_INTERVAL_MS = 3000;  // Retry every 3s — offset from LIFE's 5s TX to avoid collision
static const uint8_t  LORA_CMD_MAX_RETRIES = 4;          // Keep trying for ~30 seconds

// Display
enum ScreenState {
  SCREEN_WIFI_SETUP = 0,
  SCREEN_DEVICE_SETUP = 1,
  SCREEN_CONNECTING = 2,
  SCREEN_LORA_STATUS = 3,
  SCREEN_SOS_ALERT = 4,  // ✅ NEW: Show SOS alerts from any device
};

ScreenState currentState = SCREEN_WIFI_SETUP;
const uint8_t TOTAL_SCREENS = 4;
bool displayOn = true;
uint32_t lastDisplayUpdate = 0;
bool isTransitioning = false;
static const uint32_t DISPLAY_REFRESH_MS = 500;
static const uint32_t UPLOAD_INTERVAL_MS = 10000;  // ⚡ 10s receiver status upload — faster online/offline detection
uint32_t lastUploadMs = 0;

// LoRa Stats
volatile bool loraRxFlag = false;
uint32_t packetsReceived = 0;
uint32_t packetsForwarded = 0;
int lastLoraRSSI = 0;
float lastLoraSNR = 0.0f;

// 🗜️ DECOMPRESSION STATISTICS
uint32_t lastOriginalSize = 0;
uint32_t lastCompressedSize = 0;
uint32_t totalDecompressionTime = 0;
uint32_t decompressionCount = 0;

// ========================================================================
// ✅ PART 3 ADDITIONS: GPS HEALTH MONITORING & SATELLITE TRACKING
// ========================================================================

// GPS Health Monitoring
static const uint32_t GPS_FAILURE_TIMEOUT_MS = 5000;  // 5 seconds no data = failure
uint32_t lastGpsDataReceivedMs = 0;
bool gpsHealthy = false;
bool showGpsError = false;

// GPS Satellite Tracking Structure
struct GPSSatelliteInfo {
  int prn;
  int snr;  // Signal-to-Noise Ratio
  bool tracked;
};

#define MAX_GPS_SATELLITES 16
GPSSatelliteInfo gpsSatellites[MAX_GPS_SATELLITES];
int gpsSatelliteCount = 0;
int gpsAverageSNR = 0;
int gpsFixQuality = 0;  // 0=No Fix, 1=GPS, 2=DGPS

// -------- Forward Declarations --------
void handleGPS(uint32_t now);
void handleGSM(uint32_t now);
void loraInit();
void runSystemCheck();
void updateDisplay();
void slideTransition(uint8_t fromScreen, uint8_t toScreen);
void connectWS();
void uploadData();
String getTimestamp();
void IRAM_ATTR onDio1();
size_t minizDecompress(const uint8_t* input, size_t inputLen, uint8_t* output, size_t maxOutputLen);
void receiveAndDecompress();
void loadConfiguration();
void saveConfiguration();
void clearConfiguration();
void clearRegistrationOnly();
void startESPTouch();
void checkDeviceRegistration();
void verifyDeviceWithServer();
void drawScreenWiFiSetup(int offsetX);
void drawScreenDeviceSetup(int offsetX);
void drawScreenConnecting(int offsetX);
void drawScreen2(int offsetX);
void drawScreenSOSAlert(int offsetX);  // ✅ NEW: SOS alert display
void queueSMS(String phoneNumber, String message);
void processSMSQueue();
void broadcastReceiverPhone();

// ✅ PART 3: New function declarations
void checkGPSHealth();
void parseGPGSV(String sentence);
void parseGPGGA(String sentence);
void drawGPSErrorNotification();
// void drawBattery();
// int batteryPercent(float voltage);

// ✅ PART 4: TDMA/ACK/Priority/SMS-Parse declarations
void sendAck(String deviceId, int16_t rssi, float snr);
void checkIncomingSMS(uint32_t now);
void parseGsmFallbackSMS(String smsContent);
void processPacketBuffer();
void bufferPacket(String json, uint8_t priority);

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ PACKET PRIORITY BUFFER — Never block LoRa listening
// ═══════════════════════════════════════════════════════════════════════════
// Buffer incoming LoRa packets for separate WebSocket processing.
// Priority: 1=SOS, 2=Geofence, 3=Signal loss, 4=Normal tracking
#define PACKET_BUFFER_SIZE 16

struct BufferedPacket {
  String json;       // Full WebSocket JSON payload
  uint8_t priority;  // 1=highest, 4=lowest
  bool pending;      // true = not yet forwarded
  uint32_t rxTime;   // millis() when received
};

BufferedPacket packetBuffer[PACKET_BUFFER_SIZE];
int packetBufferCount = 0;
uint32_t lastBufferProcessMs = 0;
static const uint32_t BUFFER_PROCESS_INTERVAL_MS = 100;  // Process buffer every 100ms

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ INCOMING SMS CHECK — Parse GSM fallback messages from lifevests
// ═══════════════════════════════════════════════════════════════════════════
uint32_t lastSmsCheckMs = 0;
static const uint32_t SMS_CHECK_INTERVAL_MS = 10000;  // Check for SMS every 10s
bool smsCheckInProgress = false;
String smsCheckBuffer = "";
uint32_t smsCheckStartMs = 0;

// -------- Utility Functions --------
String getTimestamp() {
  unsigned long ms = millis();
  unsigned long seconds = ms / 1000;
  unsigned long minutes = seconds / 60;
  unsigned long hours = minutes / 60;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", hours % 24, minutes % 60, seconds % 60);
  return String(buf);
}

static String csqToDbm(int csq) {
  if (csq < 0 || csq > 31) return "No Sig";
  int dbm = (2 * csq) - 113;
  char buf[16];
  snprintf(buf, sizeof(buf), "%ddBm", dbm);
  return String(buf);
}

// -------- GPS Functions --------
// ✅ NON-BLOCKING: Parse GPS data (ONE char at a time)
void handleGPS(uint32_t now) {
  static uint32_t lastGpsDebug = 0;
  static uint32_t gpsCharsProcessed = 0;
  static uint32_t lastCharsProcessed = 0;
  static String nmeaSentence = "";
  static bool inSentence = false;
  
  // ✅ NON-BLOCKING: Read ONE character if available
  if (Serial2.available() > 0) {
    char c = Serial2.read();
    gpsCharsProcessed++;
    
    // Update health timestamp on ANY data received
    lastGpsDataReceivedMs = now;
    if (!gpsHealthy) gpsHealthy = true;
    
    // Parse NMEA sentences for satellite info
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
    
    // Simple character-by-character encoding
    if (gps.encode(c)) {
      // GPS sentence was successfully parsed
    }
  }
  
  // GPS Status Debug (every 1s with fix, every 10s without fix to reduce spam)
  static bool hadGpsFix = false;
  uint32_t gpsInterval = (gps.location.isValid() || hadGpsFix) ? 1000 : 10000;
  if (now - lastGpsDebug >= gpsInterval) {
    lastGpsDebug = now;
    
    Serial.printf(COLOR_CYAN "GPS: " COLOR_RESET);
    
    // Location
    if (gps.location.isValid()) {
      hadGpsFix = true;
      Serial.printf(COLOR_GREEN "%.6f,%.6f " COLOR_RESET, 
                    gps.location.lat(), gps.location.lng());
    } else {
      Serial.print(COLOR_RED "NO_FIX " COLOR_RESET);
    }
    
    // Satellites
    if (gpsSatelliteCount > 0) {
      Serial.printf(COLOR_GREEN "Sats:%d " COLOR_RESET, gpsSatelliteCount);
    } else if (gps.satellites.isValid()) {
      Serial.printf(COLOR_YELLOW "Sats:%d " COLOR_RESET, gps.satellites.value());
    } else {
      Serial.print(COLOR_YELLOW "Sats:? " COLOR_RESET);
    }
    
    // HDOP
    if (gps.hdop.isValid()) {
      Serial.printf(COLOR_GREEN "HDOP:%.1f " COLOR_RESET, gps.hdop.hdop());
    }
    
    // Chars/sec
    uint32_t newChars = gpsCharsProcessed - lastCharsProcessed;
    Serial.printf(COLOR_WHITE "%lu ch/s\n" COLOR_RESET, newChars);
    lastCharsProcessed = gpsCharsProcessed;
    
    // Warnings (only print once, not repeatedly)
    static bool noGpsWarned = false;
    static bool noSentenceWarned = false;
    if (gpsCharsProcessed < 10 && !noGpsWarned) {
      noGpsWarned = true;
      Serial.println(COLOR_RED "  ⚠️  NO GPS DATA!" COLOR_RESET);
    } else if (gps.passedChecksum() == 0 && gpsCharsProcessed >= 10 && !noSentenceWarned) {
      noSentenceWarned = true;
      Serial.println(COLOR_YELLOW "  ⚠️  No valid sentences yet" COLOR_RESET);
    }
    // Reset warnings if GPS becomes healthy
    if (gpsCharsProcessed >= 10) noGpsWarned = false;
    if (gps.passedChecksum() > 0) noSentenceWarned = false;
  }
  
  // ✅ THROTTLED: Update GPS status + health check only every 30 seconds
  // GPS char reading above still runs every loop (non-blocking, 1 char/iter)
  static uint32_t lastGpsStatusCheck = 0;
  if (now - lastGpsStatusCheck >= 30000) {
    lastGpsStatusCheck = now;

    // Update GPS status
    if (gps.location.isValid() && gps.location.age() < 2000) {
      gpsLat = gps.location.lat();
      gpsLng = gps.location.lng();
      gpsValid = true;
      
      // Set fix status based on fix quality
      if (gpsFixQuality == 2) {
        gpsFixStatus = "DGPS";
      } else if (gpsFixQuality == 1) {
        gpsFixStatus = "3DFix";
      } else if (gps.satellites.isValid()) {
        int numSats = gps.satellites.value();
        if (numSats >= 4) {
          gpsFixStatus = "3D Fix (" + String(numSats) + " sats)";
        } else if (numSats >= 3) {
          gpsFixStatus = "2D Fix (" + String(numSats) + " sats)";
        } else {
          gpsFixStatus = "Acquiring (" + String(numSats) + " sats)";
        }
      } else {
        gpsFixStatus = "3D Fix";
      }
    } else {
      gpsValid = false;
      
      if (gpsCharsProcessed < 10) {
        gpsFixStatus = "No Data";
      } else if (gps.passedChecksum() == 0) {
        gpsFixStatus = "No Sentences";
      } else if (gpsSatelliteCount > 0) {
        gpsFixStatus = "Waiting (" + String(gpsSatelliteCount) + " sats)";
      } else if (gps.satellites.isValid() && gps.satellites.value() > 0) {
        gpsFixStatus = "Waiting (" + String(gps.satellites.value()) + " sats)";
      } else {
        gpsFixStatus = "Searching";
      }
    }
    
    // Check GPS health (non-blocking)
    checkGPSHealth();
  }
}

// -------- GSM Functions --------
// ✅ NON-BLOCKING: Read and parse GSM responses (ONE char at a time)
void handleGSM(uint32_t now) {
  // Skip if GSM is busy sending SMS
  if (gsmBusy) {
    return;
  }
  
  // ✅ NON-BLOCKING: Read ONE character if available
  if (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      gsmLine.trim();
      if (gsmLine.length() > 0) {
        // Debug output for responses (show all AT responses, filter OK/empty)
        if (gsmLine.startsWith("+") || gsmLine.startsWith("AT") || 
            gsmLine.indexOf("ERROR") >= 0 || gsmLine == "READY") {
          Serial.print(COLOR_GREEN "GSM← " COLOR_RESET);
          Serial.println(gsmLine);
        }
        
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
          Serial.println(COLOR_CYAN "GSM→ AT+CSQ" COLOR_RESET);
        }
        // Parse signal quality
        else if (gsmLine.startsWith("+CSQ:")) {
          int commaPos = gsmLine.indexOf(',');
          if (commaPos > 0) {
            String csqStr = gsmLine.substring(6, commaPos);
            gsmCSQ = csqStr.toInt();
          }
          // ✅ Immediately advance to next command
          gsmState = GSM_WAIT_CREG;
          gsmStateStartMs = now;
          Serial1.println("AT+CREG?");
          Serial.println(COLOR_CYAN "GSM→ AT+CREG?" COLOR_RESET);
        }
        // Parse network registration
        else if (gsmLine.startsWith("+CREG:")) {
          int firstComma = gsmLine.indexOf(',');
          if (firstComma > 0) {
            String statStr = gsmLine.substring(firstComma + 1);
            networkRegistration = statStr.toInt();
          }
          // ✅ Eagerly update simStatus for reg failures — don't wait for +CSCA.
          // Prevents nr=0 / ss="OK" mismatch in telemetry packets sent mid-cycle.
          if      (networkRegistration == 0) simStatus = "NOT_REGISTERED";
          else if (networkRegistration == 3) simStatus = "DENIED";
          // ✅ Immediately advance to next command
          gsmState = GSM_WAIT_CPIN;
          gsmStateStartMs = now;
          Serial1.println("AT+CPIN?");
          Serial.println(COLOR_CYAN "GSM→ AT+CPIN?" COLOR_RESET);
        }
        // Parse SIM status
        else if (gsmLine.startsWith("+CPIN:")) {
          if (gsmLine.indexOf("READY") > 0) {
            simReady = true;
          } else {
            simReady = false;
          }
          // ✅ Cycle complete (CSCA/load check removed) - calculate and display status
          gsmState = GSM_IDLE;
          
          // Update overall SIM status (no load check)
          if (!simReady) {
            simStatus = "NO_SIM";
          } else if (gsmCSQ < 2 || gsmCSQ == 99) {
            simStatus = "NO_SIGNAL";
          } else if (networkRegistration == 3) {
            simStatus = "DENIED";
          } else if (networkRegistration != 1 && networkRegistration != 5) {
            simStatus = "NOT_REGISTERED";
          } else {
            simStatus = "OK";
          }
          
          Serial.print(COLOR_MAGENTA "GSM Status: " COLOR_RESET);
          Serial.printf(COLOR_MAGENTA "%s | Number: %s | Signal: %d | Reg: %d\n" COLOR_RESET,
                        simStatus.c_str(), gsmNumber.c_str(), gsmCSQ, networkRegistration);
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
        Serial.println(COLOR_YELLOW "GSM⏱ AT+CNUM timeout" COLOR_RESET);
        gsmState = GSM_WAIT_CSQ;
        gsmStateStartMs = now;
        Serial1.println("AT+CSQ");
        Serial.println(COLOR_CYAN "GSM→ AT+CSQ" COLOR_RESET);
      }
      break;
      
    case GSM_WAIT_CSQ:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        Serial.println(COLOR_YELLOW "GSM⏱ AT+CSQ timeout" COLOR_RESET);
        gsmState = GSM_WAIT_CREG;
        gsmStateStartMs = now;
        Serial1.println("AT+CREG?");
        Serial.println(COLOR_CYAN "GSM→ AT+CREG?" COLOR_RESET);
      }
      break;
      
    case GSM_WAIT_CREG:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        Serial.println(COLOR_YELLOW "GSM⏱ AT+CREG? timeout" COLOR_RESET);
        gsmState = GSM_WAIT_CPIN;
        gsmStateStartMs = now;
        Serial1.println("AT+CPIN?");
        Serial.println(COLOR_CYAN "GSM→ AT+CPIN?" COLOR_RESET);
      }
      break;
      
    case GSM_WAIT_CPIN:
      if (elapsed > GSM_RESPONSE_TIMEOUT) {
        Serial.println(COLOR_YELLOW "GSM⏱ AT+CPIN? timeout" COLOR_RESET);
        // ✅ Timeout - calculate status with what we have (no load check)
        gsmState = GSM_IDLE;
        
        if (!simReady) {
          simStatus = "NO_SIM";
        } else if (gsmCSQ < 2 || gsmCSQ == 99) {
          simStatus = "NO_SIGNAL";
        } else if (networkRegistration == 3) {
          simStatus = "DENIED";
        } else if (networkRegistration != 1 && networkRegistration != 5) {
          simStatus = "NOT_REGISTERED";
        } else {
          simStatus = "OK";
        }
        
        Serial.printf(COLOR_YELLOW "GSM Timeout | Status: %s | Number: %s | Signal: %d | Reg: %d\n" COLOR_RESET,
                      simStatus.c_str(), gsmNumber.c_str(), gsmCSQ, networkRegistration);
      }
      break;
  }
}

// -------- Display Functions --------
void drawScreenWiFiSetup(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "WiFi Setup");
  display.drawLine(0, 12, 128, 12);
  
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.setFont(ArialMT_Plain_16);
  display.drawString(64, 20, "No WiFi");
  
  display.setFont(ArialMT_Plain_10);
  display.drawString(64, 38, "Use ESP-Touch app");
  display.drawString(64, 50, "to connect WiFi");
}

void drawScreenDeviceSetup(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "-- Receiver Setup --");
  display.drawLine(0, 12, 128, 12);
  
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  
  if (WiFi.status() == WL_CONNECTED) {
    display.drawString(0, 16, "ID:  " + String(DEVICE_ID));
    display.drawString(0, 28, "Key: " + String(DEVICE_KEY));
    display.setTextAlignment(TEXT_ALIGN_CENTER);
    display.drawString(64, 42, "Waiting for admin");
    display.drawString(64, 54, "registration...");
  } else {
    display.setTextAlignment(TEXT_ALIGN_CENTER);
    display.drawString(64, 30, "WiFi: Connecting...");
  }
}

void drawScreenConnecting(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "System Check");
  display.drawLine(0, 12, 128, 12);
  
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  
  // WiFi status — show SSID
  String wifiStatus = WiFi.status() == WL_CONNECTED ? saved_ssid : "Connecting...";
  if (wifiStatus.length() > 16) wifiStatus = wifiStatus.substring(0, 16);
  display.drawString(0, 18, "WiFi: " + wifiStatus);
  
  // WebSocket status
  String wsStatus = wsConnected ? "Connected" : "Connecting...";
  display.drawString(0, 30, "Server: " + wsStatus);
  
  // LoRa status
  display.drawString(0, 42, "LoRa: Ready");
  
  // Device status
  String devStatus = deviceRegistered ? "Registered" : "Pending...";
  display.drawString(0, 54, "Device: " + devStatus);
  
  // ✅ PART 3: Draw GPS error notification if present
  drawGPSErrorNotification();
}

void drawScreen2(int offsetX) {
  // Title bar
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "Receiver Status");
  display.drawLine(0, 12, 128, 12);
  
  // Content - left aligned for better readability
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  
  // System status
  String wifiIcon = WiFi.status() == WL_CONNECTED ? "+" : "x";
  String wsIcon = wsConnected ? "+" : "x";
  
  display.drawString(0, 18, wifiIcon + " WiFi: " + String(WiFi.status() == WL_CONNECTED ? "OK" : "OFF"));
  display.drawString(0, 30, wsIcon + " Server: " + String(wsConnected ? "OK" : "OFF"));
  
  // ✅ PART 3: GPS status with satellites
  String gpsIcon = gpsValid ? "+" : "x";
  String gpsStatus = gpsFixStatus;
  if (gpsSatelliteCount > 0) {
    gpsStatus = String(gpsSatelliteCount) + " sats";
    if (gpsAverageSNR > 0) {
      gpsStatus += " " + String(gpsAverageSNR) + "dB";
    }
  }
  display.drawString(0, 42, gpsIcon + " GPS: " + gpsStatus);
  
  // SIM status + LoRa packets (compact combined line)
  String loadLine = "SIM:";
  if (simStatus == "OK") {
    loadLine += "OK";
  } else if (simStatus == "NO_SIM") {
    loadLine += "NO SIM";
  } else {
    loadLine += simStatus;  // NO_SIGNAL, DENIED, etc.
  }
  loadLine += " L:" + String(packetsReceived);
  display.drawString(0, 54, loadLine);
  
  // ✅ PART 3: Draw GPS error notification if present
  drawGPSErrorNotification();
}

void drawScreenSOSAlert(int offsetX) {
  // ✅ SOS ALERT SCREEN - Shows emergency from ANY device
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  
  // Flashing title
  if ((millis() / 500) % 2 == 0) {
    display.setFont(ArialMT_Plain_16);
    display.drawString(64, 0, "SOS ALERT!");
  }
  
  display.setFont(ArialMT_Plain_10);
  display.drawLine(0, 18, 128, 18);
  
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  
  if (currentSOS.active) {
    // Show device ID
    display.drawString(0, 22, "Dev: " + currentSOS.deviceID);
    
    // ✅ PART 3: Show GPS status instead of coordinates
    display.drawString(0, 34, "GPS: " + currentSOS.gpsStatus);
    
    // Show battery
    display.drawString(0, 46, "Bat: " + String(currentSOS.batteryPercent) + "%");
    
    // Duration
    uint32_t duration = (millis() - currentSOS.timestamp) / 1000;
    display.drawString(0, 58, "Duration: " + String(duration) + "s");
  } else {
    display.setTextAlignment(TEXT_ALIGN_CENTER);
    display.drawString(64, 35, "No active alerts");
  }
  
  // ✅ PART 3: Draw GPS error notification if present
  drawGPSErrorNotification();
}

void slideTransition(uint8_t fromScreen, uint8_t toScreen) {
  // Skip transition - just update directly
  isTransitioning = false;
}

void updateDisplay() {
  if (!displayOn) {
    display.clear();
    display.display();
    return;
  }
  
  // Display update logging removed to reduce serial spam
  
  display.clear();
  
  switch (currentState) {
    case SCREEN_WIFI_SETUP:
      drawScreenWiFiSetup(0);
      break;
    case SCREEN_DEVICE_SETUP:
      drawScreenDeviceSetup(0);
      break;
    case SCREEN_CONNECTING:
      drawScreenConnecting(0);
      break;
    case SCREEN_LORA_STATUS:
      drawScreen2(0);
      break;
    case SCREEN_SOS_ALERT:  // ✅ NEW: SOS alert screen
      drawScreenSOSAlert(0);
      break;
    default:
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 28, "Unknown State: " + String(currentState));
      break;
  }
  
  display.display();
}

// -------- LoRa Functions --------
void IRAM_ATTR onDio1() {
  loraRxFlag = true;
}

void loraInit() {
  Serial.println(COLOR_CYAN "📡 [LoRa] Initializing Miniz decompression receiver..." COLOR_RESET);
  
  int state = radio.begin();
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf(COLOR_RED "❌ [LoRa] Init failed: %d\n" COLOR_RESET, state);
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

  Serial.println(COLOR_GREEN "╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_GREEN "║  ✅ MINIZ DECOMPRESSION RECEIVER       ║" COLOR_RESET);
  Serial.println(COLOR_GREEN "╠════════════════════════════════════════╣" COLOR_RESET);
  Serial.printf(COLOR_WHITE "║  Frequency:    %.1f MHz              ║\n" COLOR_RESET, LORA_FREQUENCY);
  Serial.printf(COLOR_WHITE "║  SF:           %d                     ║\n" COLOR_RESET, LORA_SPREADING_FACTOR);
  Serial.printf(COLOR_WHITE "║  Bandwidth:    %.0f kHz              ║\n" COLOR_RESET, LORA_BANDWIDTH);
  Serial.println(COLOR_CYAN "║  🗜️  Using Miniz 3.1.0 Decompress     ║" COLOR_RESET);
  Serial.println(COLOR_GREEN "╚════════════════════════════════════════╝" COLOR_RESET);
}

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ ACK PROTOCOL — Send acknowledgment to lifevest after receiving packet
// ═══════════════════════════════════════════════════════════════════════════
void sendAck(String deviceId, int16_t rssi, float snr) {
  JsonDocument ack;
  ack["type"] = "ack";
  ack["to"] = deviceId;
  ack["from"] = DEVICE_ID;
  ack["rssi"] = rssi;         // RSSI we measured on the received packet
  ack["snr"]  = serialized(String(snr, 1));
  
  String ackJson;
  serializeJson(ack, ackJson);
  
  // Brief TX then immediately back to RX
  int txState = radio.transmit((uint8_t*)ackJson.c_str(), ackJson.length());
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  
  if (txState == RADIOLIB_ERR_NONE) {
    Serial.printf(COLOR_GREEN "✅ [ACK] Sent to %s (RSSI=%d SNR=%.1f)\n" COLOR_RESET,
                  deviceId.c_str(), rssi, snr);
  } else {
    Serial.printf(COLOR_RED "❌ [ACK] Failed to %s: %d\n" COLOR_RESET, deviceId.c_str(), txState);
  }
}

// ═══════════════════════════════════════════════════════════════════════════
// ⚡ PACKET PRIORITY BUFFER IMPLEMENTATION
// ═══════════════════════════════════════════════════════════════════════════
// Assigns priority: 1=SOS Active, 2=Geofence breach, 3=Lost signal, 4=Normal
uint8_t classifyPacketPriority(JsonDocument& doc) {
  bool emergency = doc["em"].as<int>() == 1;
  String type = doc["type"] | "telemetry";
  bool geofence = doc["gb"].as<int>() == 1;
  String sosStatus = doc["so"] | "";
  String commMode = doc["cm"] | "L";
  
  if (type == "sos_alert" || emergency) return 1;  // 🚨 SOS Active
  if (type == "geofence_breach" || geofence || sosStatus == "Geofence") return 2;  // ⚠️ Geofence
  if (commMode == "G") return 3;  // 📡 Signal lost (GSM fallback)
  return 4;  // ✅ Normal tracking
}

void bufferPacket(String json, uint8_t priority) {
  // Find empty slot or lowest-priority slot to overwrite
  int targetSlot = -1;
  uint8_t lowestPriority = 0;  // lower number = higher priority
  
  // First: find an empty slot
  for (int i = 0; i < PACKET_BUFFER_SIZE; i++) {
    if (!packetBuffer[i].pending) {
      targetSlot = i;
      break;
    }
  }
  
  // If buffer full: evict the lowest priority (highest number) packet
  if (targetSlot == -1) {
    for (int i = 0; i < PACKET_BUFFER_SIZE; i++) {
      if (packetBuffer[i].priority > lowestPriority) {
        lowestPriority = packetBuffer[i].priority;
        targetSlot = i;
      }
    }
    // Don't evict if incoming packet is lower priority than all buffered
    if (priority >= lowestPriority) {
      Serial.println(COLOR_YELLOW "⚠️ [BUFFER] Full — dropping lower-priority packet" COLOR_RESET);
      return;
    }
  }
  
  if (targetSlot >= 0) {
    packetBuffer[targetSlot].json = json;
    packetBuffer[targetSlot].priority = priority;
    packetBuffer[targetSlot].pending = true;
    packetBuffer[targetSlot].rxTime = millis();
    packetBufferCount++;
    Serial.printf(COLOR_CYAN "📦 [BUFFER] Queued priority %d packet (slot %d, total %d)\n" COLOR_RESET,
                  priority, targetSlot, packetBufferCount);
  }
}

// Process buffer: send highest-priority packets first via WebSocket
void processPacketBuffer() {
  if (!wsConnected) return;
  
  uint32_t now = millis();
  if (now - lastBufferProcessMs < BUFFER_PROCESS_INTERVAL_MS) return;
  lastBufferProcessMs = now;
  
  // Find highest priority pending packet
  int bestSlot = -1;
  uint8_t bestPriority = 255;
  
  for (int i = 0; i < PACKET_BUFFER_SIZE; i++) {
    if (packetBuffer[i].pending && packetBuffer[i].priority < bestPriority) {
      bestPriority = packetBuffer[i].priority;
      bestSlot = i;
    }
  }
  
  if (bestSlot >= 0) {
    ws.send(packetBuffer[bestSlot].json);
    packetBuffer[bestSlot].pending = false;
    packetBufferCount--;
    
    if (bestPriority <= 2) {
      Serial.printf(COLOR_RED "🚨 [BUFFER] Priority %d packet forwarded (emergency)\n" COLOR_RESET, bestPriority);
    } else {
      Serial.printf(COLOR_GREEN "✅ [BUFFER] Priority %d packet forwarded\n" COLOR_RESET, bestPriority);
    }
  }
}

// ═══════════════════════════════════════════════════════════════════════════
// 📱 INCOMING SMS PARSER — Detects GSM fallback from lifevests
// ═══════════════════════════════════════════════════════════════════════════
// When a lifevest loses LoRa and falls back to GSM, it sends a structured
// SMS to this receiver. We parse it and forward to backend via WebSocket.

void parseGsmFallbackSMS(String smsContent) {
  smsContent.trim();
  
  // Must start with SOS-FALLBACK
  if (!smsContent.startsWith("SOS-FALLBACK")) return;
  
  Serial.println(COLOR_RED "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_RED "║  📱 GSM FALLBACK SMS RECEIVED          ║" COLOR_RESET);
  Serial.println(COLOR_RED "╠════════════════════════════════════════╣" COLOR_RESET);
  
  // Parse key:value pairs line by line
  String deviceId = "unknown";
  double lat = 0.0, lon = 0.0;
  String sosStatus = "IDLE";
  int rssi = 0;
  int battery = 0;
  int csq = 0;
  uint32_t timestamp = 0;
  
  int lineStart = 0;
  for (int i = 0; i <= (int)smsContent.length(); i++) {
    if (i == (int)smsContent.length() || smsContent[i] == '\n') {
      String line = smsContent.substring(lineStart, i);
      line.trim();
      lineStart = i + 1;
      
      int colonIdx = line.indexOf(':');
      if (colonIdx < 0) continue;
      
      String key = line.substring(0, colonIdx);
      String val = line.substring(colonIdx + 1);
      key.trim(); val.trim();
      
      if (key == "ID")   deviceId = val;
      else if (key == "LAT")  lat = val.toDouble();
      else if (key == "LON")  lon = val.toDouble();
      else if (key == "SOS")  sosStatus = val;
      else if (key == "RSSI") rssi = val.toInt();
      else if (key == "BAT")  battery = val.toInt();
      else if (key == "CSQ")  csq = val.toInt();
      else if (key == "TIME") timestamp = val.toInt();
    }
  }
  
  Serial.printf(COLOR_WHITE "║  Device: %s\n" COLOR_RESET, deviceId.c_str());
  Serial.printf(COLOR_WHITE "║  Location: %.5f, %.5f\n" COLOR_RESET, lat, lon);
  Serial.printf(COLOR_WHITE "║  SOS: %s\n" COLOR_RESET, sosStatus.c_str());
  Serial.printf(COLOR_WHITE "║  RSSI: %d dBm\n" COLOR_RESET, rssi);
  Serial.printf(COLOR_WHITE "║  Battery: %d%%\n" COLOR_RESET, battery);
  Serial.println(COLOR_RED "╚════════════════════════════════════════╝\n" COLOR_RESET);
  
  // Forward to backend via WebSocket as gsm_fallback_telemetry
  if (wsConnected) {
    JsonDocument wsDoc;
    wsDoc["type"] = "gsm_fallback_telemetry";
    wsDoc["device_id"] = deviceId;
    wsDoc["comm_mode"] = "GSM";
    wsDoc["data"]["d"] = deviceId;
    wsDoc["data"]["em"] = (sosStatus == "ACTIVE") ? 1 : 0;
    wsDoc["data"]["so"] = (sosStatus == "ACTIVE") ? "Emergency" : "Idle";
    wsDoc["data"]["lt"] = serialized(String(lat, 5));
    wsDoc["data"]["ln"] = serialized(String(lon, 5));
    wsDoc["data"]["fx"] = (lat != 0.0 && lon != 0.0) ? "GPS Fix" : "No GPS";
    wsDoc["data"]["bp"] = battery;
    wsDoc["data"]["sg"] = csq;
    wsDoc["data"]["lrssi"] = rssi;
    wsDoc["data"]["cm"] = "G";  // GSM fallback mode
    wsDoc["data"]["gb"] = 0;
    wsDoc["rssi"] = 0;  // Not applicable for SMS
    wsDoc["snr"] = 0;
    wsDoc["timestamp"] = getTimestamp();
    
    String wsJson;
    serializeJson(wsDoc, wsJson);
    
    // Use priority buffer — GSM fallback is priority 3 unless SOS active
    uint8_t priority = (sosStatus == "ACTIVE") ? 1 : 3;
    bufferPacket(wsJson, priority);
    
    Serial.printf(COLOR_GREEN "✅ [GSM FALLBACK] Queued for WebSocket (priority %d)\n" COLOR_RESET, priority);
  }
}

// Non-blocking SMS check — reads AT+CMGL response one char at a time
void checkIncomingSMS(uint32_t now) {
  if (gsmBusy) return;  // Don't interfere with outgoing SMS
  
  // Start new check?
  if (!smsCheckInProgress && (now - lastSmsCheckMs >= SMS_CHECK_INTERVAL_MS)) {
    lastSmsCheckMs = now;
    smsCheckInProgress = true;
    smsCheckStartMs = now;
    smsCheckBuffer = "";
    Serial1.println("AT+CMGL=\"REC UNREAD\"");  // List unread SMS
    return;
  }
  
  // Reading response?
  if (smsCheckInProgress) {
    // Read available chars (non-blocking)
    while (Serial1.available()) {
      char c = Serial1.read();
      smsCheckBuffer += c;
    }
    
    // Timeout or complete response
    bool complete = (smsCheckBuffer.indexOf("OK") >= 0 || smsCheckBuffer.indexOf("ERROR") >= 0);
    bool timeout = (now - smsCheckStartMs > 3000);
    
    if (complete || timeout) {
      smsCheckInProgress = false;
      
      // Parse any SOS-FALLBACK messages found
      int fallbackIdx = smsCheckBuffer.indexOf("SOS-FALLBACK");
      while (fallbackIdx >= 0) {
        // Find the end of this SMS (next +CMGL or OK)
        int nextMsgIdx = smsCheckBuffer.indexOf("+CMGL:", fallbackIdx + 10);
        int okIdx = smsCheckBuffer.indexOf("OK", fallbackIdx + 10);
        int endIdx = (nextMsgIdx >= 0 && (okIdx < 0 || nextMsgIdx < okIdx)) ? nextMsgIdx : okIdx;
        if (endIdx < 0) endIdx = smsCheckBuffer.length();
        
        String smsBody = smsCheckBuffer.substring(fallbackIdx, endIdx);
        parseGsmFallbackSMS(smsBody);
        
        fallbackIdx = smsCheckBuffer.indexOf("SOS-FALLBACK", endIdx);
      }
      
      // Delete read messages to free SIM storage (non-blocking start)
      if (smsCheckBuffer.indexOf("+CMGL:") >= 0) {
        Serial1.println("AT+CMGD=1,1");  // Delete all read messages
        Serial.println(COLOR_GRAY "[SMS] Cleaning read messages from SIM storage" COLOR_RESET);
      }
    }
  }
}

// 🗜️ ========================================
// 🗜️ MINIZ 3.1.0 DECOMPRESSION WRAPPER
// 🗜️ ========================================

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

// 🗜️ ========================================
// 🗜️ RECEIVE AND DECOMPRESS (FIXED)
// 🗜️ ========================================
void receiveAndDecompress() {
  if (!loraRxFlag) return;
  
  loraRxFlag = false;
  
  uint8_t buffer[MAX_PACKET_SIZE];
  memset(buffer, 0, MAX_PACKET_SIZE);
  
  int state = radio.readData(buffer, MAX_PACKET_SIZE);
  
  if (state == RADIOLIB_ERR_NONE) {
    int len = radio.getPacketLength();
    lastLoraRSSI = radio.getRSSI();
    lastLoraSNR = radio.getSNR();
    
    packetsReceived++;
    
    // ═══════════════════════════════════════════════════
    // 🔐 DETECT PLAIN JSON (e.g. reg_check from lifevest)
    // Plain JSON starts with '{', binary packets don't
    // ═══════════════════════════════════════════════════
    if (len > 2 && buffer[0] == '{') {
      buffer[len] = '\0';
      String jsonStr = String((char*)buffer);
      jsonStr.trim();
      
      JsonDocument jDoc;
      if (!deserializeJson(jDoc, jsonStr)) {
        String msgType = jDoc["type"] | "";
        
        if (msgType == "reg_check") {
          // Lifevest is asking if it's registered — relay to server via WebSocket
          String devId = jDoc["device_id"] | "";
          String devKey = jDoc["device_key"] | "";
          
          Serial.printf(COLOR_CYAN "🔐 [REG_CHECK] Lifevest %s checking registration — relaying via WS\n" COLOR_RESET, devId.c_str());
          
          if (wsConnected) {
            // Forward the reg_check to server via WebSocket
            JsonDocument wsDoc;
            wsDoc["type"] = "reg_check";
            wsDoc["device_id"] = devId;
            wsDoc["device_key"] = devKey;
            String wsJson;
            serializeJson(wsDoc, wsJson);
            ws.send(wsJson);
            Serial.println(COLOR_GREEN "✅ [REG_CHECK] Relayed to server via WebSocket" COLOR_RESET);
          } else {
            Serial.println(COLOR_RED "❌ [REG_CHECK] WebSocket not connected — cannot relay" COLOR_RESET);
          }
        }
      }
      
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    // ✅ CRITICAL: Validate packet length
    if (len < 4) {
      Serial.println(COLOR_RED "❌ Packet too short (< 4 bytes)" COLOR_RESET);
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    if (len > MAX_PACKET_SIZE) {
      Serial.printf(COLOR_RED "❌ Packet too large (%d bytes)\n" COLOR_RESET, len);
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    // ✅ Parse header
    uint8_t numericDeviceID = buffer[0];
    uint16_t originalSize = (buffer[1] << 8) | buffer[2];
    uint8_t compressedFlag = buffer[3];
    size_t payloadSize = len - 4;
    
    // ✅ Validate header values
    if (originalSize == 0 || originalSize > 512) {
      Serial.printf(COLOR_RED "❌ Invalid original size: %d\n" COLOR_RESET, originalSize);
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    if (compressedFlag != 0x00 && compressedFlag != 0x01) {
      Serial.printf(COLOR_RED "❌ Invalid compression flag: 0x%02X\n" COLOR_RESET, compressedFlag);
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    // ✅ Debug packet info
    Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
    Serial.println(COLOR_CYAN "║         📡 LoRa Packet Received         ║" COLOR_RESET);
    Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
    Serial.printf(COLOR_WHITE "║  Device ID:       %d\n" COLOR_RESET, numericDeviceID);
    Serial.printf(COLOR_WHITE "║  Original Size:   %d bytes\n" COLOR_RESET, originalSize);
    Serial.printf(COLOR_WHITE "║  Payload Size:    %d bytes\n" COLOR_RESET, payloadSize);
    Serial.printf(COLOR_WHITE "║  Compressed:      %s\n" COLOR_RESET, compressedFlag == 0x01 ? "YES" : "NO");
    Serial.printf(COLOR_WHITE "║  RSSI:            %d dBm\n" COLOR_RESET, lastLoraRSSI);
    Serial.printf(COLOR_WHITE "║  SNR:             %.1f dB\n" COLOR_RESET, lastLoraSNR);
    
    lastOriginalSize = originalSize;
    lastCompressedSize = payloadSize;
    
    uint8_t decompressedBuffer[512];
    size_t decompressedSize = 0;
    
    // ✅ Handle compressed data
    if (compressedFlag == 0x01) {
      Serial.println(COLOR_YELLOW "║  🗜️  Decompressing..." COLOR_RESET);
      
      uint32_t decompressStart = millis();
      
      decompressedSize = minizDecompress(
        buffer + 4, 
        payloadSize, 
        decompressedBuffer, 
        sizeof(decompressedBuffer)
      );
      
      uint32_t decompressDuration = millis() - decompressStart;
      
      if (decompressedSize == 0) {
        Serial.println(COLOR_RED "║  ❌ Decompression FAILED!" COLOR_RESET);
        Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
        radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
        return;
      }
      
      // ✅ Validate decompressed size matches header
      if (decompressedSize != originalSize) {
        Serial.printf(COLOR_YELLOW "║  ⚠️  Size mismatch: Expected %d, got %d\n" COLOR_RESET, 
                      originalSize, decompressedSize);
      }
      
      totalDecompressionTime += decompressDuration;
      decompressionCount++;
      
      float ratio = (float)payloadSize / (float)originalSize * 100.0f;
      Serial.printf(COLOR_GREEN "║  ✅ Decompressed: %d → %d bytes (%.1f%%, %lums)\n" COLOR_RESET,
                    payloadSize, decompressedSize, ratio, decompressDuration);
      
    } else {
      // ✅ Handle uncompressed data
      Serial.println(COLOR_WHITE "║  📦 Using raw data (no compression)" COLOR_RESET);
      decompressedSize = min(payloadSize, sizeof(decompressedBuffer));
      memcpy(decompressedBuffer, buffer + 4, decompressedSize);
    }
    
    Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
    
    // ✅ CRITICAL: Null-terminate the buffer
    if (decompressedSize < sizeof(decompressedBuffer)) {
      decompressedBuffer[decompressedSize] = '\0';
    } else {
      decompressedBuffer[sizeof(decompressedBuffer) - 1] = '\0';
      decompressedSize = sizeof(decompressedBuffer) - 1;
    }
    
    // ✅ Debug raw JSON before parsing
    String jsonString = String((char*)decompressedBuffer);
    Serial.println(COLOR_GRAY "📄 Raw JSON (" + String(jsonString.length()) + " chars):" COLOR_RESET);
    Serial.println(COLOR_GRAY + jsonString + COLOR_RESET);
    
    // ✅ Validate JSON string before parsing
    if (jsonString.length() == 0) {
      Serial.println(COLOR_RED "❌ Empty JSON string!" COLOR_RESET);
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    if (jsonString.indexOf('{') == -1 || jsonString.indexOf('}') == -1) {
      Serial.println(COLOR_RED "❌ Invalid JSON format (missing braces)" COLOR_RESET);
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    // ✅ Parse JSON
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, jsonString);
    
    if (error) {
      Serial.println(COLOR_RED "╔════════════════════════════════════════╗" COLOR_RESET);
      Serial.println(COLOR_RED "║      ❌ JSON PARSING FAILED            ║" COLOR_RESET);
      Serial.println(COLOR_RED "╠════════════════════════════════════════╣" COLOR_RESET);
      Serial.printf(COLOR_RED "║  Error: %s\n" COLOR_RESET, error.c_str());
      Serial.printf(COLOR_YELLOW "║  JSON Length: %d\n" COLOR_RESET, jsonString.length());
      Serial.printf(COLOR_YELLOW "║  First 50 chars: %s\n" COLOR_RESET, jsonString.substring(0, 50).c_str());
      
      // ✅ Debug hex dump of decompressed data
      Serial.println(COLOR_GRAY "║  Hex Dump (first 64 bytes):" COLOR_RESET);
      for (size_t i = 0; i < min((size_t)64, decompressedSize); i++) {
        Serial.printf("%02X ", decompressedBuffer[i]);
        if ((i + 1) % 16 == 0) Serial.println();
      }
      Serial.println();
      Serial.println(COLOR_RED "╚════════════════════════════════════════╝\n" COLOR_RESET);
      
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
      return;
    }
    
    Serial.println(COLOR_GREEN "✅ JSON parsed successfully!" COLOR_RESET);
    
    // ✅ Extract device info
    String deviceID = doc["d"] | "unknown";
    String type = doc["type"] | "telemetry";
    bool emergency = doc["em"].as<int>() == 1;
    
    Serial.printf(COLOR_CYAN "📋 Device: %s | Type: %s | Emergency: %s\n" COLOR_RESET,
                  deviceID.c_str(), type.c_str(), emergency ? "YES" : "NO");
    
    // ✅ CLEAR pending LoRa command when LIFE confirms em=0
    if (!emergency && pendingCmd.active && deviceID == pendingCmd.targetId) {
      Serial.printf(COLOR_GREEN "✅ [LORA] LIFE %s confirmed em=0 — clearing pending %s (after %d attempts)\n" COLOR_RESET,
                    deviceID.c_str(), pendingCmd.command.c_str(), pendingCmd.attempts);
      pendingCmd.active = false;
      // Also clear SOS state on REC
      currentSOS.active = false;
      sosInProgress = false;
    }
    
    // ✅ NOTE: This receiver accepts telemetry from ANY device broadcasting via LoRa
    // Registered or not - if a device sends an SOS, we will display it!
    
    // ✅ CRITICAL: Detect GEOFENCE BREACH
    bool geofenceBreach = doc["gb"].as<int>() == 1;
    String sosStatus = doc["so"] | "";
    
    if (geofenceBreach || sosStatus == "Geofence" || type == "geofence_breach") {
      Serial.println(COLOR_YELLOW "\n╔════════════════════════════════════════╗" COLOR_RESET);
      Serial.println(COLOR_YELLOW "║  ⚠️  GEOFENCE BREACH DETECTED! ⚠️      ║" COLOR_RESET);
      Serial.println(COLOR_YELLOW "╠════════════════════════════════════════╣" COLOR_RESET);
      Serial.printf(COLOR_YELLOW "║  Device: %s\n" COLOR_RESET, deviceID.c_str());
      
      // Extract location
      if (doc["lt"].is<String>() && doc["ln"].is<String>()) {
        double lat = doc["lt"].as<String>().toDouble();
        double lng = doc["ln"].as<String>().toDouble();
        Serial.printf(COLOR_YELLOW "║  Location: %.6f, %.6f\n" COLOR_RESET, lat, lng);
      }
      
      Serial.println(COLOR_YELLOW "╚════════════════════════════════════════╝" COLOR_RESET);
      
      // ✅ Activate continuous vibration
      geofenceBreachActive = true;
      breachDeviceID = deviceID;
      lastVibrateMs = 0;  // Trigger immediate vibration
      
      Serial.println(COLOR_YELLOW "🔔 VIBRATION ALERT ACTIVATED (continuous)" COLOR_RESET);
    }
    // ✅ Check if breach is resolved (device back inside geofence)
    else if (geofenceBreachActive && deviceID == breachDeviceID && !geofenceBreach) {
      Serial.println(COLOR_GREEN "\n✅ GEOFENCE BREACH RESOLVED!" COLOR_RESET);
      Serial.printf(COLOR_GREEN "   Device %s is back inside geofence\n" COLOR_RESET, deviceID.c_str());
      
      geofenceBreachActive = false;
      breachDeviceID = "";
    }
    
    // ✅ CRITICAL: Detect SOS Alert
    if (type == "sos_alert" || emergency) {
      Serial.println(COLOR_RED "\n╔════════════════════════════════════════╗" COLOR_RESET);
      Serial.println(COLOR_RED "║    🚨 SOS ALERT DETECTED! 🚨           ║" COLOR_RESET);
      Serial.println(COLOR_RED "╠════════════════════════════════════════╣" COLOR_RESET);
      Serial.printf(COLOR_RED "║  Device: %s\n" COLOR_RESET, deviceID.c_str());
      
      // ✅ Store SOS details
      currentSOS.deviceID = deviceID;
      currentSOS.active = true;
      currentSOS.timestamp = millis();
      
      if (doc["lt"].is<String>() && doc["ln"].is<String>()) {
        currentSOS.latitude = doc["lt"].as<String>().toDouble();
        currentSOS.longitude = doc["ln"].as<String>().toDouble();
        currentSOS.gpsStatus = doc["fx"] | "Unknown";
        Serial.printf(COLOR_RED "║  Location: %.6f, %.6f\n" COLOR_RESET, currentSOS.latitude, currentSOS.longitude);
        Serial.printf(COLOR_RED "║  GPS: %s\n" COLOR_RESET, currentSOS.gpsStatus.c_str());
      } else {
        currentSOS.latitude = 0.0;
        currentSOS.longitude = 0.0;
        currentSOS.gpsStatus = "No GPS";
        Serial.println(COLOR_YELLOW "║  ⚠️  No GPS location!" COLOR_RESET);
      }
      
      currentSOS.batteryPercent = doc["bp"] | 0;
      currentSOS.phone = doc["ph"] | "N/A";
      
      Serial.printf(COLOR_RED "║  Battery: %d%%\n" COLOR_RESET, currentSOS.batteryPercent);
      Serial.printf(COLOR_RED "║  Phone: %s\n" COLOR_RESET, currentSOS.phone.c_str());
      
      uint32_t duration = doc["em_duration"] | 0;
      Serial.printf(COLOR_RED "║  Duration: %lu seconds\n" COLOR_RESET, duration);
      
      Serial.println(COLOR_RED "╚════════════════════════════════════════╝" COLOR_RESET);
      
      sosInProgress = true;
      
      // ✅ No screen switch — receiver must keep forwarding data without interruption
    }
    
    // ✅ SEND ACK to lifevest immediately after successful parse
    // This must happen BEFORE WebSocket forwarding (minimize ACK latency)
    sendAck(deviceID, lastLoraRSSI, lastLoraSNR);
    
    // ✅ Forward to WebSocket via PRIORITY BUFFER
    // Buffer ensures LoRa reception is never blocked by slow WS sends
    {
      JsonDocument wsPayload;
      
      if (type == "sos_alert") {
        wsPayload["type"] = "sos_alert";  // ✅ Special type for server
      } else {
        wsPayload["type"] = "miniz_telemetry";
      }
      
      wsPayload["device_id"] = deviceID;
      wsPayload["numeric_id"] = numericDeviceID;
      wsPayload["data"] = doc;
      wsPayload["stats"]["original_size"] = originalSize;
      wsPayload["stats"]["compressed_size"] = payloadSize;
      wsPayload["stats"]["was_compressed"] = (compressedFlag == 0x01);
      wsPayload["rssi"] = lastLoraRSSI;
      wsPayload["snr"] = lastLoraSNR;
      wsPayload["timestamp"] = getTimestamp();
      
      // ✅ Classify packet priority for buffer scheduling
      uint8_t priority = classifyPacketPriority(doc);
      
      String wsJson;
      serializeJson(wsPayload, wsJson);
      
      // ✅ Use priority buffer instead of direct send
      bufferPacket(wsJson, priority);
      packetsForwarded++;
      
      Serial.printf(COLOR_GREEN "✅ Buffered for WebSocket (priority %d, %d bytes)\n" COLOR_RESET, priority, wsJson.length());
    }
  } else if (state != RADIOLIB_ERR_RX_TIMEOUT && state != RADIOLIB_ERR_CRC_MISMATCH) {
    // Only log real errors, not normal RX timeouts (-6) or CRC mismatches (-7)
    Serial.printf(COLOR_RED "❌ LoRa read error: %d\n" COLOR_RESET, state);
  }
  
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
}

// -------- WiFi & WebSocket Functions --------
// ✅ Add WebSocket event handlers
void onWsConnect(websockets::WebsocketsClient& client) {
  Serial.println(COLOR_GREEN "✅ [WS] Connected to server" COLOR_RESET);
  wsConnected = true;
}

void onWsDisconnect(websockets::WebsocketsClient& client) {
  Serial.println(COLOR_RED "❌ [WS] Disconnected from server" COLOR_RESET);
  wsConnected = false;
}

void onWsMessage(websockets::WebsocketsClient& client, websockets::WebsocketsMessage message) {
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║     📥 WEBSOCKET MESSAGE RECEIVED      ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝" COLOR_RESET);
  Serial.println(message.data());
  Serial.println();
  
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, message.data());
  
  if (!error) {
    String type = doc["type"] | "unknown";
    
    if (type == "registration_response") {
      bool success = doc["success"] | false;
      String result = doc["result"] | "";
      
      if (success || result == "success") {
        Serial.println(COLOR_GREEN "✅ Device verified/registered successfully!" COLOR_RESET);
        deviceRegistered = true;
        registrationState = "registered";
        
        // Save to preferences
        saveConfiguration();
        
        // ✅ Notify ALL lifevests via LoRa broadcast that receiver is back online
        Serial.println(COLOR_GREEN "📡 [LORA] Broadcasting RECEIVER_REGISTERED to all lifevests..." COLOR_RESET);
        JsonDocument regBcast;
        regBcast["target_id"] = "BROADCAST";
        regBcast["command"] = "RECEIVER_REGISTERED";
        regBcast["receiver_id"] = DEVICE_ID;
        String regBcastJson;
        serializeJson(regBcast, regBcastJson);
        
        // Send broadcast 3 times for reliability (LoRa half-duplex)
        for (int i = 0; i < 3; i++) {
          int txState = radio.transmit((uint8_t*)regBcastJson.c_str(), regBcastJson.length());
          if (txState == RADIOLIB_ERR_NONE) {
            Serial.printf(COLOR_GREEN "  ✅ Broadcast %d/3 sent\n" COLOR_RESET, i + 1);
          } else {
            Serial.printf(COLOR_RED "  ❌ Broadcast %d/3 failed: %d\n" COLOR_RESET, i + 1, txState);
          }
          delay(500);
        }
        radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
        Serial.println(COLOR_GREEN "✅ [LORA] Broadcast complete" COLOR_RESET);
        
        // ✅ Transition to running state
        if (currentState == SCREEN_DEVICE_SETUP) {
          Serial.println(COLOR_GREEN "✅ Moving to LoRa status screen..." COLOR_RESET);
          currentState = SCREEN_LORA_STATUS;
          updateDisplay();
        }
      } else {
        Serial.println(COLOR_RED "❌ Device registration/verification failed!" COLOR_RESET);
        String errorMsg = doc["error"] | "Unknown error";
        Serial.printf(COLOR_RED "   Error: %s\n" COLOR_RESET, errorMsg.c_str());
        
        deviceRegistered = false;
        currentState = SCREEN_DEVICE_SETUP;
        updateDisplay();
      }
    }
    else if (type == "send_sms") {
      // ✅ Store in variables and convert to String
      const char* toRaw = doc["to"];
      const char* msgRaw = doc["message"];
      
      String to = String(toRaw ? toRaw : "");
      String msg = String(msgRaw ? msgRaw : "");
      
      // ✅ Debug: Print the actual message content
      Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
      Serial.println(COLOR_CYAN "║  📱 SMS COMMAND RECEIVED VIA WS        ║" COLOR_RESET);
      Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
      Serial.printf(COLOR_WHITE "║  To: %s\n" COLOR_RESET, to.c_str());
      Serial.printf(COLOR_WHITE "║  Message Length: %d bytes\n" COLOR_RESET, msg.length());
      Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
      Serial.println(COLOR_YELLOW "║  MESSAGE CONTENT:" COLOR_RESET);
      Serial.println(COLOR_GRAY "║  -----------------------------------" COLOR_RESET);
      
      // Print message line by line
      int lineStart = 0;
      for (int i = 0; i <= msg.length(); i++) {
        if (i == msg.length() || msg[i] == '\n') {
          String line = msg.substring(lineStart, i);
          Serial.print(COLOR_WHITE "║  " COLOR_RESET);
          Serial.println(line);
          lineStart = i + 1;
        }
      }
      
      Serial.println(COLOR_GRAY "║  -----------------------------------" COLOR_RESET);
      Serial.printf(COLOR_WHITE "║  Queue: Head=%d, Tail=%d\n" COLOR_RESET, smsQueueHead, smsQueueTail);
      Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
      
      if (to.length() > 0 && msg.length() > 0) {
        Serial.println(COLOR_GREEN "✅ [SMS] Queuing SMS..." COLOR_RESET);
        queueSMS(to, msg);
        Serial.printf(COLOR_GREEN "✅ [SMS] Queued! New: Head=%d, Tail=%d\n" COLOR_RESET, smsQueueHead, smsQueueTail);
      } else {
        Serial.println(COLOR_RED "❌ [SMS] Invalid - empty to/message" COLOR_RESET);
      }
    }
    else if (type == "command") {
      // ✅ Handle LoRa commands (geofence breach, etc.)
      String targetId = doc["target_id"] | "";
      String targetKey = doc["target_key"] | "";
      String command = doc["command"] | "";
      
      Serial.println(COLOR_YELLOW "\n╔════════════════════════════════════════╗" COLOR_RESET);
      Serial.println(COLOR_YELLOW "║  📡 COMMAND RECEIVED VIA WS            ║" COLOR_RESET);
      Serial.println(COLOR_YELLOW "╠════════════════════════════════════════╣" COLOR_RESET);
      Serial.printf(COLOR_WHITE "║  Target: %s\n" COLOR_RESET, targetId.c_str());
      Serial.printf(COLOR_WHITE "║  Command: %s\n" COLOR_RESET, command.c_str());
      Serial.println(COLOR_YELLOW "╚════════════════════════════════════════╝\n" COLOR_RESET);
      
      // ═══════════════════════════════════════════════════
      // 🔐 DEVICE_DEREGISTERED — remote deletion handling
      // ═══════════════════════════════════════════════════
      if (command == "DEVICE_DEREGISTERED") {
        // Check if this command targets THIS receiver
        if (targetId == DEVICE_ID) {
          Serial.println(COLOR_RED "\n╔════════════════════════════════════════╗" COLOR_RESET);
          Serial.println(COLOR_RED "║  🚫 RECEIVER DEREGISTERED BY SERVER    ║" COLOR_RESET);
          Serial.println(COLOR_RED "╚════════════════════════════════════════╝\n" COLOR_RESET);
          
          // ✅ Notify ALL lifevests via LoRa broadcast BEFORE going to setup
          Serial.println(COLOR_YELLOW "📡 [LORA] Broadcasting RECEIVER_DEREGISTERED to all lifevests..." COLOR_RESET);
          JsonDocument bcast;
          bcast["target_id"] = "BROADCAST";
          bcast["command"] = "RECEIVER_DEREGISTERED";
          bcast["receiver_id"] = DEVICE_ID;
          String bcastJson;
          serializeJson(bcast, bcastJson);
          
          // Send broadcast 3 times for reliability (LoRa half-duplex — lifevests may be TX'ing)
          for (int i = 0; i < 3; i++) {
            int txState = radio.transmit((uint8_t*)bcastJson.c_str(), bcastJson.length());
            if (txState == RADIOLIB_ERR_NONE) {
              Serial.printf(COLOR_GREEN "  ✅ Broadcast %d/3 sent\n" COLOR_RESET, i + 1);
            } else {
              Serial.printf(COLOR_RED "  ❌ Broadcast %d/3 failed: %d\n" COLOR_RESET, i + 1, txState);
            }
            delay(500);  // Gap between broadcasts
          }
          radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
          Serial.println(COLOR_GREEN "✅ [LORA] Broadcast complete" COLOR_RESET);
          
          clearRegistrationOnly();  // Clears reg but keeps WiFi
          currentState = SCREEN_DEVICE_SETUP;
          updateDisplay();
          return;  // Done — receiver is now deregistered
        }
        
        // If targeting a lifevest, forward via LoRa
        Serial.printf(COLOR_YELLOW "⚠️ [LORA] Forwarding DEVICE_DEREGISTERED to %s\n" COLOR_RESET, targetId.c_str());
      }
      
      // ✅ REC also reacts to geofence commands immediately (don't wait for LIFE telemetry)
      if (command == "geofence_clear") {
        if (geofenceBreachActive) {
          geofenceBreachActive = false;
          breachDeviceID = "";
          Serial.println(COLOR_GREEN "✅ [REC] Geofence breach CLEARED by server command" COLOR_RESET);
        }
      } else if (command == "geofence_breach") {
        geofenceBreachActive = true;
        breachDeviceID = targetId;
        lastVibrateMs = 0;
        Serial.println(COLOR_YELLOW "⚠️ [REC] Geofence breach ACTIVATED by server command" COLOR_RESET);
      }
      
      // ✅ Store critical commands for LoRa retry until LIFE acknowledges
      if (command == "reset_sos" || command == "false_alarm" || 
          command == "REGISTRATION_CONFIRMED" || command == "DEVICE_DEREGISTERED") {
        pendingCmd.active = true;
        pendingCmd.targetId = targetId;
        pendingCmd.targetKey = targetKey;
        pendingCmd.command = command;
        pendingCmd.lastSendMs = 0;  // Force immediate first send
        pendingCmd.attempts = 0;
        Serial.printf(COLOR_GREEN "✅ [LORA] Queued %s for retry (max %d attempts)\n" COLOR_RESET, command.c_str(), LORA_CMD_MAX_RETRIES);
      }
      
      // Forward command via LoRa to LIFE
      JsonDocument loraDoc;
      loraDoc["target_id"] = targetId;
      loraDoc["target_key"] = targetKey;
      loraDoc["command"] = command;
      
      // Add breach location if available
      if (doc["breach_location"].is<JsonObject>()) {
        loraDoc["breach_location"]["lat"] = doc["breach_location"]["lat"];
        loraDoc["breach_location"]["lng"] = doc["breach_location"]["lng"];
      }
      
      String loraJson;
      serializeJson(loraDoc, loraJson);
      
      // Send via LoRa (simple text transmission)
      int state = radio.transmit((uint8_t*)loraJson.c_str(), loraJson.length());
      
      if (state == RADIOLIB_ERR_NONE) {
        Serial.println(COLOR_GREEN "✅ [LORA] Command sent successfully!" COLOR_RESET);
      } else {
        Serial.printf(COLOR_RED "❌ [LORA] Send failed: %d\n" COLOR_RESET, state);
      }
      
      radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
    }
    else if (type == "reg_check_response") {
      // ═══════════════════════════════════════════════════
      // 🔐 Server responded to a lifevest reg_check — relay via LoRa
      // ═══════════════════════════════════════════════════
      String targetId = doc["device_id"] | "";
      String targetKey = doc["device_key"] | "";
      String status = doc["status"] | "";
      
      Serial.printf(COLOR_CYAN "🔐 [REG_RESPONSE] %s → %s\n" COLOR_RESET, targetId.c_str(), status.c_str());
      
      if (status == "registered") {
        JsonDocument ack;
        ack["target_id"] = targetId;
        ack["target_key"] = targetKey;
        ack["command"] = "REGISTRATION_CONFIRMED";
        String ackJson;
        serializeJson(ack, ackJson);
        
        delay(100);
        radio.transmit((uint8_t*)ackJson.c_str(), ackJson.length());
        radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
        Serial.printf(COLOR_GREEN "✅ [LORA] Sent REGISTRATION_CONFIRMED to %s\n" COLOR_RESET, targetId.c_str());
        
      } else if (status == "deleted") {
        // Only send DEVICE_DEREGISTERED if admin explicitly deleted the device
        JsonDocument dereg;
        dereg["target_id"] = targetId;
        dereg["target_key"] = targetKey;
        dereg["command"] = "DEVICE_DEREGISTERED";
        String deregJson;
        serializeJson(dereg, deregJson);
        
        delay(100);
        radio.transmit((uint8_t*)deregJson.c_str(), deregJson.length());
        radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
        Serial.printf(COLOR_YELLOW "⚠️ [LORA] Sent DEVICE_DEREGISTERED to %s\n" COLOR_RESET, targetId.c_str());
        
      } else if (status == "not_found") {
        // Device not registered yet — just log it, don't deregister
        Serial.printf(COLOR_GRAY "⏳ [REG] %s not registered yet (not_found)\n" COLOR_RESET, targetId.c_str());
        
      } else {
        Serial.printf(COLOR_GRAY "⏳ [REG] %s status: %s\n" COLOR_RESET, targetId.c_str(), status.c_str());
      }
    }
    else {
      // ✅ DEBUG: Log unknown message types
      Serial.printf(COLOR_YELLOW "⚠️  [WS] Unknown message type: %s\n" COLOR_RESET, type.c_str());
      Serial.println(COLOR_GRAY "Raw JSON:" COLOR_RESET);
      serializeJsonPretty(doc, Serial);
      Serial.println();
    }
  }
}

void connectWS() {
  // ✅ Use WS_PATH in connection URL
  String wsUrl = "ws://" + String(WS_SERVER) + ":" + String(WS_PORT) + String(WS_PATH);
  Serial.printf(COLOR_CYAN "🌐 [WS] Connecting to %s...\n" COLOR_RESET, wsUrl.c_str());
  
  // ✅ Set event handlers BEFORE connecting
  ws.onMessage(onWsMessage);
  ws.onEvent([](websockets::WebsocketsEvent event, String data) {
    if (event == websockets::WebsocketsEvent::ConnectionOpened) {
      Serial.println(COLOR_GREEN "✅ [WS] Connection opened" COLOR_RESET);
      wsConnected = true;
    } 
    else if (event == websockets::WebsocketsEvent::ConnectionClosed) {
      Serial.println(COLOR_RED "❌ [WS] Connection closed" COLOR_RESET);
      wsConnected = false;
    }
    else if (event == websockets::WebsocketsEvent::GotPing) {
      Serial.println(COLOR_GRAY "[WS] Got ping" COLOR_RESET);
    }
    else if (event == websockets::WebsocketsEvent::GotPong) {
      Serial.println(COLOR_GRAY "[WS] Got pong" COLOR_RESET);
    }
  });
  
  wsConnected = ws.connect(wsUrl);
  
  if (wsConnected) {
    Serial.println(COLOR_GREEN "✅ [WS] Connected to server" COLOR_RESET);
    
    // ✅ Request any pending/missed commands after every (re)connect
    JsonDocument pendingReq;
    pendingReq["type"] = "get_pending_commands";
    pendingReq["receiver_id"] = DEVICE_ID;
    String pendingJson;
    serializeJson(pendingReq, pendingJson);
    ws.send(pendingJson);
    Serial.println(COLOR_CYAN "📥 [WS] Requested pending commands from server" COLOR_RESET);
  } else {
    Serial.println(COLOR_RED "❌ [WS] Connection failed" COLOR_RESET);
  }
}

void uploadData() {
  if (!wsConnected) return;
  
  JsonDocument doc;
  doc["device"]["id"] = DEVICE_ID;
  doc["device"]["key"] = DEVICE_KEY;
  doc["device"]["type"] = "receiver_status";
  
  // ✅ Fixed: Set to null properly or omit if invalid
  if (gpsValid) {
    doc["gps"]["latitude"] = gpsLat;
    doc["gps"]["longitude"] = gpsLng;
  }
  doc["gps"]["fix"] = gpsFixStatus;
  
  // ✅ PART 3: Add satellite data to payload
  doc["gps"]["satellite_count"] = gpsSatelliteCount;
  doc["gps"]["signal_strength"] = gpsAverageSNR;
  doc["gps"]["fix_quality"] = gpsFixQuality;
  if (gps.hdop.isValid()) {
    doc["gps"]["hdop"] = gps.hdop.hdop();
  }
  if (gps.satellites.isValid()) {
    doc["gps"]["satellites_used"] = gps.satellites.value();
  }
  
  doc["gsm"]["number"] = gsmNumber;
  doc["gsm"]["csq"] = gsmCSQ;
  doc["gsm"]["signal"] = csqToDbm(gsmCSQ);
  
  // ✅ ENHANCED: Add SIM status including SMS capability verification
  doc["gsm"]["sim_status"] = simStatus;
  doc["gsm"]["network_registration"] = networkRegistration;
  doc["gsm"]["sim_ready"] = simReady;
  doc["gsm"]["sms_capable"] = smsCapable;  // ✅ TRUE only if SMSC is configured
  doc["gsm"]["smsc_number"] = smscNumber;  // SMS Service Center number
  
  doc["lora"]["packets_received"] = packetsReceived;
  doc["lora"]["packets_forwarded"] = packetsForwarded;
  doc["lora"]["rssi"] = lastLoraRSSI;
  doc["lora"]["snr"] = lastLoraSNR;
  
  doc["compression"]["last_original"] = lastOriginalSize;
  doc["compression"]["last_compressed"] = lastCompressedSize;
  doc["compression"]["count"] = decompressionCount;
  
  if (decompressionCount > 0) {
    uint32_t avgTime = totalDecompressionTime / decompressionCount;
    doc["compression"]["avg_time_ms"] = avgTime;
  }
  
  doc["system"]["uptime"] = millis();
  doc["system"]["free_heap"] = ESP.getFreeHeap();
  doc["timestamp"] = getTimestamp();
  
  String jsonStr;
  serializeJson(doc, jsonStr);
  
  Serial.printf(COLOR_GRAY "🌐 [WS] Sending status (%d bytes)\n" COLOR_RESET, jsonStr.length());
  ws.send(jsonStr);
}

// ✅ SMS SENDING VIA GSM
void checkAndSendSMS() {
  // Check for pending SMS commands from server (polling every 10 seconds)
  static uint32_t lastSMSCheck = 0;
  if (millis() - lastSMSCheck < 10000) return;
  lastSMSCheck = millis();
  
  if (!wsConnected) return;
  
  // Request pending SMS commands from server
  JsonDocument reqDoc;
  reqDoc["type"] = "get_sms_commands";
  reqDoc["receiver_id"] = DEVICE_ID;
  
  String reqJson;
  serializeJson(reqDoc, reqJson);
  ws.send(reqJson);
}

String waitForGsmResponse(int timeoutMs = 2000) {
  String response = "";
  uint32_t startTime = millis();
  bool gotResponse = false;
  
  while (millis() - startTime < timeoutMs) {
    while (Serial1.available()) {
      char c = Serial1.read();
      response += c;
      Serial.print(c);  // Echo to serial monitor
    }
    
    // Check if we got a complete response
    if (response.indexOf("OK") >= 0 || 
        response.indexOf("ERROR") >= 0 || 
        response.indexOf(">") >= 0 ||
        response.indexOf("+CMGS:") >= 0 ||
        response.indexOf("+CMS ERROR:") >= 0) {
      gotResponse = true;
      // For +CMGS:, wait a bit more to ensure we get the full response
      if (response.indexOf("+CMGS:") >= 0) {
        delay(500);
        // Read any remaining data
        while (Serial1.available()) {
          char c = Serial1.read();
          response += c;
          Serial.print(c);
        }
      }
      break;
    }
    // ✅ Keep receiving LoRa packets from other devices while waiting for GSM
    receiveAndDecompress();
    processPacketBuffer();
    delay(10);
  }
  
  return response;
}

void sendSMSCommand(String phoneNumber, String message) {
  gsmBusy = true;  // Pause polling during SMS

  Serial.println(COLOR_GREEN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_GREEN "║       📱 SENDING SMS VIA GSM           ║" COLOR_RESET);
  Serial.println(COLOR_GREEN "╚════════════════════════════════════════╝" COLOR_RESET);
  Serial.printf(COLOR_YELLOW "To: %s\n" COLOR_RESET, phoneNumber.c_str());
  Serial.printf(COLOR_CYAN "Message: %s\n\n" COLOR_RESET, message.c_str());
  
  // Clear buffer and wait
  Serial.println(COLOR_CYAN "[GSM] Waiting for module to be idle..." COLOR_RESET);
  while (Serial1.available()) Serial1.read();
  delay(200); receiveAndDecompress(); processPacketBuffer();
  
  // Step 0: Test basic AT
  Serial.println(COLOR_CYAN "\n[GSM] Step 0: AT (Basic test)" COLOR_RESET);
  Serial1.println("AT");
  String response = waitForGsmResponse(2000);
  
  if (response.indexOf("OK") < 0) {
    Serial.println(COLOR_RED "❌ GSM not responding" COLOR_RESET);
    gsmBusy = false;
    return;
  }
  Serial.println(COLOR_GREEN "✓ GSM responding" COLOR_RESET);
  delay(100); receiveAndDecompress(); processPacketBuffer();
  
  // Step 0.5: Check network registration (CRITICAL!)
  Serial.println(COLOR_CYAN "\n[GSM] Step 0.5: AT+CREG? (Network registration)" COLOR_RESET);
  Serial1.println("AT+CREG?");
  response = waitForGsmResponse(2000);
  
  Serial.println(COLOR_YELLOW "Network status:" COLOR_RESET);
  Serial.println(response);
  
  // +CREG: 0,1 = registered (home network)
  // +CREG: 0,5 = registered (roaming)
  if (response.indexOf("+CREG: 0,1") < 0 && response.indexOf("+CREG: 0,5") < 0) {
    Serial.println(COLOR_RED "❌ NOT REGISTERED ON NETWORK! Cannot send SMS." COLOR_RESET);
    Serial.println(COLOR_YELLOW "⚠️  Check: 1) SIM inserted? 2) SIM activated? 3) Network coverage?" COLOR_RESET);
    gsmBusy = false;
    return;
  }
  Serial.println(COLOR_GREEN "✓ Registered on network" COLOR_RESET);
  delay(100); receiveAndDecompress(); processPacketBuffer();
  
  // Step 1: Set text mode
  Serial.println(COLOR_CYAN "\n[GSM] Step 1: AT+CMGF=1 (Set text mode)" COLOR_RESET);
  Serial1.println("AT+CMGF=1");
  response = waitForGsmResponse(2000);
  
  if (response.indexOf("ERROR") >= 0) {
    Serial.println(COLOR_RED "❌ Failed to set text mode" COLOR_RESET);
    gsmBusy = false;
    return;
  }
  Serial.println(COLOR_GREEN "✓ Text mode set" COLOR_RESET);
  delay(100); receiveAndDecompress(); processPacketBuffer();
  
  // Step 2: Set recipient
  Serial.printf(COLOR_CYAN "\n[GSM] Step 2: AT+CMGS=\"%s\"\n" COLOR_RESET, phoneNumber.c_str());
  Serial1.print("AT+CMGS=\"");
  Serial1.print(phoneNumber);
  Serial1.println("\"");
  response = waitForGsmResponse(2000);
  
  if (response.indexOf(">") < 0 && response.indexOf("ERROR") < 0) {
    Serial.println(COLOR_YELLOW "⚠️  Didn't get '>' prompt, trying anyway..." COLOR_RESET);
  } else if (response.indexOf("ERROR") >= 0) {
    Serial.println(COLOR_RED "❌ Error setting recipient" COLOR_RESET);
    return;
  } else {
    Serial.println(COLOR_GREEN "✓ Got '>' prompt" COLOR_RESET);
  }
  delay(50); receiveAndDecompress(); processPacketBuffer();
  
  // Step 3: Send message
  Serial.println(COLOR_CYAN "\n[GSM] Step 3: Sending message text" COLOR_RESET);
  Serial1.print(message);
  delay(50); receiveAndDecompress(); processPacketBuffer();
  
  // Step 4: Send Ctrl+Z
  Serial.println(COLOR_CYAN "\n[GSM] Step 4: Sending Ctrl+Z (0x1A)" COLOR_RESET);
  Serial1.write(26);
  delay(200); receiveAndDecompress(); processPacketBuffer();
  
  response = waitForGsmResponse(30000);  // ✅ Extended to 30 seconds for SMS delivery
  
  if (response.indexOf("+CMGS:") >= 0 || response.indexOf("OK") >= 0) {
    Serial.println(COLOR_GREEN "\n✅ SMS SENT SUCCESSFULLY!" COLOR_RESET);
    
    // ❌ DISABLED: Confirmation SMS (causes spam)
    // String confirmMsg = "Alert sent to " + phoneNumber;
    // queueSMS(phoneNumber, confirmMsg);
    
    // Notify server
    if (wsConnected) {
      JsonDocument responseDoc;
      responseDoc["type"] = "sms_sent";
      responseDoc["to"] = phoneNumber;
      responseDoc["status"] = "success";
      
      String responseJson;
      serializeJson(responseDoc, responseJson);
      ws.send(responseJson);
    }
  } else if (response.indexOf("ERROR") >= 0 || response.indexOf("+CMS ERROR:") >= 0) {
    Serial.println(COLOR_RED "\n❌ SMS FAILED - GSM returned ERROR" COLOR_RESET);
    Serial.printf(COLOR_RED "Response: %s\n" COLOR_RESET, response.c_str());
    
    // ❌ DISABLED: Failure notification SMS (causes spam)
    // String failMsg = "Alert failed to send";
    // queueSMS(phoneNumber, failMsg);
  } else {
    Serial.println(COLOR_YELLOW "\n⚠️  SMS status unclear - no clear response" COLOR_RESET);
    Serial.printf(COLOR_YELLOW "Response: %s\n" COLOR_RESET, response.c_str());
  }
  
  gsmBusy = false;  // Resume polling
}

// -------- Configuration Management --------
void loadConfiguration() {
  preferences.begin("receiver", false);
  
  saved_ssid = preferences.getString("wifi_ssid", "");
  saved_password = preferences.getString("wifi_pass", "");
  saved_device_id = preferences.getString("device_id", "");
  saved_device_key = preferences.getString("device_key", "");
  registrationState = preferences.getString("reg_state", "wifi_unconfigured");
  
  wifiConfigured = (saved_ssid.length() > 0);
  deviceRegistered = preferences.getBool("device_reg", false);
  
  // ✅ Validate: if registration state says registered but flag is false, sync
  if (registrationState == "registered" && !deviceRegistered) {
    registrationState = "unregistered";
  }
  if (deviceRegistered && registrationState != "registered") {
    registrationState = "registered";
  }
  
  preferences.end();
  
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║       CONFIGURATION STATUS             ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
  Serial.printf(COLOR_WHITE "║  State:  %s\n" COLOR_RESET, registrationState.c_str());
  Serial.printf(COLOR_WHITE "║  WiFi:   %s\n" COLOR_RESET, wifiConfigured ? "✅ Configured" : "❌ Not configured");
  Serial.printf(COLOR_WHITE "║  Device: %s\n" COLOR_RESET, deviceRegistered ? "✅ Registered" : "❌ Not registered");
  
  if (wifiConfigured) {
    Serial.printf(COLOR_CYAN "║  SSID:   %s\n" COLOR_RESET, saved_ssid.c_str());
  }
  if (deviceRegistered) {
    Serial.printf(COLOR_CYAN "║  ID:     %s\n" COLOR_RESET, saved_device_id.c_str());
  }
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
}

void saveConfiguration() {
  preferences.begin("receiver", false);
  
  preferences.putString("wifi_ssid", saved_ssid);
  preferences.putString("wifi_pass", saved_password);
  preferences.putString("device_id", saved_device_id);
  preferences.putString("device_key", saved_device_key);
  preferences.putString("reg_state", registrationState);
  preferences.putBool("device_reg", deviceRegistered);
  
  preferences.end();
  
  Serial.printf(COLOR_GREEN "✅ Configuration saved (state=%s)\n" COLOR_RESET, registrationState.c_str());
}

void clearConfiguration() {
  preferences.begin("receiver", false);
  preferences.clear();
  preferences.end();
  
  saved_ssid = "";
  saved_password = "";
  saved_device_id = "";
  saved_device_key = "";
  wifiConfigured = false;
  deviceRegistered = false;
  registrationState = "wifi_unconfigured";
  
  Serial.println(COLOR_YELLOW "🗑️  Configuration fully cleared (factory reset)" COLOR_RESET);
}

// ✅ Clear registration only (keep WiFi credentials)
void clearRegistrationOnly() {
  deviceRegistered = false;
  registrationState = "unregistered";
  
  preferences.begin("receiver", false);
  preferences.putBool("device_reg", false);
  preferences.putString("reg_state", "unregistered");
  preferences.end();
  
  Serial.println(COLOR_YELLOW "🗑️  Registration cleared (WiFi kept)" COLOR_RESET);
}

// -------- ESP-TOUCH WiFi CONFIGURATION -------- (FIXED VERSION)
void startESPTouch() {
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║       ESP-TOUCH MODE ACTIVE            ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
  Serial.println(COLOR_WHITE "║  Use EspTouch app to configure WiFi    ║" COLOR_RESET);
  Serial.println(COLOR_WHITE "║  iOS: EspTouch (App Store)             ║" COLOR_RESET);
  Serial.println(COLOR_WHITE "║  Android: EspTouch (Google Play)       ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
  
  // ✅ CRITICAL: Ensure Vext is ON for display
  pinMode(Vext, OUTPUT);
  digitalWrite(Vext, LOW);  // LOW = power ON
  delay(100);
  
  // ✅ Re-initialize display to ensure it's working
  display.init();
  display.flipScreenVertically();
  display.setContrast(255);
  
  WiFi.mode(WIFI_STA);
  WiFi.beginSmartConfig(SC_TYPE_ESPTOUCH);  // ✅ ESP-Touch V1
  
  currentState = SCREEN_WIFI_SETUP;
  
  // ✅ Explicitly draw the initial screen
  display.clear();
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "WiFi Setup");
  display.drawLine(0, 12, 128, 12);
  display.setFont(ArialMT_Plain_16);
  display.drawString(64, 20, "No WiFi");
  display.setFont(ArialMT_Plain_10);
  display.drawString(64, 38, "Use ESP-Touch app");
  display.drawString(64, 50, "to connect WiFi");
  display.display();
  
  Serial.println(COLOR_GREEN "✅ [DISPLAY] ESP-Touch screen drawn" COLOR_RESET);
  
  // ✅ Keep display visible for 3 seconds with frequent heltec_loop calls
  for (int i = 0; i < 60; i++) {
    heltec_loop();
    delay(50);
  }
  
  uint32_t startTime = millis();
  uint32_t timeout = 120000; // 2 minutes
  uint32_t lastDisplayUpdate = 0;
  
  while (!WiFi.smartConfigDone()) {
    if (millis() - startTime > timeout) {
      Serial.println(COLOR_RED "❌ ESP-Touch timeout - restarting ESP-Touch" COLOR_RESET);
      WiFi.stopSmartConfig();
      // ✅ NO web portal — ESP-Touch is the ONLY provisioning method. Retry.
      delay(2000);
      WiFi.beginSmartConfig(SC_TYPE_ESPTOUCH);  // ✅ ESP-Touch V1
      startTime = millis(); // Reset timeout
      continue;
    }
    
    // ✅ Update display every 500ms with animation
    if (millis() - lastDisplayUpdate > 500) {
      lastDisplayUpdate = millis();
      
      static uint8_t dots = 0;
      dots = (dots + 1) % 4;
      
      display.clear();
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 10, "ESP-Touch");
      display.drawString(64, 24, "Waiting for config");
      
      String dotStr = "";
      for (int i = 0; i < dots; i++) dotStr += ".";
      display.drawString(64, 38, dotStr);
      
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_LEFT);
      display.drawString(0, 52, String((timeout - (millis() - startTime)) / 1000) + "s left");
      display.display();
      
      Serial.printf(COLOR_CYAN "[ESP-TOUCH] Waiting... (%ds left)\n" COLOR_RESET, (timeout - (millis() - startTime)) / 1000);
    }
    
    // ✅ CRITICAL: Call heltec_loop() frequently to keep display powered
    heltec_loop();
    delay(50);  // Small delay between loops
  }
  
  Serial.println(COLOR_GREEN "\n✅ ESP-Touch WiFi credentials received!" COLOR_RESET);
  
  WiFi.stopSmartConfig();
  
  // Wait for connection
  Serial.println(COLOR_CYAN "📶 Connecting to WiFi..." COLOR_RESET);
  
  // ✅ Show SSID on display while connecting
  String connSsid = WiFi.SSID();
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    heltec_loop();
    delay(300);  // ⚡ Faster polling (was 500)
    Serial.print(".");
    attempts++;
    
    // ✅ Update display during connection - show WiFi name
    if (attempts % 2 == 0) {
      display.clear();
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 2, "Connecting WiFi");
      display.drawLine(0, 14, 128, 14);
      display.setTextAlignment(TEXT_ALIGN_LEFT);
      display.drawString(4, 18, "SSID: " + connSsid);
      display.drawString(4, 32, "Attempt " + String(attempts) + "/20");
      static uint8_t dotAnim = 0;
      dotAnim = (dotAnim + 1) % 4;
      String dots = "";
      for (int i = 0; i < dotAnim; i++) dots += ".";
      display.drawString(4, 46, "Please wait" + dots);
      display.display();
    }
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    saved_ssid = WiFi.SSID();
    saved_password = WiFi.psk();
    wifiConfigured = true;
    registrationState = "wifi_connected";
    saveConfiguration();
    
    Serial.println();
    Serial.printf(COLOR_GREEN "✅ Connected to: %s\n" COLOR_RESET, saved_ssid.c_str());
    Serial.printf(COLOR_GREEN "✅ IP Address: %s\n" COLOR_RESET, WiFi.localIP().toString().c_str());
    
    // ✅ Show success screen
    display.clear();
    display.setFont(ArialMT_Plain_10);
    display.setTextAlignment(TEXT_ALIGN_CENTER);
    display.drawString(64, 10, "WiFi Connected!");
    display.drawString(64, 24, saved_ssid);
    display.drawString(64, 38, WiFi.localIP().toString());
    display.display();
    delay(2000);
    
    currentState = SCREEN_DEVICE_SETUP;
    updateDisplay();
  } else {
    Serial.println(COLOR_RED "\n❌ Failed to connect — retrying ESP-Touch" COLOR_RESET);
    // ✅ ESP-Touch ONLY — no web portal fallback. Retry from the beginning.
    delay(2000);
    startESPTouch();
  }
}

// -------- WEB CONFIG PORTAL REMOVED --------
// ESP-Touch is the ONLY WiFi provisioning method per system requirements.
// No web portal, no manual SSID entry, no Bluetooth, no serial config.

// -------- DEVICE REGISTRATION CHECK --------
void checkDeviceRegistration() {
  if (!wsConnected) return;
  
  Serial.println(COLOR_CYAN "🔐 Checking device registration..." COLOR_RESET);
  
  // ✅ Always use hardcoded DEVICE_ID/KEY (firmware identity)
  String deviceId = DEVICE_ID;
  String deviceKey = DEVICE_KEY;
  
  JsonDocument doc;
  doc["type"] = "device_verification";  // Ask server to verify us
  doc["device_id"] = deviceId;
  doc["device_key"] = deviceKey;
  // NOTE: No verification_result — server decides based on database lookup
  doc["timestamp"] = getTimestamp();
  
  String json;
  serializeJson(doc, json);
  ws.send(json);
  
  Serial.printf(COLOR_CYAN "🔐 Device verification request sent (ID: %s)\n" COLOR_RESET, deviceId.c_str());
}

void verifyDeviceWithServer() {
  if (!wsConnected) {
    Serial.println(COLOR_RED "❌ [VERIFY] WebSocket not connected" COLOR_RESET);
    return;
  }
  
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║      🔐 VERIFYING DEVICE WITH SERVER   ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝" COLOR_RESET);
  
  JsonDocument doc;
  doc["type"] = "device_verification";
  doc["device_id"] = DEVICE_ID;
  doc["device_key"] = DEVICE_KEY;
  // NOTE: No verification_result — server decides based on database lookup
  doc["timestamp"] = getTimestamp();
  
  String json;
  serializeJson(doc, json);
  
  ws.send(json);
  
  Serial.println(COLOR_GREEN "✅ [VERIFY] Verification request sent to server" COLOR_RESET);
  Serial.printf(COLOR_CYAN "   Device: %s\n" COLOR_RESET, DEVICE_ID);
  Serial.printf(COLOR_CYAN "   Key: %s\n" COLOR_RESET, DEVICE_KEY);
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

// ───────────────────────────────────────────────────────────────────────────
// SYSTEM CHECK — runs once at boot, before WiFi/WS connection
// Checks: GPS · GSM · LoRa · WiFi config
// ───────────────────────────────────────────────────────────────────────────
void runSystemCheck() {
  // 1. GPS — sniff Serial2 for 1 second
  uint32_t t0 = millis();
  uint32_t gpsChars = 0;
  while (millis() - t0 < 1000) {
    while (Serial2.available()) { Serial2.read(); gpsChars++; }
  }
  bool gpsOk = (gpsChars > 0);

  // 2. GSM — quick AT ping (safe: state machine hasn't started yet)
  Serial1.println("AT");
  t0 = millis();
  String gsmResp;
  while (millis() - t0 < 500) {
    while (Serial1.available()) gsmResp += (char)Serial1.read();
  }
  bool gsmOk = (gsmResp.indexOf("OK") >= 0);

  // 3. LoRa — set by loraInit()
  bool loraOk = loraInitialized;

  // 4. WiFi config saved
  bool wifiOk = wifiConfigured;

  int fails = (!gpsOk) + (!gsmOk) + (!loraOk);  // WiFi unconfigured is a warning, not a fail

  // ── Serial output ────────────────────────────────────────────────────
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║       ⚙️  SYSTEM CHECK                 ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
  Serial.print(gpsOk  ? COLOR_GREEN : COLOR_YELLOW);
  Serial.printf("  GPS  [%s]  %s\n" COLOR_RESET, gpsOk  ? "OK" : "??", gpsOk  ? "Receiving NMEA" : "No data yet");
  Serial.print(gsmOk  ? COLOR_GREEN : COLOR_RED);
  Serial.printf("  GSM  [%s]  %s\n" COLOR_RESET, gsmOk  ? "OK" : "!!", gsmOk  ? "AT responsive"  : "No response");
  Serial.print(loraOk ? COLOR_GREEN : COLOR_RED);
  Serial.printf("  LORA [%s]  %s\n" COLOR_RESET, loraOk ? "OK" : "!!", loraOk ? "SF7 BW250 915MHz" : "Init FAILED");
  Serial.print(wifiOk ? COLOR_GREEN : COLOR_YELLOW);
  Serial.printf("  WIFI [%s]  %s\n" COLOR_RESET, wifiOk ? "OK" : "??", wifiOk ? saved_ssid.c_str() : "Not configured");
  Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
  if (fails == 0) Serial.println(COLOR_GREEN "  All systems ready!" COLOR_RESET);
  else            Serial.printf(COLOR_YELLOW "  %d issue(s) detected\n" COLOR_RESET, fails);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);

  // ── OLED ─────────────────────────────────────────────────────────────
  display.clear();
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 0, "-- System Check --");
  display.drawHorizontalLine(0, 12, 128);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(2, 14, String(gpsOk  ? "[OK]" : "[??]") + " GPS:  " + (gpsOk  ? "Active"     : "No data"));
  display.drawString(2, 26, String(gsmOk  ? "[OK]" : "[!!]") + " GSM:  " + (gsmOk  ? "AT OK"      : "No resp"));
  display.drawString(2, 38, String(loraOk ? "[OK]" : "[!!]") + " LoRa: " + (loraOk ? "SF10 BW125"  : "FAILED"));
  // ✅ Show WiFi SSID in system check
  String wifiLabel = wifiOk ? saved_ssid : "Not set";
  if (wifiLabel.length() > 14) wifiLabel = wifiLabel.substring(0, 14);
  display.drawString(2, 50, String(wifiOk ? "[OK]" : "[??]") + " WiFi:" + wifiLabel);
  display.display();
  delay(3000);
}

// -------- Setup -------- (FIXED DISPLAY VERSION)
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║    RECEIVER v2.0 - WiFi Config         ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
  
  // ✅ CRITICAL: Initialize Heltec FIRST (this powers on Vext internally)
  heltec_setup();
  delay(500);
  
  // ✅ CRITICAL: EXPLICITLY ensure Vext is LOW (power ON)
  pinMode(Vext, OUTPUT);
  digitalWrite(Vext, LOW);  // LOW = Display ON
  delay(500);
  
  Serial.println(COLOR_CYAN "🖥️  [DISPLAY] Initializing OLED..." COLOR_RESET);
  
  // ✅ Initialize display with same settings as lifevest
  display.init();
  display.flipScreenVertically();
  display.setContrast(255);
  display.clear();
  
  // ✅ Test display immediately
  display.setFont(ArialMT_Plain_16);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 20, "Receiver v2");
  display.setFont(ArialMT_Plain_10);
  display.drawString(64, 44, "Booting...");
  display.display();
  
  Serial.printf(COLOR_GREEN "✅ [DISPLAY] OLED initialized (Height: %d)\n" COLOR_RESET, display.getHeight());
  
  delay(2000);
  
  // Load saved configuration
  loadConfiguration();
  
  // Initialize GPS
  Serial.println(COLOR_CYAN "🛰️  [GPS] Initializing..." COLOR_RESET);
  // GPS INIT: 9600 baud
  Serial2.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(200);
  Serial2.println("$PMTK220,1000*1F");    // 1Hz fix rate (default)
  delay(150);
  Serial.println(COLOR_GREEN "✅ [GPS] Initialized at 9600 baud, 1Hz fix rate" COLOR_RESET);
  delay(1000);
  
  // Check if GPS is sending data
  Serial.println(COLOR_CYAN "🛰️  [GPS] Checking for data..." COLOR_RESET);
  delay(2000);  // Wait for GPS to send data
  
  int gpsCharsTest = 0;
  unsigned long testStart = millis();
  while (millis() - testStart < 2000) {
    if (Serial2.available()) {
      char c = Serial2.read();
      Serial.print(c);  // Print raw GPS data
      gpsCharsTest++;
    }
  }
  
  Serial.println();
  Serial.printf(COLOR_YELLOW "🛰️  [GPS] Received %d characters in 2 seconds\n" COLOR_RESET, gpsCharsTest);
  
  if (gpsCharsTest == 0) {
    Serial.println(COLOR_RED "❌ [GPS] NO DATA - Check:" COLOR_RESET);
    Serial.println(COLOR_RED "   1. GPS module powered?" COLOR_RESET);
    Serial.println(COLOR_RED "   2. Correct RX/TX pins?" COLOR_RESET);
    Serial.println(COLOR_RED "   3. Correct baud rate (try 115200)?" COLOR_RESET);
  } else if (gpsCharsTest < 50) {
    Serial.println(COLOR_YELLOW "⚠️  [GPS] Very little data - module may not be working" COLOR_RESET);
  } else {
    Serial.println(COLOR_GREEN "✅ [GPS] Data detected - waiting for valid fix..." COLOR_RESET);
  }
  
  // Initialize GSM
  // ⚠️ GSM_RESET_PIN (21) = RST_OLED — toggling it kills the OLED display!
  // Skipping hardware reset for now. GSM module auto-starts on power.
  // pinMode(GSM_RESET_PIN, OUTPUT);
  // digitalWrite(GSM_RESET_PIN, HIGH);
  // delay(40);
  // digitalWrite(GSM_RESET_PIN, LOW);
  // delay(150);
  // digitalWrite(GSM_RESET_PIN, HIGH);
  // delay(2000);
  
  Serial1.begin(9600, SERIAL_8N1, GSM_RX_PIN, GSM_TX_PIN);
  delay(2000);  // Give GSM module time to boot
  
  Serial.println(COLOR_GREEN "✅ [GSM] Module initialized" COLOR_RESET);
  gsmInitTime = millis();  // Record GSM init time
  
  // Initialize LoRa
  loraInit();
  runSystemCheck();  // ⚡ Show hardware status before WiFi/WS connection

  // ✅ Registration-state-based WiFi setup flow
  Serial.printf(COLOR_CYAN "🔐 Registration state: %s\n" COLOR_RESET, registrationState.c_str());
  
  if (registrationState == "wifi_unconfigured") {
    // No WiFi credentials — start ESP-Touch provisioning
    currentState = SCREEN_WIFI_SETUP;
    updateDisplay();
    Serial.println(COLOR_YELLOW "⚠️  WiFi not configured - starting ESP-Touch in 5s" COLOR_RESET);
    
    for (int i = 0; i < 50; i++) {
      heltec_loop();
      delay(100);
    }
    
    startESPTouch();
  } else if (registrationState == "registered" || registrationState == "wifi_connected" || registrationState == "unregistered") {
    // Has WiFi credentials — connect and then check registration
    currentState = SCREEN_CONNECTING;
    updateDisplay();
    
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // ⚡ Disable WiFi sleep for faster connection
    WiFi.begin(saved_ssid.c_str(), saved_password.c_str());
    
    Serial.printf(COLOR_CYAN "📶 Connecting to: %s\n" COLOR_RESET, saved_ssid.c_str());
    
    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 20) {  // ⚡ 20 attempts (was 30)
      heltec_loop();
      delay(300);  // ⚡ 300ms (was 500) = 6s total instead of 15s
      Serial.print(".");
      attempts++;
      
      // ✅ Update display every second - show WiFi name
      if (attempts % 3 == 0) {
        display.clear();
        display.setFont(ArialMT_Plain_10);
        display.setTextAlignment(TEXT_ALIGN_CENTER);
        display.drawString(64, 2, "Connecting WiFi");
        display.drawLine(0, 14, 128, 14);
        
        display.setTextAlignment(TEXT_ALIGN_LEFT);
        display.drawString(4, 18, "SSID: " + saved_ssid);
        display.drawString(4, 32, "Attempt " + String(attempts) + "/20");
        
        static uint8_t dotAnim2 = 0;
        dotAnim2 = (dotAnim2 + 1) % 4;
        String dots = "";
        for (int i = 0; i < dotAnim2; i++) dots += ".";
        display.drawString(4, 46, "Please wait" + dots);
        
        display.display();
      }
    }
    
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println();
      Serial.printf(COLOR_GREEN "✅ WiFi connected: %s\n" COLOR_RESET, WiFi.localIP().toString().c_str());
      
      // Show connection success on display
      display.clear();
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 10, "WiFi Connected!");
      display.drawString(64, 24, saved_ssid);
      display.drawString(64, 38, WiFi.localIP().toString());
      display.display();
      
      for (int i = 0; i < 20; i++) {
        heltec_loop();
        delay(100);
      }
      
      // ✅ Connect to WebSocket
      Serial.println(COLOR_CYAN "🌐 [WS] Attempting connection..." COLOR_RESET);
      
      display.clear();
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 5, "Connecting");
      display.drawLine(0, 18, 128, 18);
      display.setTextAlignment(TEXT_ALIGN_LEFT);
      display.drawString(4, 24, "WebSocket...");
      display.drawString(4, 36, WS_SERVER);
      display.display();
      
      // Keep display alive during connection
      for (int i = 0; i < 10; i++) {
        heltec_loop();
        delay(100);
      }
      
      connectWS();
      
      if (!wsConnected) {
        Serial.println(COLOR_YELLOW "⚠️  [WS] Connection failed - will retry in loop()" COLOR_RESET);
      
      display.clear();
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 5, "WebSocket");
      display.drawLine(0, 18, 128, 18);
      display.setTextAlignment(TEXT_ALIGN_LEFT);
      display.drawString(4, 24, "Connection Failed");
      display.drawString(4, 36, "Will retry in");
      display.drawString(4, 48, "main loop...");
      display.display();
      
      for (int i = 0; i < 20; i++) {
        heltec_loop();
        delay(100);
      }
      
      currentState = SCREEN_CONNECTING;
    } else {
      Serial.println(COLOR_GREEN "✅ [WS] Connected successfully!" COLOR_RESET);
      
      display.clear();
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 5, "WebSocket");
      display.drawLine(0, 18, 128, 18);
      display.setTextAlignment(TEXT_ALIGN_LEFT);
      display.drawString(4, 24, "✓ Connected!");
      display.drawString(4, 36, "Server: " + String(WS_SERVER));
      display.drawString(4, 48, "Port: " + String(WS_PORT));
      display.display();
      
      for (int i = 0; i < 20; i++) {
        heltec_loop();
        delay(100);
      }
      
        // ✅ Use registrationState to decide next step
        if (registrationState == "registered") {
          Serial.println(COLOR_CYAN "🔐 NVS says registered — verifying with server..." COLOR_RESET);
          
          // ✅ Reset flag BEFORE verify — server must confirm
          deviceRegistered = false;
          
          // Re-verify with server to catch remote deletions while offline
          verifyDeviceWithServer();
          for (int i = 0; i < 30; i++) {  // 3 seconds for server response
            heltec_loop();
            ws.poll();
            delay(100);
          }
          
          if (deviceRegistered) {
            Serial.println(COLOR_GREEN "✅ Server confirmed registration" COLOR_RESET);
            currentState = SCREEN_LORA_STATUS;
          } else {
            // Server rejected — was deregistered while offline
            registrationState = "wifi_connected";
            saveConfiguration();
            currentState = SCREEN_DEVICE_SETUP;
          }
        } else {
          // wifi_connected or unregistered — show setup screen
          Serial.println(COLOR_YELLOW "⚠️  Device not registered - showing setup screen" COLOR_RESET);
          
          display.clear();
          display.setFont(ArialMT_Plain_10);
          display.setTextAlignment(TEXT_ALIGN_CENTER);
          display.drawString(64, 10, "Not Registered");
          display.drawString(64, 26, "ID:  " + String(DEVICE_ID));
          display.drawString(64, 40, "Key: " + String(DEVICE_KEY));
          display.display();
          
          for (int i = 0; i < 20; i++) {
            heltec_loop();
            delay(100);
          }
          
          currentState = SCREEN_DEVICE_SETUP;
        }
      }
    } else {
      Serial.println(COLOR_RED "\n❌ WiFi connection failed" COLOR_RESET);
      
      display.clear();
      display.setFont(ArialMT_Plain_10);
      display.setTextAlignment(TEXT_ALIGN_CENTER);
      display.drawString(64, 10, "WiFi Failed!");
      display.drawString(64, 24, "Restarting setup...");
      display.display();
      
      // ✅ Keep display alive during 2-second message
      for (int i = 0; i < 20; i++) {
        heltec_loop();
        delay(100);
      }
      
      wifiConfigured = false;
      registrationState = "wifi_unconfigured";
      saveConfiguration();
      startESPTouch();
    }
  }
  
  displayOn = true;
  updateDisplay();
  
  Serial.println(COLOR_GREEN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_GREEN "║         ✅ SETUP COMPLETE!             ║" COLOR_RESET);
  Serial.println(COLOR_GREEN "╠════════════════════════════════════════╣" COLOR_RESET);
  Serial.printf(COLOR_CYAN "║  Display:      %s\n" COLOR_RESET, display.getHeight() > 0 ? "✓ Active" : "✗ Inactive");
  Serial.printf(COLOR_CYAN "║  Display State: %d\n" COLOR_RESET, currentState);
  Serial.printf(COLOR_CYAN "║  DisplayOn:    %s\n" COLOR_RESET, displayOn ? "true" : "false");
  Serial.printf(COLOR_CYAN "║  WiFi:         %s\n" COLOR_RESET, WiFi.status() == WL_CONNECTED ? "✓ Connected" : "✗ Disconnected");
  Serial.printf(COLOR_CYAN "║  WebSocket:    %s\n" COLOR_RESET, wsConnected ? "✓ Connected" : "✗ Disconnected");
  Serial.println(COLOR_GREEN "╚════════════════════════════════════════╝\n" COLOR_RESET);
  Serial.println(COLOR_YELLOW "🔄 Entering main loop...\n" COLOR_RESET);
}

// ✅ Also add this helper function to debug display issues:
void testDisplay() {
  Serial.println(COLOR_CYAN "🧪 Testing display..." COLOR_RESET);
  
  display.clear();
  display.setFont(ArialMT_Plain_16);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 20, "TEST");
  display.setFont(ArialMT_Plain_10);
  display.drawString(64, 40, "Display OK");
  display.display();
  
  Serial.println(COLOR_GREEN "✅ Display test complete" COLOR_RESET);
}

// ✅ Update loop() to add display refresh checks
void loop() {
  // ✅ DEBUG: Print loop iteration every 5 seconds
  static uint32_t lastLoopDebug = 0;
  if (millis() - lastLoopDebug > 5000) {
    lastLoopDebug = millis();
    Serial.printf(COLOR_MAGENTA "[LOOP] Running... (state=%d, displayOn=%d)\n" COLOR_RESET, 
                  currentState, displayOn);
  }
  
  // ✅ CRITICAL: Call heltec_loop() FIRST (keeps display controller alive)
  heltec_loop();
  
  // ✅ CRITICAL: Ensure Vext stays LOW (display powered)
  static uint32_t lastVextCheck = 0;
  static bool displayReinitialized = false;
  
  if (millis() - lastVextCheck > 10000) {  // Check every 10 seconds
    lastVextCheck = millis();
    pinMode(Vext, OUTPUT);
    digitalWrite(Vext, LOW);  // Ensure power stays ON
    // Vext check log removed to reduce serial spam
  }
  
  // ✅ FIX: Re-initialize display ONCE after setup() completes
  if (!displayReinitialized && millis() > 5000) {
    displayReinitialized = true;
    Serial.println(COLOR_YELLOW "[DISPLAY] Re-initializing display after setup..." COLOR_RESET);
    
    display.init();
    display.flipScreenVertically();
    display.setContrast(255);
    display.clear();
    display.display();
    
    Serial.println(COLOR_GREEN "[DISPLAY] Re-initialization complete!" COLOR_RESET);
  }
  
  // Declare static variables OUTSIDE switch statement
  static uint32_t wifiSetupStart = 0;
  static uint32_t lastRegCheck = 0;
  static uint32_t lastScreenChange = 0;
  static uint32_t lastDisplayRefresh = 0;  // ✅ NEW: Force display refresh
  
  // ✅ NEW: Force display refresh every 500ms (like lifevest)
  if (millis() - lastDisplayRefresh > 500 && !isTransitioning) {
    lastDisplayRefresh = millis();
    if (displayOn) {
      updateDisplay();
    }
  }
  
  // State-based logic
  switch (currentState) {
    case SCREEN_WIFI_SETUP:
      // Waiting for WiFi config - auto-start ESP-Touch after 5 seconds
      if (wifiSetupStart == 0) {
        wifiSetupStart = millis();
        updateDisplay();  // ✅ Ensure display updates
      }
      
      if (millis() - wifiSetupStart > 5000) {
        wifiSetupStart = 0;  // Reset for next time
        startESPTouch();
      }
      // ✅ NON-BLOCKING: No delay needed
      break;
      
    case SCREEN_DEVICE_SETUP:
      // Waiting for device registration — keep WS alive and poll
      if (WiFi.status() == WL_CONNECTED) {
        if (wsConnected) {
          if (!ws.available()) {
            wsConnected = false;
          } else {
            ws.poll();
          }
        }
        
        // Reconnect WS if needed
        if (!wsConnected && millis() - lastWsTry > 5000) {
          lastWsTry = millis();
          connectWS();
        }
        
        // Periodically re-check registration with server
        if (wsConnected && millis() - lastRegCheck > 10000) {
          lastRegCheck = millis();
          checkDeviceRegistration();
        }
      }
      // ✅ NON-BLOCKING: No delay needed
      break;
      
    case SCREEN_CONNECTING:
    case SCREEN_LORA_STATUS:
    case SCREEN_SOS_ALERT:  // SOS state kept but screen stays on LORA_STATUS
      
      // ✅ SOS auto-clear (non-blocking)
      if (currentSOS.active) {
        if (millis() - currentSOS.timestamp > 120000) {
          currentSOS.active = false;
          sosInProgress = false;
        }
      }
      
      if (WiFi.status() != WL_CONNECTED) {
        Serial.println(COLOR_YELLOW "[WiFi] Reconnecting..." COLOR_RESET);
        wsConnected = false;
        WiFi.reconnect();
        currentState = SCREEN_CONNECTING;
        updateDisplay();
        // ✅ NON-BLOCKING: Return immediately, WiFi reconnect happens in background
        return;
      }
      
      if (wsConnected) {
        if (!ws.available()) {
          Serial.println(COLOR_RED "❌ [WS] Connection lost" COLOR_RESET);
          wsConnected = false;
          currentState = SCREEN_CONNECTING;
          updateDisplay();
        } else {
          ws.poll();
        }
      }
      
      if (!wsConnected && WiFi.status() == WL_CONNECTED && millis() - lastWsTry > 5000) {
        lastWsTry = millis();
        Serial.println(COLOR_YELLOW "🔄 [WS] Reconnecting..." COLOR_RESET);
        connectWS();
        
        if (wsConnected && currentState == SCREEN_CONNECTING) {
          currentState = SCREEN_LORA_STATUS;
          updateDisplay();
        }
      }
      
      // ✅ NON-BLOCKING: Process all subsystems every loop iteration
      uint32_t now = millis();
      handleGPS(now);
      handleGSM(now);
      
      broadcastReceiverPhone();
      processSMSQueue();
      receiveAndDecompress();
      
      // ✅ PRIORITY BUFFER: Process buffered packets (highest priority first)
      processPacketBuffer();
      
      // ✅ INCOMING SMS: Check for GSM fallback messages from lifevests
      checkIncomingSMS(now);
      
      // ✅ LORA COMMAND RETRY: Keep sending reset_sos/false_alarm until LIFE confirms em=0
      if (pendingCmd.active) {
        if (millis() - pendingCmd.lastSendMs >= LORA_CMD_RETRY_INTERVAL_MS) {
          pendingCmd.lastSendMs = millis();
          pendingCmd.attempts++;
          
          if (pendingCmd.attempts > LORA_CMD_MAX_RETRIES) {
            Serial.printf(COLOR_RED "❌ [LORA] Gave up on %s after %d attempts\n" COLOR_RESET,
                          pendingCmd.command.c_str(), LORA_CMD_MAX_RETRIES);
            pendingCmd.active = false;
          } else {
            JsonDocument loraDoc;
            loraDoc["target_id"] = pendingCmd.targetId;
            loraDoc["target_key"] = pendingCmd.targetKey;
            loraDoc["command"] = pendingCmd.command;
            
            String loraJson;
            serializeJson(loraDoc, loraJson);
            
            int state = radio.transmit((uint8_t*)loraJson.c_str(), loraJson.length());
            radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
            
            if (state == RADIOLIB_ERR_NONE) {
              Serial.printf(COLOR_YELLOW "📡 [LORA RETRY %d/%d] %s → %s sent OK\n" COLOR_RESET,
                            pendingCmd.attempts, LORA_CMD_MAX_RETRIES,
                            pendingCmd.command.c_str(), pendingCmd.targetId.c_str());
            } else {
              Serial.printf(COLOR_RED "❌ [LORA RETRY %d/%d] TX failed: %d\n" COLOR_RESET,
                            pendingCmd.attempts, LORA_CMD_MAX_RETRIES, state);
            }
          }
        }
      }
      
      // ✅ GEOFENCE BREACH CONTINUOUS VIBRATION
      if (geofenceBreachActive) {
        if (millis() - lastVibrateMs >= VIBRATE_INTERVAL_MS) {
          lastVibrateMs = millis();
          
          // Log alert (receiver doesn't have vibrator hardware)
          Serial.printf(COLOR_YELLOW "🔔 [ALERT] Geofence breach for %s\n" COLOR_RESET, breachDeviceID.c_str());
        }
      }
      
      if (millis() - lastDisplayUpdate >= DISPLAY_REFRESH_MS && !isTransitioning) {
        lastDisplayUpdate = millis();
        updateDisplay();
      }
      
      if (millis() - lastUploadMs >= UPLOAD_INTERVAL_MS) {
        lastUploadMs = millis();
        uploadData();
      }
      
      break;
  }
  
  // ✅ NON-BLOCKING: Minimal yield for system tasks
  // heltec_delay(10);  // Removed - subsystems now truly non-blocking
}

// -------- SMS Queue Management --------
void queueSMS(String phoneNumber, String message) {
  Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
  Serial.println(COLOR_CYAN "║       📱 QUEUEING SMS                  ║" COLOR_RESET);
  Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
  
  if (phoneNumber.length() == 0 || message.length() == 0) {
    Serial.println(COLOR_RED "║  ❌ Invalid phone or message          ║" COLOR_RESET);
    Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
    return;
  }
  
  // Check if queue is full
  int nextHead = (smsQueueHead + 1) % MAX_SMS_QUEUE;
  if (nextHead == smsQueueTail) {
    Serial.println(COLOR_RED "║  ❌ Queue full - dropping message     ║" COLOR_RESET);
    Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
    return;
  }
  
  // Add to queue
  smsQueue[smsQueueHead].phoneNumber = phoneNumber;
  smsQueue[smsQueueHead].message = message;
  smsQueue[smsQueueHead].sent = false;
  
  Serial.printf(COLOR_WHITE "║  To: %s\n" COLOR_RESET, phoneNumber.c_str());
  Serial.printf(COLOR_WHITE "║  Message Length: %d chars\n" COLOR_RESET, message.length());
  Serial.printf(COLOR_WHITE "║  Queue Position: %d\n" COLOR_RESET, smsQueueHead);
  Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝" COLOR_RESET);
  
  smsQueueHead = nextHead;
  
  Serial.printf(COLOR_GREEN "✅ [SMS QUEUE] Added to position %d (Head: %d, Tail: %d)\n\n" COLOR_RESET, 
                smsQueueHead - 1, smsQueueHead, smsQueueTail);
}

void processSMSQueue() {
  static uint32_t lastSMSProcess = 0;
  static uint32_t lastQueueDebug = 0;
  
  // ✅ Debug: Show queue status every 10 seconds
  if (millis() - lastQueueDebug > 10000) {
    lastQueueDebug = millis();
    int queueSize = (smsQueueHead >= smsQueueTail) ? 
                    (smsQueueHead - smsQueueTail) : 
                    (MAX_SMS_QUEUE - smsQueueTail + smsQueueHead);
    if (queueSize > 0) {
      Serial.printf(COLOR_YELLOW "[SMS QUEUE] %d message(s) waiting (Head: %d, Tail: %d)\n" COLOR_RESET, 
                    queueSize, smsQueueHead, smsQueueTail);
    }
  }
  
  // Process one SMS every 5 seconds
  if (millis() - lastSMSProcess < 5000) return;
  lastSMSProcess = millis();
  
  // Check if queue is empty
  if (smsQueueHead == smsQueueTail) {
    static uint32_t lastEmptyDebug = 0;
    if (millis() - lastEmptyDebug > 30000) {  // Debug every 30 seconds
      lastEmptyDebug = millis();
      Serial.println(COLOR_GRAY "[SMS QUEUE] Empty - no messages to send" COLOR_RESET);
    }
    return;
  }
  
  // Get next SMS from queue
  SMSCommand& sms = smsQueue[smsQueueTail];
  
  if (!sms.sent) {
    Serial.println(COLOR_CYAN "\n╔════════════════════════════════════════╗" COLOR_RESET);
    Serial.println(COLOR_CYAN "║       📱 PROCESSING SMS QUEUE          ║" COLOR_RESET);
    Serial.println(COLOR_CYAN "╠════════════════════════════════════════╣" COLOR_RESET);
    Serial.printf(COLOR_WHITE "║  Queue Position: %d\n" COLOR_RESET, smsQueueTail);
    Serial.printf(COLOR_WHITE "║  To: %s\n" COLOR_RESET, sms.phoneNumber.c_str());
    Serial.printf(COLOR_CYAN "║  Message: %s\n" COLOR_RESET, sms.message.c_str());
    Serial.printf(COLOR_WHITE "║  GSM Number: %s\n" COLOR_RESET, gsmNumber.c_str());
    Serial.printf(COLOR_WHITE "║  Signal: %d dBm\n" COLOR_RESET, csqToDbm(gsmCSQ));
    Serial.println(COLOR_CYAN "╚════════════════════════════════════════╝\n" COLOR_RESET);
    
    // Send SMS via GSM
    sendSMSCommand(sms.phoneNumber, sms.message);
    
    sms.sent = true;
    Serial.println(COLOR_GREEN "✅ [SMS QUEUE] Message marked as sent\n" COLOR_RESET);
  }
  
  // Move to next item in queue
  smsQueueTail = (smsQueueTail + 1) % MAX_SMS_QUEUE;
  Serial.printf(COLOR_GRAY "[SMS QUEUE] Advanced to next position (new tail: %d)\n\n" COLOR_RESET, smsQueueTail);
}

void broadcastReceiverPhone() {
  static uint32_t lastBroadcast = 0;
  
  // Broadcast receiver phone number every 30 seconds
  if (millis() - lastBroadcast < 30000) return;
  lastBroadcast = millis();
  
  if (!wsConnected) return;
  
  // Only broadcast if we have a valid GSM number
  if (gsmNumber == "N/A" || gsmNumber.length() < 10) return;
  
  JsonDocument doc;
  doc["type"] = "receiver_phone";
  doc["device_id"] = DEVICE_ID;
  doc["phone_number"] = gsmNumber;
  doc["timestamp"] = getTimestamp();
  
   
  String json;
  serializeJson(doc, json);
  
  ws.send(json);
  
  Serial.printf(COLOR_GRAY "📱 [WS] Broadcast receiver phone: %s\n" COLOR_RESET, gsmNumber.c_str());
}