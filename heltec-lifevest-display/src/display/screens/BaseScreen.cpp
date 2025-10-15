#include "BaseScreen.h"
#include <Arduino.h>
#include <heltec_unofficial.h>

BaseScreen::BaseScreen(DisplayManager* displayManager) 
  : displayManager(displayManager) {}

void BaseScreen::init() {
  // Initialize screen-specific settings if needed
}

void BaseScreen::update() {
  // Update screen content dynamically
}

void BaseScreen::draw() {
  // Draw the screen content
  display.clear();
  display.setFont(ArialMT_Plain_16);
  display.setTextAlignment(TEXT_ALIGN_CENTER);
  display.drawString(64, 32, "Base Screen");
  display.display();
}

void BaseScreen::handleButtonPress() {
  // Handle button press events
}

void BaseScreen::transitionIn() {
  // Handle transition in effects
}

void BaseScreen::transitionOut() {
  // Handle transition out effects
}