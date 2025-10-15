#include "DeviceScreen.h"
#include "DisplayManager.h"
#include <heltec_unofficial.h>

DeviceScreen::DeviceScreen(DisplayManager* displayManager) 
    : BaseScreen(displayManager) {}

void DeviceScreen::draw() {
    displayManager->clearDisplay();
    displayManager->setFont(ArialMT_Plain_16);
    displayManager->setTextAlignment(TEXT_ALIGN_LEFT);
    
    displayManager->drawString(0, 0, "DEVICE INFO");
    
    displayManager->setFont(ArialMT_Plain_10);
    displayManager->drawString(0, 20, "ID: " + String(DEVICE_ID));
    displayManager->drawString(0, 32, "Key: " + String(DEVICE_KEY));
    
    float vbat = heltec_vbat();
    displayManager->drawString(0, 44, "Battery: " + String(vbat, 2) + "V");
    
    displayManager->display();
}

void DeviceScreen::update() {
    // Update logic can be added here if needed
}

void DeviceScreen::onButtonPress() {
    // Handle button press events if necessary
}