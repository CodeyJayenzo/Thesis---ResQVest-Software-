#include <Arduino.h>
#include <TinyGPS++.h>
#include <Wire.h>
#include <ArduinoJson.h>
#include <heltec_unofficial.h>
#include <SPI.h>
#include <time.h>

extern SX1262 radio;
extern TwoWire Wire1;

// -------- Configuration --------
static const char* DEVICE_ID = "lifev01";
static const char* DEVICE_KEY = "key123";

// LoRa Configuration
static const float  LORA_FREQUENCY         = 915.0f;
static const float  LORA_BANDWIDTH         = 125.0f;
static const int    LORA_SPREADING_FACTOR  = 9;
static const int    LORA_POWER             = 15;

static const uint32_t TELEMETRY_INTERVAL_MS = 5000;
static const uint32_t DISPLAY_REFRESH_MS = 500;
static const uint32_t MAG_READ_INTERVAL_MS = 100;

// GPS (UART2)
static const int GPS_RX_PIN = 6;
static const int GPS_TX_PIN = 7;
static const int GPS_BAUD   = 9600;

// GSM (UART1)
static const int GSM_RX_PIN = 19;
static const int GSM_TX_PIN = 20;
static const int GSM_RESET_PIN = 21;

// Magnetometer I2C
static const int I2C_SDA_PIN = 41;
static const int I2C_SCL_PIN = 42;
#define HMC5883L_ADDR 0x1E

// ✅ RENAMED to avoid conflict with heltec library
static const int BUZZER_PIN = 1;
static const int LIFEVEST_LED = 3;  // Changed from LED_PIN
static const int VIBRATOR_PIN = 4;
static const int SOS_BUTTON_PIN = 38;

// -------- Battery Configuration --------
static constexpr float BATTERY_V_EMPTY = 3.30f;
static constexpr float BATTERY_V_FULL  = 3.90f;
static constexpr float CHARGING_VOLTAGE_THRESHOLD = 4.00f;
static constexpr float CHARGING_VOLTAGE_OFFSET = 0.15f;
static constexpr int BATTERY_UPDATE_INTERVAL_MS = 2000;

// ✅ Battery state variables - UPDATED
float filteredVoltage = 3.7f;
float lastRawVoltage = 3.7f;
int displayedBatteryPercent = 0;
int lastCalculatedPercent = 0;  // ✅ ADD THIS - separate calculated vs displayed
bool isCharging = false;
uint32_t lastBatteryUpdateMs = 0;
const float FILTER_ALPHA = 0.05f;  // ✅ CHANGED from 0.1f to 0.05f (more smoothing)
const int PERCENT_CHANGE_THRESHOLD = 3;  // ✅ ADD THIS - require 3% change minimum

// Voltage history for debugging/trending
static const int VOLTAGE_HISTORY_SIZE = 10;
float voltageHistory[VOLTAGE_HISTORY_SIZE];
int voltageHistoryIndex = 0;

// -------- Display State --------
uint8_t currentScreen = 0;
bool displayOn = true;
const uint8_t TOTAL_SCREENS = 6;
String lastLoraStatus = "Idle";
String sosStatus = "Idle";
uint32_t lastDisplayUpdate = 0;
bool isTransitioning = false;
uint32_t packetsSent = 0;

// -------- State --------
TinyGPSPlus gps;
bool   gpsValid = false;
double gpsLat = 0.0, gpsLng = 0.0;
String gpsFixStatus = "No Fix";
uint32_t lastGpsUpdateMs = 0;

String gsmStatus = "init";
String gsmNumber = "Unavailable";
String gsmSignal = "No Signal";
int    gsmCSQ    = -1;
uint32_t lastGsmMs = 0;
uint8_t gsmStep = 0;
String gsmLine;

// Magnetometer
int16_t magX = 0, magY = 0, magZ = 0;
bool magDataValid = false;
uint32_t lastMagReadMs = 0;

uint32_t nextTelemetryMs = 0;
String lastError = "None";
bool loraInitialized = false;

// ✅ Emergency mode state
bool emergencyModeActive = false;
uint32_t emergencyStartTime = 0;
uint32_t lastEmergencySendMs = 0;
uint32_t emergencySendCount = 0;
static const uint32_t EMERGENCY_SEND_INTERVAL = 10000;
bool lastSendWasSMS = false;

String receiverPhoneNumber = "";
bool sosActive = false;
uint32_t lastSosMs = 0;
volatile bool loraRxFlag = false;
static const uint32_t SOS_DEBOUNCE_MS = 2000;

// -------- Forward Declarations --------
void gpsTask();
void gsmTask();
bool readMagnetometer();
bool initMagnetometer();
void loraInit();
void loraTask();
void updateDisplay();
void slideTransition(uint8_t fromScreen, uint8_t toScreen);
void handleCommand(String cmd);
void triggerPin(int pin, uint32_t durationMs);
void sendSOS();
void sendSMS(String message);
void checkEmergencyMode();
String getBatteryStatus();
void updateBatteryState();
void IRAM_ATTR onDio1();
void checkSOSButton();  // ✅ ADD THIS

// -------- Magnetometer Helpers --------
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

// -------- Utility --------
static int batteryPercent(float v) {
  if (v <= BATTERY_V_EMPTY) return 0;
  if (v >= BATTERY_V_FULL) return 100;
  
  // ✅ Use non-linear curve for more realistic battery behavior
  // LiPo batteries have a flatter discharge curve in the middle
  float normalized = (v - BATTERY_V_EMPTY) / (BATTERY_V_FULL - BATTERY_V_EMPTY);
  
  // Apply slight curve (makes 80-100% range more stable)
  float curved = pow(normalized, 0.9f);
  
  int percent = (int)(curved * 100.0f + 0.5f);
  return constrain(percent, 0, 100);
}

static String csqToDbm(int csq) {
  if (csq < 0 || csq > 31) return "No Sig";
  int dbm = (2 * csq) - 113;
  char buf[16];
  snprintf(buf, sizeof(buf), "%ddBm", dbm);
  return String(buf);
}

static String getTimestamp() {
  unsigned long ms = millis();
  unsigned long seconds = ms / 1000;
  unsigned long minutes = seconds / 60;
  unsigned long hours = minutes / 60;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", hours % 24, minutes % 60, seconds % 60);
  return String(buf);
}

// ✅ Battery Functions
void addVoltageToHistory(float voltage) {
  voltageHistory[voltageHistoryIndex] = voltage;
  voltageHistoryIndex = (voltageHistoryIndex + 1) % VOLTAGE_HISTORY_SIZE;
}

float getAverageVoltage() {
  float sum = 0;
  int count = 0;
  for (int i = 0; i < VOLTAGE_HISTORY_SIZE; i++) {
    if (voltageHistory[i] > 0) {
      sum += voltageHistory[i];
      count++;
    }
  }
  return (count > 0) ? (sum / count) : filteredVoltage;
}

void updateBatteryState() {
  if (millis() - lastBatteryUpdateMs < BATTERY_UPDATE_INTERVAL_MS) {
    return;
  }
  
  lastBatteryUpdateMs = millis();
  float rawVoltage = heltec_vbat();
  
  // ✅ Ignore invalid readings
  if (rawVoltage < 2.5f || rawVoltage > 4.5f) {
    Serial.println("[BAT] Invalid reading, skipping");
    return;
  }
  
  // Detect charging with hysteresis
  if (rawVoltage >= CHARGING_VOLTAGE_THRESHOLD && !isCharging) {
    isCharging = true;
    Serial.println("[BAT] Charging detected");
  } else if (rawVoltage < (CHARGING_VOLTAGE_THRESHOLD - 0.15f) && isCharging) {
    isCharging = false;
    Serial.println("[BAT] Charging stopped");
  }
  
  // Apply charging voltage offset correction
  float correctedVoltage = rawVoltage;
  if (isCharging && rawVoltage > BATTERY_V_FULL) {
    correctedVoltage = rawVoltage - CHARGING_VOLTAGE_OFFSET;
    if (correctedVoltage > BATTERY_V_FULL) {
      correctedVoltage = BATTERY_V_FULL;
    }
  }
  
  // ✅ ENHANCED exponential smoothing filter
  // Alpha = 0.05 means 95% old value, 5% new value (very smooth, slow response)
  if (lastRawVoltage == 0 || abs(correctedVoltage - lastRawVoltage) > 0.5f) {
    // First reading or huge jump - accept immediately
    filteredVoltage = correctedVoltage;
  } else {
    // Normal filtering
    filteredVoltage = (lastRawVoltage * (1.0f - FILTER_ALPHA)) + (correctedVoltage * FILTER_ALPHA);
  }
  
  lastRawVoltage = filteredVoltage;
  addVoltageToHistory(filteredVoltage);
  
  // ✅ Calculate new percentage
  int newPercent = batteryPercent(filteredVoltage);
  
  // ✅ IMPROVED: Only update display if change is significant
  if (displayedBatteryPercent == 0) {
    // First reading
    displayedBatteryPercent = newPercent;
    lastCalculatedPercent = newPercent;
  } else {
    // Check if change is significant enough
    int percentDiff = abs(newPercent - displayedBatteryPercent);
    
    if (percentDiff >= PERCENT_CHANGE_THRESHOLD) {
      // Large change - update immediately
      displayedBatteryPercent = newPercent;
      lastCalculatedPercent = newPercent;
      Serial.printf("[BAT] Display updated: %d%% (change: %d%%)\n", displayedBatteryPercent, percentDiff);
    } else {
      // Small change - track but don't display yet
      lastCalculatedPercent = newPercent;
    }
    
    // ✅ Special case: if stuck at same calculated value for 10 seconds, update display
    static uint32_t lastPercentChangeMs = 0;
    static int stablePercent = newPercent;
    
    if (newPercent != stablePercent) {
      stablePercent = newPercent;
      lastPercentChangeMs = millis();
    } else if (millis() - lastPercentChangeMs > 10000 && newPercent != displayedBatteryPercent) {
      // Value has been stable for 10 seconds, update display
      displayedBatteryPercent = newPercent;
      Serial.printf("[BAT] Stable update: %d%%\n", displayedBatteryPercent);
    }
  }
  
  // ✅ Debug output every 10 seconds (more detailed)
  static uint32_t lastDebugMs = 0;
  if (millis() - lastDebugMs >= 10000) {
    lastDebugMs = millis();
    Serial.printf("[BAT] Raw:%.2fV Corrected:%.2fV Filtered:%.2fV Calc:%d%% Display:%d%% %s Avg:%.2fV\n",
                  rawVoltage, correctedVoltage, filteredVoltage, 
                  lastCalculatedPercent, displayedBatteryPercent,
                  isCharging ? "CHG" : "DIS", getAverageVoltage());
  }
}

String getBatteryStatus() {
  if (isCharging) return "Charging";
  else if (displayedBatteryPercent >= 100) return "Full";
  else if (displayedBatteryPercent <= 10) return "Low";
  else return "Normal";
}

void drawBattery() {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_RIGHT);
  String batText = String(displayedBatteryPercent) + "%";
  if (isCharging) {
    batText = "⚡" + batText;
  }
  display.drawString(128, 0, batText);
}

// -------- Display Functions --------
void drawScreen1(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "GSM");
  display.drawString(offsetX, 14, "Sig: " + gsmSignal);
  
  String phoneShort = gsmNumber;
  if (phoneShort.length() > 14) phoneShort = phoneShort.substring(0, 14);
  display.drawString(offsetX, 26, "Tel: " + phoneShort);
  
  display.drawString(offsetX, 38, "Sts: " + gsmStatus);
  display.drawString(offsetX, 50, "SOS: " + sosStatus);
}

void drawScreen2(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "LoRa");
  display.drawString(offsetX, 14, "TX: " + lastLoraStatus);
  display.drawString(offsetX, 26, String(LORA_FREQUENCY, 1) + "MHz");
  display.drawString(offsetX, 38, "Pkts: " + String(packetsSent));
  display.drawString(offsetX, 50, "Pwr: " + String(LORA_POWER) + "dBm");
}

void drawScreen3(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "GPS+Mag");
  
  if (gpsValid) {
    display.drawString(offsetX, 14, "Lat:" + String(gpsLat, 4));
    display.drawString(offsetX, 26, "Lon:" + String(gpsLng, 4));
    display.drawString(offsetX, 38, "Fix: " + gpsFixStatus);
  } else {
    display.drawString(offsetX, 14, "GPS: " + gpsFixStatus);
  }
  
  if (magDataValid) {
    String dir = getDirection(magY, magX);
    String orient = getOrientation(magZ);
    display.drawString(offsetX, 50, dir + " " + orient);
  } else {
    display.drawString(offsetX, 50, "Mag: --");
  }
}

void drawScreen4(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "Device");
  display.drawString(offsetX, 14, "ID: " + String(DEVICE_ID));
  display.drawString(offsetX, 26, "Key: " + String(DEVICE_KEY));
  display.drawString(offsetX, 38, String(filteredVoltage, 2) + "V " + getBatteryStatus());
  display.drawString(offsetX, 50, String(displayedBatteryPercent) + "% (" + String(LORA_FREQUENCY, 1) + "MHz)");
}

void drawScreen5(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  
  // Header
  display.drawString(offsetX, 0, "EMERGENCY MODE");
  
  if (emergencyModeActive) {
    // Status
    display.drawString(offsetX, 12, "Status: ACTIVE");
    
    // Elapsed time
    uint32_t elapsed = (millis() - emergencyStartTime) / 1000;
    uint32_t mins = elapsed / 60;
    uint32_t secs = elapsed % 60;
    display.drawString(offsetX, 24, String("Time: ") + String(mins) + "m " + String(secs) + "s");
    
    // Send count
    display.drawString(offsetX, 36, "Sent: " + String(emergencySendCount));
    
    // Mode
    if (lastSendWasSMS) {
      display.drawString(offsetX, 48, "Via: SMS");
    } else {
      display.drawString(offsetX, 48, "Via: LoRa");
    }
  } else {
    // Standby mode
    display.drawString(offsetX, 12, "Status: STANDBY");
    display.drawString(offsetX, 24, "Press SOS BTN 2x");  // ✅ Changed
    display.drawString(offsetX, 36, "(Pin 38) to");        // ✅ Changed
    display.drawString(offsetX, 48, "activate/stop");
  }
}

void drawScreen6(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "System");
  display.drawString(offsetX, 14, "LifeVest Active");
  display.drawString(offsetX, 26, "TX:" + String(TELEMETRY_INTERVAL_MS / 1000) + "s");
  
  if (lastError != "None") {
    display.drawString(offsetX, 38, "Err");
  } else if (!gpsValid) {
    display.drawString(offsetX, 38, "NoGPS");
  } else if (!magDataValid) {
    display.drawString(offsetX, 38, "NoMag");
  } else {
    display.drawString(offsetX, 38, "OK");
  }
  
  display.drawString(offsetX, 50, "Up:" + String(millis() / 1000) + "s");
}

void slideTransition(uint8_t fromScreen, uint8_t toScreen) {
  isTransitioning = true;
  
  for (int x = 0; x <= 128; x += 32) {
    display.clear();
    
    switch (fromScreen) {
      case 0: drawScreen1(-x); break;
      case 1: drawScreen2(-x); break;
      case 2: drawScreen3(-x); break;
      case 3: drawScreen4(-x); break;
      case 4: drawScreen5(-x); break;
      case 5: drawScreen6(-x); break;
    }
    
    switch (toScreen) {
      case 0: drawScreen1(128 - x); break;
      case 1: drawScreen2(128 - x); break;
      case 2: drawScreen3(128 - x); break;
      case 3: drawScreen4(128 - x); break;
      case 4: drawScreen5(128 - x); break;
      case 5: drawScreen6(128 - x); break;
    }
    
    drawBattery();
    display.display();
    delay(8);
  }
  
  isTransitioning = false;
}

void updateDisplay() {
  if (!displayOn) {
    display.clear();
    display.display();
    return;
  }
  
  display.clear();
  
  switch (currentScreen) {
    case 0: drawScreen1(0); break;
    case 1: drawScreen2(0); break;
    case 2: drawScreen3(0); break;
    case 3: drawScreen4(0); break;
    case 4: drawScreen5(0); break;
    case 5: drawScreen6(0); break;
  }
  
  drawBattery();
  display.display();
}

// -------- Button Handling --------
void handleButton() {
  // ✅ SIMPLIFIED - Only handle screen navigation and display toggle
  if (button.isSingleClick()) {
    if (displayOn && !isTransitioning) {
      uint8_t oldScreen = currentScreen;
      currentScreen = (currentScreen + 1) % TOTAL_SCREENS;
      slideTransition(oldScreen, currentScreen);
    }
  }
  
  if (button.isDoubleClick()) {
    // ✅ Only toggle display on/off
    displayOn = !displayOn;
    updateDisplay();
    Serial.println(displayOn ? "[DISPLAY] On" : "[DISPLAY] Off");
  }
}

// ✅ NEW FUNCTION - Check SOS button (pin 38) for emergency mode
void checkSOSButton() {
  static uint32_t lastButtonStateChange = 0;
  static int lastButtonState = HIGH;
  static int buttonPressCount = 0;
  static uint32_t firstPressTime = 0;
  
  int currentState = digitalRead(SOS_BUTTON_PIN);
  
  // Debounce
  if (currentState != lastButtonState) {
    lastButtonStateChange = millis();
  }
  
  if ((millis() - lastButtonStateChange) > 50) {  // 50ms debounce
    // Button was pressed (LOW = pressed because of INPUT_PULLUP)
    if (currentState == LOW && lastButtonState == HIGH) {
      if (buttonPressCount == 0) {
        firstPressTime = millis();
      }
      buttonPressCount++;
      
      Serial.printf("[SOS BTN] Press count: %d\n", buttonPressCount);
      
      // Single beep on press
      digitalWrite(BUZZER_PIN, HIGH);
      delay(50);
      digitalWrite(BUZZER_PIN, LOW);
    }
  }
  
  lastButtonState = currentState;
  
  // ✅ Check for double-click (within 500ms window)
  if (buttonPressCount >= 2 && (millis() - firstPressTime) <= 500) {
    buttonPressCount = 0;
    
    // Toggle emergency mode
    emergencyModeActive = !emergencyModeActive;
    
    if (emergencyModeActive) {
      Serial.println("\n[EMERGENCY] MODE ACTIVATED VIA SOS BUTTON!");
      emergencyStartTime = millis();
      emergencySendCount = 0;
      lastEmergencySendMs = 0;
      sosStatus = "Emergency";
      
      // 5 rapid beeps + LED flashes
      for (int i = 0; i < 5; i++) {
        digitalWrite(LIFEVEST_LED, HIGH);
        digitalWrite(BUZZER_PIN, HIGH);
        delay(100);
        digitalWrite(LIFEVEST_LED, LOW);
        digitalWrite(BUZZER_PIN, LOW);
        delay(100);
      }
      
      // Navigate to emergency screen (screen 4)
      if (currentScreen != 4) {
        uint8_t oldScreen = currentScreen;
        currentScreen = 4;
        slideTransition(oldScreen, currentScreen);
      }
    } else {
      Serial.println("\n[EMERGENCY] MODE DEACTIVATED VIA SOS BUTTON");
      sosStatus = "Idle";
      
      // Confirmation beep
      digitalWrite(BUZZER_PIN, HIGH);
      delay(500);
      digitalWrite(BUZZER_PIN, LOW);
    }
    
    updateDisplay();
  }
  
  // ✅ Reset counter if too much time has passed
  if (buttonPressCount > 0 && (millis() - firstPressTime) > 500) {
    buttonPressCount = 0;
  }
}

// -------- Magnetometer --------
bool initMagnetometer() {
  Serial.println("[Mag] Initializing HMC5883L...");
  
  Wire1.begin(I2C_SDA_PIN, I2C_SCL_PIN);
  delay(100);
  
  Wire1.beginTransmission(HMC5883L_ADDR);
  Wire1.write(0x00);
  Wire1.write(0x78);
  if (Wire1.endTransmission() != 0) {
    Serial.println("[Mag] FAIL - No response");
    return false;
  }
  delay(10);
  
  Wire1.beginTransmission(HMC5883L_ADDR);
  Wire1.write(0x01);
  Wire1.write(0x20);
  Wire1.endTransmission();
  delay(10);
  
  Wire1.beginTransmission(HMC5883L_ADDR);
  Wire1.write(0x02);
  Wire1.write(0x00);
  Wire1.endTransmission();
  delay(10);
  
  Serial.println("[Mag] HMC5883L initialized (Continuous mode, 75Hz)");
  return true;
}

bool readMagnetometer() {
  Wire1.beginTransmission(HMC5883L_ADDR);
  Wire1.write(0x03);
  if (Wire1.endTransmission() != 0) {
    magDataValid = false;
    return false;
  }
  
  Wire1.requestFrom(HMC5883L_ADDR, 6);
  
  if (Wire1.available() >= 6) {
    int16_t x = (Wire1.read() << 8) | Wire1.read();
    int16_t z = (Wire1.read() << 8) | Wire1.read();
    int16_t y = (Wire1.read() << 8) | Wire1.read();
    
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
  Serial.println("[LoRa] Init...");
  
  int state = radio.begin();
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("[LoRa] Fail:%d\n", state);
    lastError = "LoRaFail";
    loraInitialized = false;
    return;
  }
  
  radio.setFrequency(LORA_FREQUENCY);
  radio.setBandwidth(LORA_BANDWIDTH);
  radio.setSpreadingFactor(LORA_SPREADING_FACTOR);
  radio.setOutputPower(LORA_POWER);
  
  radio.setDio1Action(onDio1);
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  
  loraInitialized = true;
  Serial.println("[LoRa] RX OK");
}

static void loraSend(String payload) {
  if (!loraInitialized) {
    lastLoraStatus = "NoInit";
    return;
  }
  
  if (payload.length() > 255) {
    lastLoraStatus = "TooBig";
    return;
  }
  
  int state = radio.transmit(payload);
  
  if (state == RADIOLIB_ERR_NONE) {
    lastLoraStatus = "OK";
    packetsSent++;
    Serial.println("[LoRa] TX OK");
  } else {
    lastLoraStatus = "Fail";
    Serial.printf("[LoRa] TX Fail:%d\n", state);
  }
}

void loraTask() {
  if (loraRxFlag) {
    loraRxFlag = false;
    String rx;
    int st = radio.readData(rx);
    
    if (st == RADIOLIB_ERR_NONE) {
      rx.trim();
      if (rx.length() > 0) {
        Serial.println("[LoRa] RX: " + rx);
        
        JsonDocument cmdDoc;
        if (deserializeJson(cmdDoc, rx) == DeserializationError::Ok) {
          String targetId = cmdDoc["target_id"].as<String>();
          String targetKey = cmdDoc["target_key"].as<String>();
          
          if (targetId == DEVICE_ID && targetKey == DEVICE_KEY) {
            String command = cmdDoc["command"].as<String>();
            handleCommand(command);
          } else if (cmdDoc["type"].as<String>() == "phone_update") {
            String newPhone = cmdDoc["phone"].as<String>();
            if (newPhone.length() > 0) {
              receiverPhoneNumber = newPhone;
              Serial.println("[PHONE] Updated from receiver: " + receiverPhoneNumber);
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
  while (Serial2.available() > 0) {
    char c = Serial2.read();
    gps.encode(c);
  }
  
  if (gps.location.isValid() && gps.location.age() < 2000) {
    gpsLat = gps.location.lat();
    gpsLng = gps.location.lng();
    gpsValid = true;
    gpsFixStatus = "3DFix";
    lastGpsUpdateMs = millis();
  } else {
    if (millis() - lastGpsUpdateMs > 5000) {
      gpsValid = false;
      gpsFixStatus = "Lost";
    } else if (gps.location.age() > 2000 && gps.location.age() < 5000) {
      gpsFixStatus = "Stale";
    } else if (gps.location.age() >= 5000) {
      gpsValid = false;
      gpsFixStatus = "NoFix";
    }
  }
}

// -------- GSM --------
void gsmTask() {
  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      gsmLine.trim();
      if (gsmLine.length() > 0) {
        if (gsmLine.startsWith("+CNUM:")) {
          int firstQuote = gsmLine.indexOf('"', 6);
          int secondQuote = gsmLine.indexOf('"', firstQuote + 1);
          int thirdQuote = gsmLine.indexOf('"', secondQuote + 1);
          int fourthQuote = gsmLine.indexOf('"', thirdQuote + 1);
          if (thirdQuote > 0 && fourthQuote > thirdQuote) {
            gsmNumber = gsmLine.substring(thirdQuote + 1, fourthQuote);
          }
        } else if (gsmLine.startsWith("+CSQ:")) {
          int commaPos = gsmLine.indexOf(',');
          if (commaPos > 0) {
            String csqStr = gsmLine.substring(6, commaPos);
            gsmCSQ = csqStr.toInt();
            gsmSignal = csqToDbm(gsmCSQ);
          }
        }
      }
      gsmLine = "";
    } else if (c != '\r') {
      gsmLine += c;
    }
  }
  
  unsigned long now = millis();
  if (now - lastGsmMs >= 2000) {
    lastGsmMs = now;
    
    if (gsmStep == 0) {
      Serial1.println("AT+CNUM");
      gsmStep = 1;
    } else if (gsmStep == 1) {
      Serial1.println("AT+CSQ");
      gsmStep = 0;
    }
  }
}

// -------- Command & SOS Functions --------
void triggerPin(int pin, uint32_t durationMs) {
  digitalWrite(pin, HIGH);
  Serial.printf("[PIN] Triggered pin %d for %lums\n", pin, durationMs);
  
  if (pin == BUZZER_PIN) sosStatus = "Buzz";
  else if (pin == LIFEVEST_LED) sosStatus = "LED";
  else if (pin == VIBRATOR_PIN) sosStatus = "Vib";
  
  uint32_t startMs = millis();
  while (millis() - startMs < durationMs) {
    heltec_loop();
    delay(10);
  }
  
  digitalWrite(pin, LOW);
  sosStatus = "Idle";
  Serial.printf("[PIN] Pin %d off\n", pin);
}

void handleCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  
  Serial.println("[CMD] Received: " + cmd);
  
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
    receiverPhoneNumber = cmd.substring(6);
    receiverPhoneNumber.trim();
    Serial.println("[PHONE] Updated: " + receiverPhoneNumber);
  }
  else {
    Serial.println("[CMD] Unknown command");
  }
}

void sendSMS(String message) {
  if (receiverPhoneNumber.length() == 0) {
    Serial.println("[SMS] No receiver phone number");
    return;
  }
  
  Serial.println("[SMS] Sending to: " + receiverPhoneNumber);
  
  Serial1.println("AT+CMGF=1");
  delay(100);
  
  Serial1.print("AT+CMGS=\"");
  Serial1.print(receiverPhoneNumber);
  Serial1.println("\"");
  delay(100);
  
  Serial1.print(message);
  delay(100);
  
  Serial1.write(26);
  delay(2000);
  
  String response = "";
  uint32_t timeout = millis() + 3000;
  while (millis() < timeout && Serial1.available()) {
    response += (char)Serial1.read();
  }
  
  if (response.indexOf("OK") >= 0) {
    Serial.println("[SMS] Sent OK");
  } else {
    Serial.println("[SMS] Send failed");
  }
}

void sendSOS() {
  if (millis() - lastSosMs < SOS_DEBOUNCE_MS) {
    return;
  }
  
  lastSosMs = millis();
  sosActive = true;
  sosStatus = "SOS!";
  
  Serial.println("\n[SOS] EMERGENCY ALERT!");
  
  JsonDocument sosDoc;
  sosDoc["type"] = "SOS";
  sosDoc["d"] = DEVICE_ID;
  sosDoc["k"] = DEVICE_KEY;
  sosDoc["ts"] = millis();
  
  if (gpsValid) {
    sosDoc["lt"] = serialized(String(gpsLat, 6));
    sosDoc["ln"] = serialized(String(gpsLng, 6));
  }
  
  sosDoc["ph"] = gsmNumber;
  sosDoc["sg"] = gsmCSQ;
  
  if (magDataValid) {
    sosDoc["mx"] = magX;
    sosDoc["my"] = magY;
    sosDoc["mz"] = magZ;
  }
  
  float vbat = heltec_vbat();
  if (vbat > 0) {
    sosDoc["bt"] = serialized(String(vbat, 2));
    sosDoc["bp"] = batteryPercent(vbat);
  }
  
  String sosPayload;
  serializeJson(sosDoc, sosPayload);
  
  if (loraInitialized) {
    Serial.println("[SOS] Sending via LoRa...");
    loraSend(sosPayload);
    
    for (int i = 0; i < 3; i++) {
      triggerPin(BUZZER_PIN, 200);
      triggerPin(LIFEVEST_LED, 200);
      triggerPin(VIBRATOR_PIN, 200);
      delay(200);
    }
  } else {
    Serial.println("[SOS] LoRa unavailable, sending SMS...");
    
    String smsMsg = "SOS! Device: " + String(DEVICE_ID);
    if (gpsValid) {
      smsMsg += " Loc: " + String(gpsLat, 6) + "," + String(gpsLng, 6);
    }
    
    sendSMS(smsMsg);
    triggerPin(BUZZER_PIN, 1000);
  }
  
  Serial.println("[SOS] Alert sent\n");
  
  delay(5000);
  sosActive = false;
  sosStatus = "Idle";
}

void checkEmergencyMode() {
  if (!emergencyModeActive) return;
  
  if (millis() - lastEmergencySendMs >= EMERGENCY_SEND_INTERVAL) {
    lastEmergencySendMs = millis();
    
    Serial.println("\n[EMERGENCY] Sending periodic SOS...");
    
    JsonDocument sosDoc;
    sosDoc["type"] = "SOS";
    sosDoc["d"] = DEVICE_ID;
    sosDoc["k"] = DEVICE_KEY;
    sosDoc["ts"] = millis();
    sosDoc["emergency_mode"] = true;
    sosDoc["send_count"] = emergencySendCount;
    
    if (gpsValid) {
      sosDoc["lt"] = serialized(String(gpsLat, 6));
      sosDoc["ln"] = serialized(String(gpsLng, 6));
      sosDoc["fx"] = gpsFixStatus;
    } else {
      sosDoc["fx"] = "NoFix";
    }
    
    sosDoc["ph"] = gsmNumber;
    sosDoc["sg"] = gsmCSQ;
    
    if (magDataValid) {
      sosDoc["mx"] = magX;
      sosDoc["my"] = magY;
      sosDoc["mz"] = magZ;
    }
    
    float vbat = heltec_vbat();
    if (vbat > 0) {
      sosDoc["bt"] = serialized(String(vbat, 2));
      sosDoc["bp"] = batteryPercent(vbat);
    }
    
    String sosPayload;
    serializeJson(sosDoc, sosPayload);
    
    if (loraInitialized) {
      Serial.println("[EMERGENCY] Sending via LoRa...");
      loraSend(sosPayload);
      lastSendWasSMS = false;
      
      digitalWrite(LIFEVEST_LED, HIGH);
      delay(100);
      digitalWrite(LIFEVEST_LED, LOW);
    } else {
      Serial.println("[EMERGENCY] LoRa unavailable, sending SMS...");
      
      String smsMsg = "EMERGENCY! Device: " + String(DEVICE_ID);
      if (gpsValid) {
        smsMsg += " GPS: " + String(gpsLat, 6) + "," + String(gpsLng, 6);
      } else {
        smsMsg += " GPS: No Fix";
      }
      smsMsg += " Battery: " + String(batteryPercent(vbat)) + "%";
      smsMsg += " Count: " + String(emergencySendCount + 1);
      
      sendSMS(smsMsg);
      lastSendWasSMS = true;
      
      digitalWrite(LIFEVEST_LED, HIGH);
      digitalWrite(BUZZER_PIN, HIGH);
      delay(300);
      digitalWrite(LIFEVEST_LED, LOW);
      digitalWrite(BUZZER_PIN, LOW);
    }
    
    emergencySendCount++;
    Serial.printf("[EMERGENCY] SOS #%d sent\n\n", emergencySendCount);
  }
  
  static uint32_t lastBlinkMs = 0;
  static bool ledState = false;
  if (millis() - lastBlinkMs >= 1000) {
    lastBlinkMs = millis();
    ledState = !ledState;
    digitalWrite(LIFEVEST_LED, ledState ? HIGH : LOW);
  }
}

// -------- Telemetry --------
static void sendTelemetry() {
  JsonDocument docCompact;
  docCompact["d"] = DEVICE_ID;
  docCompact["k"] = DEVICE_KEY;
  
  docCompact["rph"] = receiverPhoneNumber.length() > 0 ? receiverPhoneNumber : "None";
  docCompact["sos"] = emergencyModeActive ? "Emergency" : "Idle";
  docCompact["emrg"] = emergencyModeActive;
  
  if (gpsValid && (millis() - lastGpsUpdateMs < 5000)) {
    docCompact["lt"] = serialized(String(gpsLat, 6));
    docCompact["ln"] = serialized(String(gpsLng, 6));
    docCompact["fx"] = gpsFixStatus;
  } else {
    docCompact["fx"] = gpsFixStatus;
  }
  
  docCompact["ph"] = gsmNumber;
  docCompact["sg"] = gsmCSQ;
  
  if (magDataValid) {
    float x_ut = magX * 0.92f;
    float y_ut = magY * 0.92f;
    float z_ut = magZ * 0.92f;
    float heading = atan2(magY, magX);
    if (heading < 0) heading += 2 * PI;
    float headingDegrees = heading * 180.0f / PI;
    
    String cardinal;
    if (headingDegrees >= 315 || headingDegrees < 45) cardinal = "N";
    else if (headingDegrees >= 45 && headingDegrees < 135) cardinal = "E";
    else if (headingDegrees >= 135 && headingDegrees < 225) cardinal = "S";
    else cardinal = "W";
    
    String orientation;
    if (magZ > 100) orientation = "Up";
    else if (magZ < -100) orientation = "Down";
    else orientation = "Level";
    
    docCompact["mx"] = serialized(String(x_ut, 1));
    docCompact["my"] = serialized(String(y_ut, 1));
    docCompact["mz"] = serialized(String(z_ut, 1));
    docCompact["hd"] = serialized(String(headingDegrees, 1));
    docCompact["dir"] = cardinal;
    docCompact["ori"] = orientation;
  }
  
  docCompact["bt"] = serialized(String(filteredVoltage, 2));
  docCompact["bp"] = displayedBatteryPercent;
  docCompact["chg"] = isCharging ? 1 : 0;
  
  docCompact["ts"] = millis();
  
  String compactPayload;
  serializeJson(docCompact, compactPayload);
  
  Serial.println("[TX] " + compactPayload);
  
  loraSend(compactPayload);
}

// -------- Setup --------
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println("\n[LIFEVEST] Start");
  
  for (int i = 0; i < VOLTAGE_HISTORY_SIZE; i++) {
    voltageHistory[i] = 0;
  }
  
  Serial2.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(200);
  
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
  
  Wire1.begin(I2C_SDA_PIN, I2C_SCL_PIN, 100000);
  delay(500);
  
  heltec_setup();
  delay(500);
  
  pinMode(Vext, OUTPUT);
  digitalWrite(Vext, LOW);
  delay(500);
  
  display.setContrast(255);
  
  display.clear();
  display.setFont(ArialMT_Plain_16);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 24, "LifeVest");
  display.setFont(ArialMT_Plain_10);
  display.drawString(64, 44, "Init...");
  display.display();
  delay(2000);
  
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(LIFEVEST_LED, OUTPUT);
  pinMode(VIBRATOR_PIN, OUTPUT);
  pinMode(SOS_BUTTON_PIN, INPUT_PULLUP);
  
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(LIFEVEST_LED, LOW);
  digitalWrite(VIBRATOR_PIN, LOW);
  
  Serial.println("[PINS] Command pins initialized");
  
  Serial.println("[TEST] Pin test...");
  triggerPin(LIFEVEST_LED, 500);
  triggerPin(BUZZER_PIN, 200);
  triggerPin(VIBRATOR_PIN, 300);
  
  updateBatteryState();
  Serial.printf("[BAT] Initial: %.2fV %d%% %s\n", 
                filteredVoltage, displayedBatteryPercent, 
                isCharging ? "Charging" : "Discharging");
  
  initMagnetometer();
  loraInit();
  
  for (int i = 0; i < 20; i++) {
    gpsTask();
    gsmTask();
    readMagnetometer();
    delay(100);
  }
  
  currentScreen = 0;
  displayOn = true;
  updateDisplay();
  
  lastDisplayUpdate = millis();
  nextTelemetryMs = millis() + TELEMETRY_INTERVAL_MS;
  lastGpsUpdateMs = millis();
  
  Serial.println("[LIFEVEST] Ready");
}

// -------- Loop --------
void loop() {
  heltec_loop();
  
  handleButton();           // ✅ PRG button: screen navigation + display toggle
  checkSOSButton();         // ✅ Pin 38: emergency mode activation
  
  gpsTask();
  gsmTask();
  loraTask();
  
  checkEmergencyMode();
  updateBatteryState();
  
  if (millis() - lastMagReadMs >= MAG_READ_INTERVAL_MS) {
    lastMagReadMs = millis();
    readMagnetometer();
  }
  
  if (millis() - lastDisplayUpdate >= DISPLAY_REFRESH_MS && !isTransitioning) {
    lastDisplayUpdate = millis();
    updateDisplay();
  }
  
  if (millis() >= nextTelemetryMs) {
    sendTelemetry();
    nextTelemetryMs = millis() + TELEMETRY_INTERVAL_MS;
  }
  
  heltec_delay(10);
}