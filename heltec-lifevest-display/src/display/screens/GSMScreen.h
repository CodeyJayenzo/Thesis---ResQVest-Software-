#ifndef GSMSCREEN_H
#define GSMSCREEN_H

#include "BaseScreen.h"
#include <Arduino.h>
#include <TinyGPS++.h>
#include <heltec_unofficial.h>

class GSMScreen : public BaseScreen {
public:
    GSMScreen();
    void update(const String& gsmStatus, const String& gsmSignal, const String& gsmNumber, int batteryLevel);
    void draw() override;

private:
    String gsmStatus;
    String gsmSignal;
    String gsmNumber;
    int batteryLevel;
};

#endif // GSMSCREEN_H