#ifndef BASESCREEN_H
#define BASESCREEN_H

#include <Arduino.h>
#include <Heltec.h>

class BaseScreen {
public:
    virtual void setup() = 0;
    virtual void update() = 0;
    virtual void draw() = 0;
    virtual void onEnter() = 0;
    virtual void onExit() = 0;

protected:
    void clearDisplay() {
        Heltec.display->clear();
    }

    void refreshDisplay() {
        Heltec.display->display();
    }
};

#endif // BASESCREEN_H