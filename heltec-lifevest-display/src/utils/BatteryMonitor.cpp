#include "BatteryMonitor.h"
#include <Arduino.h>

BatteryMonitor::BatteryMonitor(int pin) : batteryPin(pin) {
    pinMode(batteryPin, INPUT);
}

float BatteryMonitor::readVoltage() {
    int rawValue = analogRead(batteryPin);
    float voltage = (rawValue / 4095.0) * 3.3; // Assuming a 3.3V reference
    return voltage;
}

int BatteryMonitor::getBatteryPercentage(float voltage) {
    if (voltage <= BATTERY_V_EMPTY) return 0;
    if (voltage >= BATTERY_V_FULL) return 100;
    float percentage = (voltage - BATTERY_V_EMPTY) * 100.0 / (BATTERY_V_FULL - BATTERY_V_EMPTY);
    return static_cast<int>(percentage + 0.5);
}

String BatteryMonitor::getBatteryStatus() {
    float voltage = readVoltage();
    int percentage = getBatteryPercentage(voltage);
    return String(percentage) + "% (" + String(voltage, 2) + "V)";
}