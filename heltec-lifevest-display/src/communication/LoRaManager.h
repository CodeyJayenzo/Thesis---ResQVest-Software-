#ifndef LORAMANAGER_H
#define LORAMANAGER_H

#include <Arduino.h>
#include <RADIOLIB.h>

class LoRaManager {
public:
    LoRaManager(float frequency, float bandwidth, int spreadingFactor, int power);
    void begin();
    void send(const String& payload);
    String receive();
    bool isInitialized() const;

private:
    float frequency;
    float bandwidth;
    int spreadingFactor;
    int power;
    bool initialized;
    SX1262 radio;
};

#endif // LORAMANAGER_H