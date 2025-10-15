#ifndef DEVICESCREEN_H
#define DEVICESCREEN_H

#include "BaseScreen.h"

class DeviceScreen : public BaseScreen {
public:
    DeviceScreen(DisplayManager* displayManager);
    void draw() override;
    void update() override;

private:
    void displayDeviceInfo();
    void displayBatteryStatus();
    void displayLoRaStatus();
    void displayGSMStatus();
};

#endif // DEVICESCREEN_H