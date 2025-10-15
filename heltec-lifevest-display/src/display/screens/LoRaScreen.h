#ifndef LORASCREEN_H
#define LORASCREEN_H

#include "BaseScreen.h"

class LoRaScreen : public BaseScreen {
public:
    LoRaScreen();
    void update() override;
    void draw() override;
    void setLoRaStatus(const String& status);
    void setFrequency(float frequency);
    void setSpreadingFactor(int sf);
    void setOutputPower(int power);

private:
    String loraStatus;
    float frequency;
    int spreadingFactor;
    int outputPower;

    void drawLoRaStatus();
    void drawLoRaSettings();
};

#endif // LORASCREEN_H