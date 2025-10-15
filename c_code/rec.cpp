#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoWebsockets.h>
#include <ArduinoJson.h>
#include <heltec_unofficial.h>
#include <TinyGPS++.h>
#include <SPI.h>
#include <time.h>

extern SX1262 radio;
using namespace websockets;

// -------- Configuration --------
static const char* DEVICE_ID = "rec01";
static const char* DEVICE_KEY = "recKey001";

// LoRa Configuration
static const float LORA_FREQUENCY = 915.0f;
static const float LORA_BANDWIDTH = 125.0f;
static const int   LORA_SF        = 9;
static const int   LORA_POWER     = 15;

// Wi-Fi credentials
static const char* WIFI_SSID = "hello";
static const char* WIFI_PASS = "123456789";

// WebSocket server
static const char* WS_HOST = "192.168.137.1";
static const uint16_t WS_PORT = 8765;
static const char* WS_PATH = "/ws";

// GPS (UART2)
static const int GPS_RX_PIN = 7;
static const int GPS_TX_PIN = 6;
static const int GPS_BAUD   = 9600;

// GSM (UART1)
static const int GSM_RX_PIN = 19;
static const int GSM_TX_PIN = 20;
static const int GSM_RESET_PIN = 21;

static const uint32_t UPLOAD_INTERVAL_MS = 5000;
static const uint32_t DISPLAY_REFRESH_MS = 500;

// -------- Display State --------
uint8_t currentScreen = 0;
bool displayOn = true;
const uint8_t TOTAL_SCREENS = 5;
uint32_t messageCount = 0;
String lastUploadTime = "Never";
bool isTransitioning = false;
uint32_t lastDisplayUpdate = 0;

// -------- State --------
WebsocketsClient ws;
bool wsConnected = false;
bool isRegistered = false;
uint32_t lastWsTry = 0;
uint32_t lastUploadMs = 0;

// LoRa receive
volatile bool loraRxFlag = false;
JsonDocument lastLifeVestDoc;
bool hasLifeVestData = false;
String lastLifeVestId = "None";
int lastLoraRSSI = 0;
String loraStatus = "Wait";

// GPS
TinyGPSPlus gps;
bool   gpsValid = false;
double gpsLat = 0.0, gpsLng = 0.0;
String gpsFixStatus = "No Fix";

// GSM
String gsmStatus = "init";
String gsmNumber = "N/A";
String gsmSignal = "No Sig";
int    gsmCSQ    = -1;
uint32_t lastGsmMs = 0;
uint8_t gsmStep = 0;
String gsmLine;

// Commands and SOS
String pendingCommand = "";
String pendingTargetId = "";
String pendingTargetKey = "";
uint32_t lastCommandMs = 0;
bool sosReceived = false;
String sosDeviceId = "";
uint32_t sosTimestamp = 0;
bool loraInitialized = false;  // ✅ ADD THIS

// -------- Forward Declarations --------
void gpsTask();
void gsmTask();
void loraTask();
void updateDisplay();
void slideTransition(uint8_t fromScreen, uint8_t toScreen);
void sendCommandToLifeVest(String targetId, String targetKey, String command);  // ✅ ADD THIS
void sendPhoneNumberToLifeVests();  // ✅ ADD THIS

// -------- Utility --------
static String csqToDbm(int csq) {
  if (csq < 0 || csq > 31) return "No Sig";
  int dbm = (2 * csq) - 113;
  char buf[16];
  snprintf(buf, sizeof(buf), "%ddBm", dbm);
  return String(buf);
}

static String getGPSSignalStrength() {
  if (!gps.satellites.isValid()) return "Unknown";
  int sats = gps.satellites.value();
  if (sats >= 6) return "Strong";
  if (sats >= 4) return "Good";
  if (sats >= 2) return "Fair";
  return "Weak";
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

// -------- Display Functions with Offsets for Sliding --------
void drawScreen1(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "GSM");
  display.drawString(offsetX, 14, "Sig: " + gsmSignal);
  display.drawString(offsetX, 26, "Sts: " + gsmStatus);
  
  String phoneShort = gsmNumber;
  if (phoneShort.length() > 14) phoneShort = phoneShort.substring(0, 14);
  display.drawString(offsetX, 38, "Tel: " + phoneShort);
  
  String wifiStatus = (WiFi.status() == WL_CONNECTED) ? "Conn" : "Disc";
  display.drawString(offsetX, 50, "WiFi: " + wifiStatus);
}

void drawScreen2(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "LoRa RX");
  display.drawString(offsetX, 14, "From: " + lastLifeVestId);
  display.drawString(offsetX, 26, "RSSI: " + String(lastLoraRSSI) + "dBm");
  display.drawString(offsetX, 38, "Msgs: " + String(messageCount));
  display.drawString(offsetX, 50, "Sts: " + loraStatus);
}

void drawScreen3(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "GPS");
  
  if (gpsValid) {
    display.drawString(offsetX, 14, "Lat:" + String(gpsLat, 4));
    display.drawString(offsetX, 26, "Lon:" + String(gpsLng, 4));
    display.drawString(offsetX, 38, "Fix: " + gpsFixStatus);
  } else {
    display.drawString(offsetX, 14, "GPS: " + gpsFixStatus);
  }
  
  display.drawString(offsetX, 50, "Devs: " + String(hasLifeVestData ? 1 : 0));
}

void drawScreen4(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "Device");
  display.drawString(offsetX, 14, "ID: " + String(DEVICE_ID));
  display.drawString(offsetX, 26, "Key: " + String(DEVICE_KEY));
  
  String wsStatus = wsConnected ? "Conn" : "Disc";
  display.drawString(offsetX, 38, "WS: " + wsStatus);
  display.drawString(offsetX, 50, String(LORA_FREQUENCY, 1) + "MHz");
}

void drawScreen5(int offsetX) {
  display.setFont(ArialMT_Plain_10);
  display.setTextAlignment(TEXT_ALIGN_LEFT);
  display.drawString(offsetX, 0, "System");
  display.drawString(offsetX, 14, "Receiver Active");
  display.drawString(offsetX, 26, "Up:" + lastUploadTime);
  
  if (!wsConnected) {
    display.drawString(offsetX, 38, "NoWS");
  } else if (!gpsValid) {
    display.drawString(offsetX, 38, "NoGPS");
  } else {
    display.drawString(offsetX, 38, "OK");
  }
  
  display.drawString(offsetX, 50, "Run:" + String(millis() / 1000) + "s");
}

// ✅ Smooth slide transition
void slideTransition(uint8_t fromScreen, uint8_t toScreen) {
  isTransitioning = true;
  
  for (int x = 0; x <= 128; x += 32) {
    display.clear();
    
    // Draw old screen sliding left
    switch (fromScreen) {
      case 0: drawScreen1(-x); break;
      case 1: drawScreen2(-x); break;
      case 2: drawScreen3(-x); break;
      case 3: drawScreen4(-x); break;
      case 4: drawScreen5(-x); break;
    }
    
    // Draw new screen sliding in from right
    switch (toScreen) {
      case 0: drawScreen1(128 - x); break;
      case 1: drawScreen2(128 - x); break;
      case 2: drawScreen3(128 - x); break;
      case 3: drawScreen4(128 - x); break;
      case 4: drawScreen5(128 - x); break;
    }
    
    display.display();
    delay(8);
  }
  
  isTransitioning = false;
}

// ✅ Update display without transition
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
  }
  
  display.display();
}

// -------- Button Handling --------
void handleButton() {
  if (button.isSingleClick()) {
    if (displayOn && !isTransitioning) {
      uint8_t oldScreen = currentScreen;
      currentScreen = (currentScreen + 1) % TOTAL_SCREENS;
      Serial.printf("[BTN] %d->%d\n", oldScreen, currentScreen);
      slideTransition(oldScreen, currentScreen);
    }
  }
  
  if (button.isDoubleClick()) {
    displayOn = !displayOn;
    Serial.printf("[BTN] Disp:%s\n", displayOn ? "ON" : "OFF");
    updateDisplay();
  }
}

// -------- Interrupt --------
void IRAM_ATTR onDio1() {
  loraRxFlag = true;
}

// -------- GPS --------
void gpsTask() {
  while (Serial2.available() > 0) {
    char c = Serial2.read();
    gps.encode(c);  // ✅ Don't check return value here
  }
  
  // ✅ Check validity AFTER encoding all available data
  if (gps.location.isValid() && gps.location.age() < 2000) {
    gpsLat = gps.location.lat();
    gpsLng = gps.location.lng();
    gpsValid = true;
    
    if (gps.satellites.isValid()) {
      int sats = gps.satellites.value();
      if (sats >= 4) {
        gpsFixStatus = "3D Fix";
      } else if (sats >= 3) {
        gpsFixStatus = "2D Fix";
      } else {
        gpsFixStatus = "No Fix";
      }
    } else {
      gpsFixStatus = "3D Fix";
    }
  } else {
    gpsValid = false;
    gpsFixStatus = "No Fix";
  }
}

// -------- GSM --------
void gsmTask() {
  uint32_t now = millis();
  
  if (now - lastGsmMs >= 3000) {
    lastGsmMs = now;
    switch (gsmStep) {
      case 0:
        Serial1.println("AT");
        gsmStep = 1;
        break;
      case 1:
        Serial1.println("AT+CSQ");
        gsmStep = 2;
        break;
      case 2:
        Serial1.println("AT+CNUM");
        gsmStep = 0;
        break;
      default:
        gsmStep = 0;
        break;
    }
  }
  
  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      gsmLine.trim();
      
      if (gsmLine.startsWith("+CSQ:")) {
        int comma = gsmLine.indexOf(',');
        if (comma > 0) {
          gsmCSQ = gsmLine.substring(6, comma).toInt();
          gsmSignal = csqToDbm(gsmCSQ);
          gsmStatus = (gsmCSQ > 0 && gsmCSQ < 32) ? "Conn" : "NoSig";
        }
      } 
      else if (gsmLine.startsWith("+CNUM:")) {
        int q1 = gsmLine.indexOf('"');
        int q2 = gsmLine.indexOf('"', q1 + 1);
        int q3 = gsmLine.indexOf('"', q2 + 1);
        int q4 = gsmLine.indexOf('"', q3 + 1);
        
        if (q3 != -1 && q4 != -1 && q4 > q3 + 1) {
          gsmNumber = gsmLine.substring(q3 + 1, q4);
          gsmNumber.trim();
          gsmNumber.replace(" ", "");
          
          if (gsmNumber.length() == 0) {
            gsmNumber = "N/A";
          }
        }
      }
      
      gsmLine = "";
    } else if (c != '\r') {
      gsmLine += c;
    }
  }
}

// -------- LoRa --------
static void loraInit() {
  Serial.println("[LoRa] Init...");
  
  int state = radio.begin();
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("[LoRa] Fail:%d\n", state);
    loraInitialized = false;  // ✅ ADD THIS
    while (true) delay(1000);
  }
  
  radio.setDio1Action(onDio1);
  radio.setFrequency(LORA_FREQUENCY);
  radio.setBandwidth(LORA_BANDWIDTH);
  radio.setSpreadingFactor(LORA_SF);
  radio.setOutputPower(LORA_POWER);
  
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  loraInitialized = true;  // ✅ ADD THIS
  Serial.println("[LoRa] RX OK");
}

void loraTask() {
  if (loraRxFlag) {
    loraRxFlag = false;
    String rx;
    int st = radio.readData(rx);
    
    if (st == RADIOLIB_ERR_NONE) {
      rx.trim();
      if (rx.length() > 0) {
        lastLoraRSSI = radio.getRSSI();
        messageCount++;
        
        JsonDocument compactDoc;
        if (deserializeJson(compactDoc, rx) == DeserializationError::Ok) {
          
          // CHECK FOR SOS FIRST
          if (compactDoc["type"].as<String>() == "SOS") {
            sosReceived = true;
            sosDeviceId = compactDoc["d"].as<String>();
            sosTimestamp = millis();
            loraStatus = "SOS!";
            
            Serial.println("\n[SOS] EMERGENCY ALERT RECEIVED!");
            Serial.println("Device: " + sosDeviceId);
            
            // Build SOS alert for webserver
            JsonDocument sosAlert;
            sosAlert["type"] = "SOS";
            sosAlert["device_id"] = sosDeviceId;
            sosAlert["device_key"] = compactDoc["k"].as<String>();
            sosAlert["timestamp"] = getTimestamp();
            
            if (compactDoc["lt"].is<double>()) {
              sosAlert["latitude"] = compactDoc["lt"].as<double>();
              sosAlert["longitude"] = compactDoc["ln"].as<double>();
            }
            
            sosAlert["phone"] = compactDoc["ph"].as<String>();
            sosAlert["battery"] = compactDoc["bp"].as<int>();
            sosAlert["rssi"] = lastLoraRSSI;
            
            lastLifeVestDoc = sosAlert;
            hasLifeVestData = true;
            
            // Trigger buzzer/LED on receiver if available
            Serial.println("[SOS] Alert logged\n");
            
            // Clear SOS after 10 seconds
            delay(10000);
            sosReceived = false;
            loraStatus = "OK";
          }
          else {
            // Normal telemetry handling (existing code)
            lastLifeVestDoc.clear();
            
            JsonObject device = lastLifeVestDoc["device"].to<JsonObject>();
            device["id"] = compactDoc["d"].as<String>();
            device["key"] = compactDoc["k"].as<String>();
            
            lastLifeVestId = compactDoc["d"].as<String>();
            
            JsonObject gpsObj = lastLifeVestDoc["gps"].to<JsonObject>();
            if (compactDoc["lt"].is<float>() || compactDoc["lt"].is<String>()) {
              gpsObj["latitude"] = compactDoc["lt"].as<double>();
              gpsObj["longitude"] = compactDoc["ln"].as<double>();
              gpsObj["fix_status"] = compactDoc["fx"].as<String>();
            } else {
              gpsObj["latitude"] = nullptr;
              gpsObj["longitude"] = nullptr;
              gpsObj["fix_status"] = "No Fix";
            }
            
            JsonObject gsmObj = lastLifeVestDoc["gsm"].to<JsonObject>();
            gsmObj["number"] = compactDoc["ph"].as<String>();
            int csq = compactDoc["sg"].as<int>();
            gsmObj["signal_strength"] = csqToDbm(csq);
            
            JsonObject magObj = lastLifeVestDoc["magnetometer"].to<JsonObject>();
            if (compactDoc["mx"].is<float>() || compactDoc["mx"].is<String>()) {
              magObj["x"] = compactDoc["mx"].as<double>();
              magObj["y"] = compactDoc["my"].as<double>();
              magObj["z"] = compactDoc["mz"].as<double>();
              magObj["heading"] = compactDoc["hd"].as<double>();
              magObj["direction"] = compactDoc["dir"].as<String>();
              magObj["orientation"] = compactDoc["ori"].as<String>();
            }
            
            JsonObject battery = lastLifeVestDoc["battery"].to<JsonObject>();
            if (compactDoc["bt"].is<float>() || compactDoc["bt"].is<String>()) {
              battery["percentage"] = compactDoc["bp"].as<int>();
              battery["voltage"] = String(compactDoc["bt"].as<double>(), 2) + "V";
            }
            
            // ADD SOS status
            lastLifeVestDoc["sos_status"] = compactDoc["sos"].as<String>();
            lastLifeVestDoc["receiver_phone"] = compactDoc["rph"].as<String>();
            lastLifeVestDoc["timestamp"] = getTimestamp();
            
            hasLifeVestData = true;
            loraStatus = "OK";
            
            Serial.println("\n[LoRa] RX:");
            serializeJsonPretty(lastLifeVestDoc, Serial);
            Serial.printf("\nRSSI: %d dBm\n\n", lastLoraRSSI);
          }
        }
      }
    } else {
      loraStatus = "Err";
    }
    
    radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
  }
}

// -------- WebSocket --------
static void connectWS() {
  Serial.printf("[WS] Connect ws://%s:%u%s\n", WS_HOST, WS_PORT, WS_PATH);
  
  if (ws.connect(WS_HOST, WS_PORT, WS_PATH)) {
    wsConnected = true;
    Serial.println("[WS] OK");
  } else {
    wsConnected = false;
    Serial.println("[WS] Fail");
  }
}

static void uploadData() {
  if (!wsConnected) return;
  
  JsonDocument doc;
  
  JsonObject device = doc["device"].to<JsonObject>();
  device["id"] = DEVICE_ID;
  device["key"] = DEVICE_KEY;
  
  JsonObject gpsObj = doc["gps"].to<JsonObject>();
  if (gpsValid) {
    gpsObj["latitude"] = gpsLat;
    gpsObj["longitude"] = gpsLng;
    gpsObj["fix_status"] = gpsFixStatus;
    gpsObj["signal_strength"] = getGPSSignalStrength();
  } else {
    gpsObj["latitude"] = nullptr;
    gpsObj["longitude"] = nullptr;
    gpsObj["fix_status"] = gpsFixStatus;
    gpsObj["signal_strength"] = "No Signal";
  }
  
  JsonObject gsmObj = doc["gsm"].to<JsonObject>();
  gsmObj["number"] = gsmNumber;
  gsmObj["signal_strength"] = gsmSignal;
  
  JsonObject loraObj = doc["lora"].to<JsonObject>();
  loraObj["status"] = loraStatus;
  loraObj["last_received_from"] = lastLifeVestId;
  
  // ADD SOS status
  if (sosReceived) {
    loraObj["sos_alert"] = true;
    loraObj["sos_device"] = sosDeviceId;
  }
  
  if (hasLifeVestData) {
    loraObj["received_data"] = lastLifeVestDoc;
  } else {
    loraObj["received_data"] = nullptr;
  }
  
  JsonObject status = doc["status"].to<JsonObject>();
  status["wifi_connected"] = (WiFi.status() == WL_CONNECTED);
  status["server_connected"] = wsConnected;
  status["last_update"] = getTimestamp();
  
  Serial.println("\n[Upload]");
  serializeJsonPretty(doc, Serial);
  Serial.println();
  
  String payload;
  serializeJson(doc, payload);
  ws.send(payload);
  
  lastUploadTime = getTimestamp();
  Serial.println("[WS] Sent\n");
}

// -------- Setup --------
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println("\n[RECEIVER] Start");
  
  // ✅ Initialize GPS UART BEFORE heltec_setup
  Serial2.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(200);
  
  // ✅ Initialize GSM hardware and UART BEFORE heltec_setup
  pinMode(GSM_RESET_PIN, OUTPUT);
  digitalWrite(GSM_RESET_PIN, HIGH);
  delay(40);
  digitalWrite(GSM_RESET_PIN, LOW);
  delay(150);
  digitalWrite(GSM_RESET_PIN, HIGH);
  delay(2000);
  
  Serial1.begin(9600, SERIAL_8N1, GSM_RX_PIN, GSM_TX_PIN);
  gsmStatus = "boot";
  delay(200);
  
  // ✅ Initialize WiFi
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("[WiFi] Connecting");
  
  uint32_t wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("[WiFi] OK IP:");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("[WiFi] Fail");
  }
  
  // ✅ Setup WebSocket callbacks
  ws.onEvent([](WebsocketsEvent e, String data) {
    if (e == WebsocketsEvent::ConnectionOpened) {
      wsConnected = true;
      Serial.println("[WS] Opened");
    } else if (e == WebsocketsEvent::ConnectionClosed) {
      wsConnected = false;
      isRegistered = false;
      Serial.println("[WS] Closed");
    }
  });
  
  ws.onMessage([](WebsocketsMessage m) {
    JsonDocument doc;
    if (deserializeJson(doc, m.data()) == DeserializationError::Ok) {
      // Handle registration
      if (doc["registered"].is<bool>() && doc["registered"] == true) {
        isRegistered = true;
        Serial.println("[AUTH] Registered");
      }
      
      // Handle commands from webserver
      if (doc["command"].is<String>()) {
        String command = doc["command"].as<String>();
        String targetId = doc["target_id"].as<String>();
        String targetKey = doc["target_key"].as<String>();
        
        Serial.printf("[CMD] From webserver: %s -> %s\n", 
                      targetId.c_str(), command.c_str());
        
        sendCommandToLifeVest(targetId, targetKey, command);
      }
    }
  });
  
  // ✅ NOW initialize Heltec board (display)
  heltec_setup();
  delay(500);
  

  
  pinMode(Vext, OUTPUT);
  digitalWrite(Vext, LOW);
  delay(500);
  
  display.setContrast(255);
  
  display.clear();
  display.setFont(ArialMT_Plain_16);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 24, "Receiver");
  display.setFont(ArialMT_Plain_10);
  display.drawString(64, 44, "Init...");
  display.display();
  delay(2000);
  
  // ✅ Initialize LoRa
  loraInit();
  
  // ✅ Warm up sensors
  for (int i = 0; i < 20; i++) {
    gpsTask();
    gsmTask();
    delay(100);
  }
  
  // ✅ Connect WebSocket
  if (WiFi.status() == WL_CONNECTED) {
    connectWS();
  }
  
  currentScreen = 0;
  displayOn = true;
  updateDisplay();
  
  lastUploadMs = millis();
  lastDisplayUpdate = millis();
  
  Serial.println("[RECEIVER] Ready\n");
}

// -------- Loop --------
void loop() {
  heltec_loop();
  
  handleButton();
  
  // ✅ WiFi reconnect
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] Reconnect...");
    WiFi.reconnect();
    delay(3000);
  }
  
  // ✅ WebSocket reconnect
  if (!wsConnected && WiFi.status() == WL_CONNECTED && millis() - lastWsTry > 5000) {
    lastWsTry = millis();
    connectWS();
  }
  
  if (wsConnected) {
    ws.poll();
  }
  
  gpsTask();
  gsmTask();
  loraTask();
  
  // ✅ Dynamic refresh every 500ms
  if (millis() - lastDisplayUpdate >= DISPLAY_REFRESH_MS && !isTransitioning) {
    lastDisplayUpdate = millis();
    updateDisplay();
  }
  
  // ✅ Upload data
  if (millis() - lastUploadMs >= UPLOAD_INTERVAL_MS) {
    lastUploadMs = millis();
    uploadData();
  }
  
  // Broadcast phone number every 30 seconds
  static uint32_t lastPhoneBroadcast = 0;
  if (millis() - lastPhoneBroadcast > 30000) {
    lastPhoneBroadcast = millis();
    if (gsmNumber != "N/A" && gsmNumber.length() > 0) {
      sendPhoneNumberToLifeVests();
    }
  }
  
  heltec_delay(10);
}

// Add command sender function
void sendCommandToLifeVest(String targetId, String targetKey, String command) {
  if (!loraInitialized) {
    Serial.println("[CMD] LoRa not initialized");
    return;
  }
  
  JsonDocument cmdDoc;
  cmdDoc["target_id"] = targetId;
  cmdDoc["target_key"] = targetKey;
  cmdDoc["command"] = command;
  cmdDoc["from"] = DEVICE_ID;
  cmdDoc["ts"] = millis();
  
  String payload;
  serializeJson(cmdDoc, payload);
  
  Serial.println("[CMD] Sending: " + payload);
  
  int state = radio.transmit(payload);
  if (state == RADIOLIB_ERR_NONE) {
    Serial.println("[CMD] Sent OK");
  } else {
    Serial.printf("[CMD] TX Fail:%d\n", state);
  }
  
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
}

// Add phone number broadcaster
void sendPhoneNumberToLifeVests() {
  if (gsmNumber == "N/A" || gsmNumber.length() == 0) {
    return;
  }
  
  JsonDocument phoneDoc;
  phoneDoc["type"] = "phone_update";
  phoneDoc["phone"] = gsmNumber;
  phoneDoc["from"] = DEVICE_ID;
  phoneDoc["ts"] = millis();
  
  String payload;
  serializeJson(phoneDoc, payload);
  
  Serial.println("[PHONE] Broadcasting: " + gsmNumber);
  
  radio.transmit(payload);
  delay(100);
  radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF);
}