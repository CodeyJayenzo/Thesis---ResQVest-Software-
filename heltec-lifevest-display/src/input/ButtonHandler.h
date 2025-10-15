#ifndef BUTTONHANDLER_H
#define BUTTONHANDLER_H

#include <Arduino.h>

class ButtonHandler {
public:
    ButtonHandler(int pin);
    void begin();
    void update();
    bool isSingleClick();
    bool isDoubleClick();

private:
    int buttonPin;
    unsigned long lastPressTime;
    unsigned long lastClickTime;
    int clickCount;
    static const unsigned long DOUBLE_CLICK_DELAY = 300; // milliseconds
    static const unsigned long LONG_PRESS_DELAY = 1000; // milliseconds
    bool buttonPressed;
};

#endif // BUTTONHANDLER_H