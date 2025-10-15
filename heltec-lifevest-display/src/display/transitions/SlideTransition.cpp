#include "SlideTransition.h"
#include <Arduino.h>
#include <heltec_unofficial.h>

SlideTransition::SlideTransition(DisplayManager* displayManager) 
  : Transition(displayManager) {}

void SlideTransition::startTransition(BaseScreen* fromScreen, BaseScreen* toScreen) {
  displayManager->clearDisplay();
  
  int width = 128; // OLED width
  int height = 64; // OLED height
  int stepCount = 20; // Number of steps for the transition
  int stepWidth = width / stepCount;

  for (int step = 0; step < stepCount; step++) {
    displayManager->clearDisplay();
    
    // Draw the outgoing screen sliding out
    fromScreen->draw(0 - (step * stepWidth), 0);
    
    // Draw the incoming screen sliding in
    toScreen->draw(width - (step * stepWidth), 0);
    
    displayManager->updateDisplay();
    delay(20); // Adjust delay for speed of transition
  }
  
  // Finalize the transition
  displayManager->clearDisplay();
  toScreen->draw(0, 0);
  displayManager->updateDisplay();
}

void SlideTransition::update() {
  // Optional: Implement any update logic if needed during the transition
}