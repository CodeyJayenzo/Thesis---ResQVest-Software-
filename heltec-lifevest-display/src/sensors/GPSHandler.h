#ifndef GPSHANDLER_H
#define GPSHANDLER_H

#include <TinyGPS++.h>
#include <HardwareSerial.h>

class GPSHandler {
public:
    GPSHandler(HardwareSerial& serial);
    void begin(unsigned long baud);
    void update();
    bool isValid() const;
    double latitude() const;
    double longitude() const;
    String fixStatus() const;
    String signalStrength() const;

private:
    HardwareSerial& gpsSerial;
    TinyGPSPlus gps;
    bool gpsValid;
    double gpsLat;
    double gpsLng;
    String gpsFixStatus;
};

#endif // GPSHANDLER_H