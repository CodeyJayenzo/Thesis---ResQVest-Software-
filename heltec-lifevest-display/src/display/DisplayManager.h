#ifndef DISPLAYMANAGER_H
#define DISPLAYMANAGER_H

#include <Arduino.h>
#include <Heltec.h>
#include "screens/BaseScreen.h"
#include "transitions/Transition.h"

class DisplayManager {
public:
    DisplayManager();
    void init();
    void update();
    void setScreen(BaseScreen* screen);
    void transitionTo(BaseScreen* newScreen, Transition* transition);
    void handleButtonPress();

private:
    BaseScreen* currentScreen;
    BaseScreen* nextScreen;
    Transition* currentTransition;
    unsigned long lastUpdate;
    bool transitioning;

    void drawCurrentScreen();
    void updateTransition();
};

#endif // DISPLAYMANAGER_H