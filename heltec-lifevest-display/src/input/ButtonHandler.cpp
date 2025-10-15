#include "ButtonHandler.h"
#include <Arduino.h>

ButtonHandler::ButtonHandler() : lastButtonState(LOW), lastDebounceTime(0), debounceDelay(50), buttonPressed(false) {
}

void ButtonHandler::begin(int pin) {
    buttonPin = pin;
    pinMode(buttonPin, INPUT);
}

void ButtonHandler::update() {
    int reading = digitalRead(buttonPin);

    if (reading != lastButtonState) {
        lastDebounceTime = millis();
    }

    if ((millis() - lastDebounceTime) > debounceDelay) {
        if (reading != buttonPressed) {
            buttonPressed = reading;

            if (buttonPressed == HIGH) {
                handleButtonPress();
            }
        }
    }

    lastButtonState = reading;
}

void ButtonHandler::handleButtonPress() {
    // Trigger the action for button press
    Serial.println("Button Pressed!");
    // Here you can add the logic to switch screens or perform other actions
}