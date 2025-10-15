#include "FadeTransition.h"
#include <Arduino.h>
#include <heltec_unofficial.h>

FadeTransition::FadeTransition(DisplayManager* displayManager) 
    : Transition(displayManager) {}

void FadeTransition::startTransition(BaseScreen* fromScreen, BaseScreen* toScreen, int duration) {
    this->fromScreen = fromScreen;
    this->toScreen = toScreen;
    this->duration = duration;
    this->startTime = millis();
    this->isTransitioning = true;
}

void FadeTransition::update() {
    if (!isTransitioning) return;

    unsigned long currentTime = millis();
    float progress = float(currentTime - startTime) / duration;

    if (progress >= 1.0f) {
        progress = 1.0f;
        isTransitioning = false;
        displayManager->setCurrentScreen(toScreen);
    }

    // Calculate the fade level
    uint8_t fadeLevel = (uint8_t)(255 * (1.0f - progress));

    // Clear the display and set the fade level
    display.clear();
    display.setContrast(fadeLevel);
    fromScreen->draw();
    display.display();

    // Draw the new screen with the current fade level
    display.setContrast(255 - fadeLevel);
    toScreen->draw();
    display.display();
}

bool FadeTransition::isTransitioning() const {
    return isTransitioning;
}