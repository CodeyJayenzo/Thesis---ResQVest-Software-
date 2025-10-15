#include "SystemScreen.h"
#include "../../DisplayManager.h"
#include "../../../utils/TimeUtils.h"

SystemScreen::SystemScreen(DisplayManager* displayManager) : BaseScreen(displayManager) {}

void SystemScreen::draw() {
    displayManager->clearDisplay();
    displayManager->setFont(ArialMT_Plain_16);
    displayManager->setTextAlignment(TEXT_ALIGN_LEFT);
    
    displayManager->drawString(0, 0, "SYSTEM STATUS");
    
    displayManager->setFont(ArialMT_Plain_10);
    displayManager->drawString(0, 20, "LifeVest Active");
    displayManager->drawString(0, 32, "TX Interval: " + String(TELEMETRY_INTERVAL_MS / 1000) + "s");
    
    if (lastError != "None") {
        displayManager->drawString(0, 44, "Error: " + lastError.substring(0, 16));
    } else if (!gpsValid) {
        displayManager->drawString(0, 44, "Warning: No GPS");
    } else if (!magDataValid) {
        displayManager->drawString(0, 44, "Warning: No Mag");
    } else {
        displayManager->drawString(0, 44, "All Systems OK");
    }
    
    displayManager->drawString(0, 56, "Uptime: " + String(millis() / 1000) + "s");
    
    displayManager->display();
}

void SystemScreen::update() {
    draw();
}