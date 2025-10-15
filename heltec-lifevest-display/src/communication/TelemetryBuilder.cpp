#include "TelemetryBuilder.h"
#include <ArduinoJson.h>

TelemetryBuilder::TelemetryBuilder(const char* deviceId, const char* deviceKey)
    : deviceId(deviceId), deviceKey(deviceKey) {}

String TelemetryBuilder::buildTelemetry(const GPSData& gpsData, const GSMData& gsmData, const MagnetometerData& magData, const BatteryData& batteryData) {
    StaticJsonDocument<512> doc;

    JsonObject device = doc.createNestedObject("device");
    device["id"] = deviceId;
    device["key"] = deviceKey;

    JsonObject gpsObj = doc.createNestedObject("gps");
    gpsObj["latitude"] = gpsData.latitude;
    gpsObj["longitude"] = gpsData.longitude;
    gpsObj["fix_status"] = gpsData.fixStatus;
    gpsObj["signal_strength"] = gpsData.signalStrength;

    JsonObject gsmObj = doc.createNestedObject("gsm");
    gsmObj["number"] = gsmData.number;
    gsmObj["signal_strength"] = gsmData.signalStrength;

    JsonObject magObj = doc.createNestedObject("magnetometer");
    magObj["x"] = magData.x;
    magObj["y"] = magData.y;
    magObj["z"] = magData.z;
    magObj["heading"] = magData.heading;

    JsonObject batteryObj = doc.createNestedObject("battery");
    batteryObj["level"] = batteryData.level;
    batteryObj["voltage"] = batteryData.voltage;

    String output;
    serializeJson(doc, output);
    return output;
}