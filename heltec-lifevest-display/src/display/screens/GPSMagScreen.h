#ifndef GPSMAGSCREEN_H
#define GPSMAGSCREEN_H

#include "BaseScreen.h"
#include <TinyGPS++.h>
#include <Wire.h>

class GPSMagScreen : public BaseScreen {
public:
    GPSMagScreen();
    void update() override;
    void draw() override;
    void setGPSData(double latitude, double longitude, bool valid);
    void setMagnetometerData(int16_t x, int16_t y, int16_t z, bool valid);

private:
    double gpsLat;
    double gpsLng;
    bool gpsValid;
    int16_t magX;
    int16_t magY;
    int16_t magZ;
    bool magDataValid;

    String getDirection(float x, float y);
    String getOrientation(float z);
};

#endif // GPSMAGSCREEN_H