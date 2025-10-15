#ifndef GSMHANDLER_H
#define GSMHANDLER_H

#include <Arduino.h>

class GSMHandler {
public:
    GSMHandler(int rxPin, int txPin);
    void begin(long baudRate);
    void update();
    String getSignalStrength();
    String getPhoneNumber();
    bool isReady();

private:
    int _rxPin;
    int _txPin;
    String _phoneNumber;
    String _signalStrength;
    bool _ready;

    void sendATCommand(const String& command);
    void parseResponse(const String& response);
};

#endif // GSMHANDLER_H