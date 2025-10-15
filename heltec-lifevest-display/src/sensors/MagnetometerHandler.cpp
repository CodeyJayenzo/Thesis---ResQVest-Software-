#include "MagnetometerHandler.h"
#include <Wire.h>

MagnetometerHandler::MagnetometerHandler(int sdaPin, int sclPin) {
    Wire.begin(sdaPin, sclPin);
    magDataValid = false;
}

bool MagnetometerHandler::init() {
    Serial.println("[MAG] Initializing Magnetometer...");
    Wire.beginTransmission(HMC5883L_ADDR);
    Wire.write(0x00);
    Wire.write(0x70); // Set to 8-average, 15 Hz default, normal measurement
    if (Wire.endTransmission() == 0) {
        Serial.println("[MAG] Magnetometer initialized successfully.");
        return true;
    }
    Serial.println("[MAG] Magnetometer initialization failed.");
    return false;
}

bool MagnetometerHandler::readData() {
    Wire.beginTransmission(HMC5883L_ADDR);
    Wire.write(0x03); // Set to read from the data register
    if (Wire.endTransmission() == 0) {
        Wire.requestFrom(HMC5883L_ADDR, 6);
        if (Wire.available() >= 6) {
            magX = (Wire.read() << 8) | Wire.read();
            magZ = (Wire.read() << 8) | Wire.read();
            magY = (Wire.read() << 8) | Wire.read();
            magDataValid = true;
            return true;
        }
    }
    magDataValid = false;
    return false;
}

int16_t MagnetometerHandler::getX() {
    return magX;
}

int16_t MagnetometerHandler::getY() {
    return magY;
}

int16_t MagnetometerHandler::getZ() {
    return magZ;
}

bool MagnetometerHandler::isDataValid() {
    return magDataValid;
}