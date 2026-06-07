# Code Citations

## License: unknown
https://github.com/Debuger-Software/BasicOTA/blob/ceedf1cd1149f5860e9224f46dba73a13d96b51f/build_dir/sketch/OTA.h

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  //
```


## License: unknown
https://github.com/Debuger-Software/BasicOTA/blob/ceedf1cd1149f5860e9224f46dba73a13d96b51f/build_dir/sketch/OTA.h

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  //
```


## License: unknown
https://github.com/Debuger-Software/BasicOTA/blob/ceedf1cd1149f5860e9224f46dba73a13d96b51f/build_dir/sketch/OTA.h

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  //
```


## License: unknown
https://github.com/Debuger-Software/BasicOTA/blob/ceedf1cd1149f5860e9224f46dba73a13d96b51f/build_dir/sketch/OTA.h

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  // ─────────────────────────────────────────────────────────────
  // 1. FIX STATUS
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Fix Status:        ");
  if (gps.location.isValid() && gps.location.age() < 2000) {
    if (gps.satellites.isValid() && gps.satellites.value() >= 4) {
      Serial.println("✅ 3D FIX");
    } else if (gps.satellites.isValid() && gps.satellites.value() >= 3) {
      Serial.println("⚠️  2D FIX");
    } else {
      Serial.println("⚠️  FIX (unknown dimension)");
    }
  } else {
    if (gps.satellites.isValid() && gps.satellites.value() > 0) {
      Serial.println("🔍 ACQUIRING FIX...");
    } else if (satelliteCount > 0) {
      Serial.println("📡 SATELLITES VISIBLE (no lock)");
    } else {
      Serial.println("❌ NO FIX / NO SATELLITES");
    }
  }
  
  // ─────────────────────────────────────────────────────────────
  // 2. SATELLITE INFORMATION
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Satellites (View): ");
  Serial.println(satelliteCount);
  
  Serial.print("║  Satellites (Used): ");
  if (gps.satellites.isValid()) {
    Serial.println(gps.satellites.value());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 3. SIGNAL QUALITY (HDOP)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  HDOP:              ");
  if (gps.hdop.isValid()) {
    double hdop = gps.hdop.hdop();
    Serial.print(hdop, 2);
    
    // Interpret HDOP quality
    if (hdop < 1.0) Serial.println(" (Ideal)");
    else if (hdop < 2.0) Serial.println(" (Excellent)");
    else if (hdop < 5.0) Serial.println(" (Good)");
    else if (hdop < 10.0) Serial.println(" (Moderate)");
    else if (hdop < 20.0) Serial.println(" (Fair)");
    else Serial.println(" (Poor)");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 4. LOCATION DATA (only if fix exists)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Latitude:          ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lat(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  Serial.print("║  Longitude:         ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lng(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 5. ALTITUDE
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Altitude:          ");
  if (gps.altitude.isValid()) {
    Serial.print(gps.altitude.meters(), 2);
    Serial.println(" meters");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 6. DATE & TIME
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Date/Time (UTC):   ");
  if (gps.date.isValid() && gps.time.isValid()) {
    Serial.printf("%02d/%02d/%04d %02d:%02d:%02d\n",
                  gps.date.month(), gps.date.day(), gps.date.year(),
                  gps.time.hour(), gps.time.minute(), gps.time.second());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 7. SENTENCE STATISTICS
  // ─────────────────────────────────────────────────────────────
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  Serial.printf("║  Total Sentences:   %lu\n", gps.sentencesWithFix());
  Serial.printf("║  Passed Checksum:   %lu\n", gps.passedChecksum());
  Serial.printf("║  Failed Checksum:   %lu\n", gps.failedChecksum());
  
  // ─────────────────────────────────────────────────────────────
  // 8. DETAILED SATELLITE LIST (with SNR)
  // ─────────────────────────────────────────────────────────────
  if (satelliteCount > 0) {
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    Serial.println("║  SATELLITE DETAILS (PRN, Elev, Azim, SNR, Status)         ║");
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    
```


## License: unknown
https://github.com/Debuger-Software/BasicOTA/blob/ceedf1cd1149f5860e9224f46dba73a13d96b51f/build_dir/sketch/OTA.h

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  // ─────────────────────────────────────────────────────────────
  // 1. FIX STATUS
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Fix Status:        ");
  if (gps.location.isValid() && gps.location.age() < 2000) {
    if (gps.satellites.isValid() && gps.satellites.value() >= 4) {
      Serial.println("✅ 3D FIX");
    } else if (gps.satellites.isValid() && gps.satellites.value() >= 3) {
      Serial.println("⚠️  2D FIX");
    } else {
      Serial.println("⚠️  FIX (unknown dimension)");
    }
  } else {
    if (gps.satellites.isValid() && gps.satellites.value() > 0) {
      Serial.println("🔍 ACQUIRING FIX...");
    } else if (satelliteCount > 0) {
      Serial.println("📡 SATELLITES VISIBLE (no lock)");
    } else {
      Serial.println("❌ NO FIX / NO SATELLITES");
    }
  }
  
  // ─────────────────────────────────────────────────────────────
  // 2. SATELLITE INFORMATION
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Satellites (View): ");
  Serial.println(satelliteCount);
  
  Serial.print("║  Satellites (Used): ");
  if (gps.satellites.isValid()) {
    Serial.println(gps.satellites.value());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 3. SIGNAL QUALITY (HDOP)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  HDOP:              ");
  if (gps.hdop.isValid()) {
    double hdop = gps.hdop.hdop();
    Serial.print(hdop, 2);
    
    // Interpret HDOP quality
    if (hdop < 1.0) Serial.println(" (Ideal)");
    else if (hdop < 2.0) Serial.println(" (Excellent)");
    else if (hdop < 5.0) Serial.println(" (Good)");
    else if (hdop < 10.0) Serial.println(" (Moderate)");
    else if (hdop < 20.0) Serial.println(" (Fair)");
    else Serial.println(" (Poor)");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 4. LOCATION DATA (only if fix exists)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Latitude:          ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lat(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  Serial.print("║  Longitude:         ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lng(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 5. ALTITUDE
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Altitude:          ");
  if (gps.altitude.isValid()) {
    Serial.print(gps.altitude.meters(), 2);
    Serial.println(" meters");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 6. DATE & TIME
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Date/Time (UTC):   ");
  if (gps.date.isValid() && gps.time.isValid()) {
    Serial.printf("%02d/%02d/%04d %02d:%02d:%02d\n",
                  gps.date.month(), gps.date.day(), gps.date.year(),
                  gps.time.hour(), gps.time.minute(), gps.time.second());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 7. SENTENCE STATISTICS
  // ─────────────────────────────────────────────────────────────
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  Serial.printf("║  Total Sentences:   %lu\n", gps.sentencesWithFix());
  Serial.printf("║  Passed Checksum:   %lu\n", gps.passedChecksum());
  Serial.printf("║  Failed Checksum:   %lu\n", gps.failedChecksum());
  
  // ─────────────────────────────────────────────────────────────
  // 8. DETAILED SATELLITE LIST (with SNR)
  // ─────────────────────────────────────────────────────────────
  if (satelliteCount > 0) {
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    Serial.println("║  SATELLITE DETAILS (PRN, Elev, Azim, SNR, Status)         ║");
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    
```


## License: unknown
https://github.com/Debuger-Software/BasicOTA/blob/ceedf1cd1149f5860e9224f46dba73a13d96b51f/build_dir/sketch/OTA.h

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  // ─────────────────────────────────────────────────────────────
  // 1. FIX STATUS
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Fix Status:        ");
  if (gps.location.isValid() && gps.location.age() < 2000) {
    if (gps.satellites.isValid() && gps.satellites.value() >= 4) {
      Serial.println("✅ 3D FIX");
    } else if (gps.satellites.isValid() && gps.satellites.value() >= 3) {
      Serial.println("⚠️  2D FIX");
    } else {
      Serial.println("⚠️  FIX (unknown dimension)");
    }
  } else {
    if (gps.satellites.isValid() && gps.satellites.value() > 0) {
      Serial.println("🔍 ACQUIRING FIX...");
    } else if (satelliteCount > 0) {
      Serial.println("📡 SATELLITES VISIBLE (no lock)");
    } else {
      Serial.println("❌ NO FIX / NO SATELLITES");
    }
  }
  
  // ─────────────────────────────────────────────────────────────
  // 2. SATELLITE INFORMATION
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Satellites (View): ");
  Serial.println(satelliteCount);
  
  Serial.print("║  Satellites (Used): ");
  if (gps.satellites.isValid()) {
    Serial.println(gps.satellites.value());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 3. SIGNAL QUALITY (HDOP)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  HDOP:              ");
  if (gps.hdop.isValid()) {
    double hdop = gps.hdop.hdop();
    Serial.print(hdop, 2);
    
    // Interpret HDOP quality
    if (hdop < 1.0) Serial.println(" (Ideal)");
    else if (hdop < 2.0) Serial.println(" (Excellent)");
    else if (hdop < 5.0) Serial.println(" (Good)");
    else if (hdop < 10.0) Serial.println(" (Moderate)");
    else if (hdop < 20.0) Serial.println(" (Fair)");
    else Serial.println(" (Poor)");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 4. LOCATION DATA (only if fix exists)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Latitude:          ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lat(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  Serial.print("║  Longitude:         ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lng(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 5. ALTITUDE
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Altitude:          ");
  if (gps.altitude.isValid()) {
    Serial.print(gps.altitude.meters(), 2);
    Serial.println(" meters");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 6. DATE & TIME
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Date/Time (UTC):   ");
  if (gps.date.isValid() && gps.time.isValid()) {
    Serial.printf("%02d/%02d/%04d %02d:%02d:%02d\n",
                  gps.date.month(), gps.date.day(), gps.date.year(),
                  gps.time.hour(), gps.time.minute(), gps.time.second());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 7. SENTENCE STATISTICS
  // ─────────────────────────────────────────────────────────────
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  Serial.printf("║  Total Sentences:   %lu\n", gps.sentencesWithFix());
  Serial.printf("║  Passed Checksum:   %lu\n", gps.passedChecksum());
  Serial.printf("║  Failed Checksum:   %lu\n", gps.failedChecksum());
  
  // ─────────────────────────────────────────────────────────────
  // 8. DETAILED SATELLITE LIST (with SNR)
  // ─────────────────────────────────────────────────────────────
  if (satelliteCount > 0) {
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    Serial.println("║  SATELLITE DETAILS (PRN, Elev, Azim, SNR, Status)         ║");
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    
```


## License: unknown
https://github.com/jodavsito/Air-Quality/blob/56ca6c2f1a43dcd41c541e6e6a1e750a8f46643e/AQMS_OCTUBRE.ino

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  // ─────────────────────────────────────────────────────────────
  // 1. FIX STATUS
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Fix Status:        ");
  if (gps.location.isValid() && gps.location.age() < 2000) {
    if (gps.satellites.isValid() && gps.satellites.value() >= 4) {
      Serial.println("✅ 3D FIX");
    } else if (gps.satellites.isValid() && gps.satellites.value() >= 3) {
      Serial.println("⚠️  2D FIX");
    } else {
      Serial.println("⚠️  FIX (unknown dimension)");
    }
  } else {
    if (gps.satellites.isValid() && gps.satellites.value() > 0) {
      Serial.println("🔍 ACQUIRING FIX...");
    } else if (satelliteCount > 0) {
      Serial.println("📡 SATELLITES VISIBLE (no lock)");
    } else {
      Serial.println("❌ NO FIX / NO SATELLITES");
    }
  }
  
  // ─────────────────────────────────────────────────────────────
  // 2. SATELLITE INFORMATION
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Satellites (View): ");
  Serial.println(satelliteCount);
  
  Serial.print("║  Satellites (Used): ");
  if (gps.satellites.isValid()) {
    Serial.println(gps.satellites.value());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 3. SIGNAL QUALITY (HDOP)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  HDOP:              ");
  if (gps.hdop.isValid()) {
    double hdop = gps.hdop.hdop();
    Serial.print(hdop, 2);
    
    // Interpret HDOP quality
    if (hdop < 1.0) Serial.println(" (Ideal)");
    else if (hdop < 2.0) Serial.println(" (Excellent)");
    else if (hdop < 5.0) Serial.println(" (Good)");
    else if (hdop < 10.0) Serial.println(" (Moderate)");
    else if (hdop < 20.0) Serial.println(" (Fair)");
    else Serial.println(" (Poor)");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 4. LOCATION DATA (only if fix exists)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Latitude:          ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lat(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  Serial.print("║  Longitude:         ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lng(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 5. ALTITUDE
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Altitude:          ");
  if (gps.altitude.isValid()) {
    Serial.print(gps.altitude.meters(), 2);
    Serial.println(" meters");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 6. DATE & TIME
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Date/Time (UTC):   ");
  if (gps.date.isValid() && gps.time.isValid()) {
    Serial.printf("%02d/%02d/%04d %02d:%02d:%02d\n",
                  gps.date.month(), gps.date.day(), gps.date.year(),
                  gps.time.hour(), gps.time.minute(), gps.time.second());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 7. SENTENCE STATISTICS
  // ─────────────────────────────────────────────────────────────
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  Serial.printf("║  Total Sentences:   %lu\n", gps.sentencesWithFix());
  Serial.printf("║  Passed Checksum:   %lu\n", gps.passedChecksum());
  Serial.printf("║  Failed Checksum:   %lu\n", gps.failedChecksum());
  
  // ─────────────────────────────────────────────────────────────
  // 8. DETAILED SATELLITE LIST (with SNR)
  // ─────────────────────────────────────────────────────────────
  if (satelliteCount > 0) {
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    Serial.println("║  SATELLITE DETAILS (PRN, Elev, Azim, SNR, Status)         ║");
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    
    for (int i = 0; i < satelliteCount; i++) {
      Serial.printf("║  [%02d] PRN:%02d  Elev:%02d°  Azim:%03d°  SNR:%02ddB  %s\n",
                    i + 1,
                    satellites[i].prn,
                    satellites[i].elevation,
                    satellites[i].azimuth,
                    satellites[i].snr,
                    satellites[i].tracked ? "✅ TRACKED" : "❌ NOT TRACKED");
    }
  }
  
  Serial.println("╚════════════════════════════════════════════════════════════╝\n");
}

// ═══════════════════════════════════════════════════════════════
// DIAGNOSTIC WARNINGS
// ═══════════════════════════════════════════════════════════════
void printDiagnostics(unsigned long charsProcessed) {
  if (charsProcessed < 10) {
    Serial.println("⚠️  WARNING: NO GPS DATA RECEIVED!");
    Serial.println("   Possible causes:");
    Serial.println("   • GPS module not powered");
    Serial.println("   • Wrong RX/TX pins (check wiring)");
    Serial.println("   • Incorrect baud rate (try 9600 or 115200)");
    Serial.println("   • GPS TX not connected to ESP32 RX");
  } else if (gps.passedChecksum() == 0) {
    Serial.println("⚠️  WARNING: Receiving data but no valid NMEA sentences!");
    Serial.println("   • Checksum errors detected");
    Serial.println("   • Check for electrical noise or bad connections");
  } else if (!gps.location.isValid() && satelliteCount == 0) {
    Serial.println("⚠️  WARNING: Valid sentences but no satellite data!");
    Serial.println("   • GPS may be indoors or obstructed");
    Serial.println("   • Move to area with clear sky view");
    Serial.println("   • Cold start may take 30+ seconds");
  }
}

// ═══════════════════════════════════════════════════════════════
// SETUP
// ═══════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println("\
```


## License: unknown
https://github.com/jodavsito/Air-Quality/blob/56ca6c2f1a43dcd41c541e6e6a1e750a8f46643e/AQMS_OCTUBRE.ino

```
# GPS Debug Test File

This standalone GPS test file continuously monitors NEO-M8N GPS module data, including satellite visibility and signal strength **before** acquiring a fix.

## Implementation

````cpp
// filepath: c:\Users\jayenzoMarasigan\Desktop\Thesis Final code\gps_debug_test.cpp
/*
 * ╔════════════════════════════════════════════════════════════╗
 * ║           NEO-M8N GPS DIAGNOSTIC TEST                      ║
 * ║   Displays GPS signal info even WITHOUT a fix              ║
 * ╚════════════════════════════════════════════════════════════╝
 * 
 * Purpose:
 * - Monitor GPS satellite visibility and signal strength
 * - Track fix acquisition progress in real-time
 * - Display detailed satellite information (SNR, elevation, azimuth)
 * - Works even when NO GPS fix is available yet
 * 
 * Hardware Connection (ESP32):
 * - GPS TX → GPIO 6 (RX2)
 * - GPS RX → GPIO 7 (TX2)
 * - GPS VCC → 3.3V or 5V
 * - GPS GND → GND
 * 
 * Expected Output:
 * - Satellite count (visible vs tracked)
 * - Signal-to-Noise Ratio (SNR) per satellite
 * - Fix status (No Fix / 2D Fix / 3D Fix)
 * - HDOP (Horizontal Dilution of Precision)
 * - Location data (only when fix acquired)
 * 
 * NMEA Sentences Used:
 * - $GPGSV - Satellites in view (includes SNR, elevation, azimuth)
 * - $GPGGA - GPS fix data (lat/lon, fix quality, HDOP)
 * - $GPRMC - Recommended minimum data (date/time, position)
 */

#include <Arduino.h>
#include <TinyGPSPlus.h>

// ═══════════════════════════════════════════════════════════════
// GPS CONFIGURATION
// ═══════════════════════════════════════════════════════════════
static const int GPS_RX_PIN = 6;  // ESP32 UART2 RX (connects to GPS TX)
static const int GPS_TX_PIN = 7;  // ESP32 UART2 TX (connects to GPS RX)
static const int GPS_BAUD = 9600; // NEO-M8N default baud rate

TinyGPSPlus gps;

// ═══════════════════════════════════════════════════════════════
// CUSTOM SATELLITE TRACKING STRUCTURE
// ═══════════════════════════════════════════════════════════════
struct SatelliteInfo {
  int prn;           // Satellite PRN number (pseudo-random noise)
  int elevation;     // Elevation angle (0-90°)
  int azimuth;       // Azimuth angle (0-360°)
  int snr;           // Signal-to-Noise Ratio (dB)
  bool tracked;      // Is this satellite being tracked?
};

#define MAX_SATELLITES 32
SatelliteInfo satellites[MAX_SATELLITES];
int satelliteCount = 0;

// ═══════════════════════════════════════════════════════════════
// CUSTOM NMEA SENTENCE PARSER FOR $GPGSV (Satellites in View)
// ═══════════════════════════════════════════════════════════════
// TinyGPS++ doesn't parse GPGSV by default, so we do it manually
// Format: $GPGSV,3,1,12,01,78,323,43,03,42,234,38,06,23,145,33,09,15,067,35*77
//         [0]   [1][2][3][4][5][6] [7][8][9][10][11]...
//         Type  Total Sentence Number PRN1 Elev1 Azim1 SNR1 PRN2...
// ═══════════════════════════════════════════════════════════════
void parseGPGSV(String sentence) {
  // Remove checksum
  int checksumIndex = sentence.indexOf('*');
  if (checksumIndex > 0) {
    sentence = sentence.substring(0, checksumIndex);
  }
  
  // Split by commas
  int fieldIndex = 0;
  int startIndex = 0;
  String fields[20];
  
  for (int i = 0; i <= sentence.length(); i++) {
    if (i == sentence.length() || sentence[i] == ',') {
      fields[fieldIndex++] = sentence.substring(startIndex, i);
      startIndex = i + 1;
      if (fieldIndex >= 20) break;
    }
  }
  
  // Parse fields
  if (fieldIndex < 4) return; // Invalid sentence
  
  int totalSentences = fields[1].toInt();
  int sentenceNumber = fields[2].toInt();
  int totalSats = fields[3].toInt();
  
  // Reset satellite count on first sentence
  if (sentenceNumber == 1) {
    satelliteCount = 0;
  }
  
  // Parse up to 4 satellites per GPGSV sentence
  for (int i = 0; i < 4; i++) {
    int baseIndex = 4 + (i * 4);
    
    if (baseIndex + 3 >= fieldIndex) break; // No more satellites in this sentence
    
    if (fields[baseIndex].length() > 0 && satelliteCount < MAX_SATELLITES) {
      satellites[satelliteCount].prn = fields[baseIndex].toInt();
      satellites[satelliteCount].elevation = fields[baseIndex + 1].toInt();
      satellites[satelliteCount].azimuth = fields[baseIndex + 2].toInt();
      satellites[satelliteCount].snr = fields[baseIndex + 3].toInt();
      satellites[satelliteCount].tracked = (satellites[satelliteCount].snr > 0);
      
      satelliteCount++;
    }
  }
}

// ═══════════════════════════════════════════════════════════════
// PRINT DETAILED GPS STATUS
// ═══════════════════════════════════════════════════════════════
void printGPSStatus() {
  Serial.println("\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║               NEO-M8N GPS STATUS REPORT                    ║");
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  
  // ─────────────────────────────────────────────────────────────
  // 1. FIX STATUS
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Fix Status:        ");
  if (gps.location.isValid() && gps.location.age() < 2000) {
    if (gps.satellites.isValid() && gps.satellites.value() >= 4) {
      Serial.println("✅ 3D FIX");
    } else if (gps.satellites.isValid() && gps.satellites.value() >= 3) {
      Serial.println("⚠️  2D FIX");
    } else {
      Serial.println("⚠️  FIX (unknown dimension)");
    }
  } else {
    if (gps.satellites.isValid() && gps.satellites.value() > 0) {
      Serial.println("🔍 ACQUIRING FIX...");
    } else if (satelliteCount > 0) {
      Serial.println("📡 SATELLITES VISIBLE (no lock)");
    } else {
      Serial.println("❌ NO FIX / NO SATELLITES");
    }
  }
  
  // ─────────────────────────────────────────────────────────────
  // 2. SATELLITE INFORMATION
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Satellites (View): ");
  Serial.println(satelliteCount);
  
  Serial.print("║  Satellites (Used): ");
  if (gps.satellites.isValid()) {
    Serial.println(gps.satellites.value());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 3. SIGNAL QUALITY (HDOP)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  HDOP:              ");
  if (gps.hdop.isValid()) {
    double hdop = gps.hdop.hdop();
    Serial.print(hdop, 2);
    
    // Interpret HDOP quality
    if (hdop < 1.0) Serial.println(" (Ideal)");
    else if (hdop < 2.0) Serial.println(" (Excellent)");
    else if (hdop < 5.0) Serial.println(" (Good)");
    else if (hdop < 10.0) Serial.println(" (Moderate)");
    else if (hdop < 20.0) Serial.println(" (Fair)");
    else Serial.println(" (Poor)");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 4. LOCATION DATA (only if fix exists)
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Latitude:          ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lat(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  Serial.print("║  Longitude:         ");
  if (gps.location.isValid()) {
    Serial.print(gps.location.lng(), 6);
    Serial.print("° (Age: ");
    Serial.print(gps.location.age());
    Serial.println("ms)");
  } else {
    Serial.println("N/A (waiting for fix)");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 5. ALTITUDE
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Altitude:          ");
  if (gps.altitude.isValid()) {
    Serial.print(gps.altitude.meters(), 2);
    Serial.println(" meters");
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 6. DATE & TIME
  // ─────────────────────────────────────────────────────────────
  Serial.print("║  Date/Time (UTC):   ");
  if (gps.date.isValid() && gps.time.isValid()) {
    Serial.printf("%02d/%02d/%04d %02d:%02d:%02d\n",
                  gps.date.month(), gps.date.day(), gps.date.year(),
                  gps.time.hour(), gps.time.minute(), gps.time.second());
  } else {
    Serial.println("N/A");
  }
  
  // ─────────────────────────────────────────────────────────────
  // 7. SENTENCE STATISTICS
  // ─────────────────────────────────────────────────────────────
  Serial.println("╠════════════════════════════════════════════════════════════╣");
  Serial.printf("║  Total Sentences:   %lu\n", gps.sentencesWithFix());
  Serial.printf("║  Passed Checksum:   %lu\n", gps.passedChecksum());
  Serial.printf("║  Failed Checksum:   %lu\n", gps.failedChecksum());
  
  // ─────────────────────────────────────────────────────────────
  // 8. DETAILED SATELLITE LIST (with SNR)
  // ─────────────────────────────────────────────────────────────
  if (satelliteCount > 0) {
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    Serial.println("║  SATELLITE DETAILS (PRN, Elev, Azim, SNR, Status)         ║");
    Serial.println("╠════════════════════════════════════════════════════════════╣");
    
    for (int i = 0; i < satelliteCount; i++) {
      Serial.printf("║  [%02d] PRN:%02d  Elev:%02d°  Azim:%03d°  SNR:%02ddB  %s\n",
                    i + 1,
                    satellites[i].prn,
                    satellites[i].elevation,
                    satellites[i].azimuth,
                    satellites[i].snr,
                    satellites[i].tracked ? "✅ TRACKED" : "❌ NOT TRACKED");
    }
  }
  
  Serial.println("╚════════════════════════════════════════════════════════════╝\n");
}

// ═══════════════════════════════════════════════════════════════
// DIAGNOSTIC WARNINGS
// ═══════════════════════════════════════════════════════════════
void printDiagnostics(unsigned long charsProcessed) {
  if (charsProcessed < 10) {
    Serial.println("⚠️  WARNING: NO GPS DATA RECEIVED!");
    Serial.println("   Possible causes:");
    Serial.println("   • GPS module not powered");
    Serial.println("   • Wrong RX/TX pins (check wiring)");
    Serial.println("   • Incorrect baud rate (try 9600 or 115200)");
    Serial.println("   • GPS TX not connected to ESP32 RX");
  } else if (gps.passedChecksum() == 0) {
    Serial.println("⚠️  WARNING: Receiving data but no valid NMEA sentences!");
    Serial.println("   • Checksum errors detected");
    Serial.println("   • Check for electrical noise or bad connections");
  } else if (!gps.location.isValid() && satelliteCount == 0) {
    Serial.println("⚠️  WARNING: Valid sentences but no satellite data!");
    Serial.println("   • GPS may be indoors or obstructed");
    Serial.println("   • Move to area with clear sky view");
    Serial.println("   • Cold start may take 30+ seconds");
  }
}

// ═══════════════════════════════════════════════════════════════
// SETUP
// ═══════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println("\
```

