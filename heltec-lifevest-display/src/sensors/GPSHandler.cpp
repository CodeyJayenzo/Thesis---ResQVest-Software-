#include "GPSHandler.h"
#include <TinyGPS++.h>
#include <HardwareSerial.h>

TinyGPSPlus gps;
HardwareSerial& gpsSerial;

GPSHandler::GPSHandler(HardwareSerial& serial) : gpsSerial(serial) {
}

void GPSHandler::begin(unsigned long baud) {
    gpsSerial.begin(baud);
}

void GPSHandler::update() {
    while (gpsSerial.available() > 0) {
        char c = gpsSerial.read();
        gps.encode(c);
    }
}

bool GPSHandler::isValid() const {
    return gps.location.isValid();
}

double GPSHandler::latitude() const {
    return gps.location.lat();
}

double GPSHandler::longitude() const {
    return gps.location.lng();
}

String GPSHandler::fixStatus() const {
    if (gps.location.isValid()) {
        return "Fix OK";
    } else {
        return "No Fix";
    }
}

String GPSHandler::signalStrength() const {
    if (!gps.satellites.isValid()) return "Unknown";
    int sats = gps.satellites.value();
    if (sats >= 6) return "Excellent";
    if (sats >= 4) return "Good";
    if (sats >= 2) return "Fair";
    return "Poor";
}