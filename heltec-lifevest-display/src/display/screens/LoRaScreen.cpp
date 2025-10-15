#include "LoRaScreen.h"
#include "../DisplayManager.h"
#include <Arduino.h>

LoRaScreen::LoRaScreen(DisplayManager* displayManager) : BaseScreen(displayManager) {}

void LoRaScreen::draw() {
    displayManager->clearDisplay();
    displayManager->setFont(ArialMT_Plain_16);
    displayManager->setTextAlignment(TEXT_ALIGN_LEFT);
    displayManager->drawString(0, 0, "LoRa Status");

    displayManager->setFont(ArialMT_Plain_10);
    displayManager->setTextAlignment(TEXT_ALIGN_RIGHT);
    displayManager->drawString(128, 0, String(batteryPercent(heltec_vbat())) + "%");

    displayManager->setTextAlignment(TEXT_ALIGN_LEFT);
    displayManager->drawString(0, 20, "TX: " + lastLoraStatus);
    displayManager->drawString(0, 32, String(LORA_FREQUENCY, 1) + " MHz");
    displayManager->drawString(0, 44, "SF" + String(LORA_SPREADING_FACTOR));
    displayManager->drawString(0, 56, String(LORA_POWER) + " dBm");

    displayManager->display();
}

void LoRaScreen::update() {
    // Update LoRa status dynamically
    lastLoraStatus = getLoRaStatus(); // Assume this function retrieves the current LoRa status
}

void LoRaScreen::handleButtonPress() {
    // Handle button press for instant response
    if (button.isSingleClick()) {
        // Logic for single click, e.g., refresh the screen
        update();
        draw();
    }
}

String LoRaScreen::getLoRaStatus() {
    // Placeholder for actual LoRa status retrieval logic
    return "Connected"; // Example status
}