#include "GSMScreen.h"
#include "DisplayManager.h"
#include <Arduino.h>

GSMScreen::GSMScreen(DisplayManager* displayManager) : BaseScreen(displayManager) {}

void GSMScreen::setup() {
    Serial.println("[GSMScreen] Setup");
}

void GSMScreen::update() {
    // Update GSM information
    gsmSignal = gsmHandler.getSignalStrength();
    gsmStatus = gsmHandler.getStatus();
    gsmNumber = gsmHandler.getPhoneNumber();
}

void GSMScreen::draw() {
    displayManager->clear();
    displayManager->setFont(ArialMT_Plain_16);
    displayManager->setTextAlignment(TEXT_ALIGN_LEFT);
    displayManager->drawString(0, 0, "GSM Status");
    
    displayManager->setFont(ArialMT_Plain_10);
    displayManager->drawString(0, 20, "Signal: " + gsmSignal);
    displayManager->drawString(0, 32, "Status: " + gsmStatus);
    displayManager->drawString(0, 44, "Number: " + gsmNumber);
    
    displayManager->display();
}

void GSMScreen::handleButtonPress() {
    // Handle button press for instant response
    displayManager->nextScreen();
}