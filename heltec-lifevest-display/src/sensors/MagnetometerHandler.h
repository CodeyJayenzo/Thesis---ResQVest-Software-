#ifndef MAGNETOMETERHANDLER_H
#define MAGNETOMETERHANDLER_H

#include <Arduino.h>
#include <Wire.h>

class MagnetometerHandler {
public:
    MagnetometerHandler(int sdaPin, int sclPin);
    bool init();
    bool readData(float &x, float &y, float &z);
    String getDirection(float x, float y);
    String getOrientation(float z);

private:
    int _sdaPin;
    int _sclPin;
    static const int HMC5883L_ADDR = 0x1E;

    bool writeRegister(uint8_t reg, uint8_t value);
    bool readRegisters(uint8_t reg, uint8_t *buffer, int length);
};

#endif // MAGNETOMETERHANDLER_H