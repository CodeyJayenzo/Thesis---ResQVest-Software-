#include <Arduino.h>
#include <Wire.h>
#include <heltec_unofficial.h>
#include "DisplayManager.h"
#include "ButtonHandler.h"
#include "GPSHandler.h"
#include "GSMHandler.h"
#include "MagnetometerHandler.h"
#include "LoRaManager.h"
#include "TelemetryBuilder.h"
#include "BatteryMonitor.h"
#include "TimeUtils.h"

// Global instances
DisplayManager displayManager;
ButtonHandler buttonHandler;
GPSHandler gpsHandler;
GSMHandler gsmHandler;
MagnetometerHandler magnetometerHandler;
LoRaManager loraManager;
TelemetryBuilder telemetryBuilder;

void setup() {
    Serial.begin(115200);
    delay(2000);
    
    Serial.println("Initializing system...");
    
    // Initialize display
    heltec_setup();
    displayManager.init();
    
    // Initialize sensors
    gpsHandler.init();
    gsmHandler.init();
    magnetometerHandler.init();
    
    // Initialize LoRa
    loraManager.init();
    
    // Initialize button handler
    buttonHandler.init();
    
    Serial.println("System initialized.");
}

void loop() {
    // Handle button inputs
    buttonHandler.update();
    
    // Update sensor data
    gpsHandler.update();
    gsmHandler.update();
    magnetometerHandler.update();
    
    // Update display
    displayManager.update();
    
    // Send telemetry data
    telemetryBuilder.sendData(gpsHandler.getData(), gsmHandler.getData(), magnetometerHandler.getData());
    
    // Delay for a short period to avoid overwhelming the loop
    delay(100);
}