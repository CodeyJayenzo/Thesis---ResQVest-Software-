#ifndef SYSTEMSCREEN_H
#define SYSTEMSCREEN_H

#include "BaseScreen.h"

class SystemScreen : public BaseScreen {
public:
    SystemScreen(DisplayManager* displayManager);
    void update() override;
    void draw() override;
    void handleButtonPress() override;

private:
    void drawSystemStatus();
    void drawWarnings();
    void drawUptime();
    
    String lastError;
    uint32_t startTime;
};

#endif // SYSTEMSCREEN_H