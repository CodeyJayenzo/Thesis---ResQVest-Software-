#include "GPSMagScreen.h"
#include "DisplayManager.h"
#include "GPSHandler.h"
#include "MagnetometerHandler.h"
#include <Arduino.h>

GPSMagScreen::GPSMagScreen(DisplayManager* displayManager)
    : BaseScreen(displayManager) {}

void GPSMagScreen::initialize() {
    // Initialization code for the GPS and Magnetometer
    gpsHandler.init();
    magnetometerHandler.init();
}

void GPSMagScreen::update() {
    // Update GPS and Magnetometer data
    gpsHandler.update();
    magnetometerHandler.update();
}

void GPSMagScreen::draw() {
    displayManager->clearDisplay();
    
    // Draw GPS data
    if (gpsHandler.isValid()) {
        displayManager->drawString(0, 0, "GPS: " + String(gpsHandler.getLatitude(), 6));
        displayManager->drawString(0, 10, "Lng: " + String(gpsHandler.getLongitude(), 6));
    } else {
        displayManager->drawString(0, 0, "GPS: No Fix");
    }

    // Draw Magnetometer data
    if (magnetometerHandler.isValid()) {
        displayManager->drawString(0, 20, "Mag X: " + String(magnetometerHandler.getX()));
        displayManager->drawString(0, 30, "Mag Y: " + String(magnetometerHandler.getY()));
        displayManager->drawString(0, 40, "Mag Z: " + String(magnetometerHandler.getZ()));
    } else {
        displayManager->drawString(0, 20, "Mag: No Data");
    }

    displayManager->display();
}

void GPSMagScreen::handleButtonPress() {
    // Handle button press for instant response
    displayManager->nextScreen();
}