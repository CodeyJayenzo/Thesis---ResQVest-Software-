#include "LoRaManager.h"
#include <Arduino.h>
#include <RADIOLIB.h>

LoRaManager::LoRaManager(SX1262& radio) : radio(radio) {
}

void LoRaManager::begin(float frequency, float bandwidth, int spreadingFactor, int power) {
    Serial.println("[LoRaManager] Initializing LoRa...");
    int state = radio.begin();
    if (state != RADIOLIB_ERR_NONE) {
        Serial.printf("[LoRaManager] Initialization failed: %d\n", state);
        return;
    }
    radio.setFrequency(frequency);
    radio.setBandwidth(bandwidth);
    radio.setSpreadingFactor(spreadingFactor);
    radio.setOutputPower(power);
    Serial.println("[LoRaManager] LoRa Initialized");
}

void LoRaManager::send(const String& payload) {
    if (payload.length() > 255) {
        Serial.println("[LoRaManager] Payload too large");
        return;
    }
    int state = radio.transmit(payload);
    if (state == RADIOLIB_ERR_NONE) {
        Serial.println("[LoRaManager] Transmission successful");
    } else {
        Serial.printf("[LoRaManager] Transmission failed: %d\n", state);
    }
}

void LoRaManager::receive() {
    String receivedData;
    int state = radio.receive(receivedData);
    if (state == RADIOLIB_ERR_NONE) {
        Serial.printf("[LoRaManager] Received: %s\n", receivedData.c_str());
    } else {
        Serial.printf("[LoRaManager] Receive failed: %d\n", state);
    }
}

bool LoRaManager::isInitialized() const {
    return radio.isInitialized();
}