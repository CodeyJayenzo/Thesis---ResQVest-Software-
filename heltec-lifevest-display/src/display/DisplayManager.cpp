#include "DisplayManager.h"
#include "BaseScreen.h"
#include "GSMScreen.h"
#include "LoRaScreen.h"
#include "GPSMagScreen.h"
#include "DeviceScreen.h"
#include "SystemScreen.h"
#include "SlideTransition.h"
#include "FadeTransition.h"
#include <Arduino.h>

DisplayManager::DisplayManager() : currentScreenIndex(0), displayOn(true) {
    screens[0] = new GSMScreen();
    screens[1] = new LoRaScreen();
    screens[2] = new GPSMagScreen();
    screens[3] = new DeviceScreen();
    screens[4] = new SystemScreen();
    transition = new SlideTransition(); // Default transition
}

DisplayManager::~DisplayManager() {
    for (int i = 0; i < TOTAL_SCREENS; i++) {
        delete screens[i];
    }
    delete transition;
}

void DisplayManager::updateDisplay() {
    if (!displayOn) {
        clearDisplay();
        return;
    }

    screens[currentScreenIndex]->draw();
}

void DisplayManager::nextScreen() {
    int previousScreenIndex = currentScreenIndex;
    currentScreenIndex = (currentScreenIndex + 1) % TOTAL_SCREENS;
    transition->apply(previousScreenIndex, currentScreenIndex);
    updateDisplay();
}

void DisplayManager::toggleDisplay() {
    displayOn = !displayOn;
    if (displayOn) {
        updateDisplay();
    } else {
        clearDisplay();
    }
}

void DisplayManager::clearDisplay() {
    // Clear the display
    display.clear();
    display.display();
}

void DisplayManager::setTransition(Transition* newTransition) {
    delete transition; // Clean up old transition
    transition = newTransition;
}

void DisplayManager::handleButtonPress() {
    if (button.isSingleClick()) {
        nextScreen();
    } else if (button.isDoubleClick()) {
        toggleDisplay();
    }
}