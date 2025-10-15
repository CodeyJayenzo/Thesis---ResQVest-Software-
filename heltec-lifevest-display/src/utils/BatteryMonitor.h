#ifndef BATTERYMONITOR_H
#define BATTERYMONITOR_H

#include <Arduino.h>

class BatteryMonitor {
public:
    BatteryMonitor(int pin);
    void begin();
    float readVoltage();
    int getBatteryPercentage();
    bool isBatteryLow(float threshold);

private:
    int _pin;
    static constexpr float BATTERY_V_EMPTY = 3.55f;
    static constexpr float BATTERY_V_FULL = 4.20f;
};

#endif // BATTERYMONITOR_H