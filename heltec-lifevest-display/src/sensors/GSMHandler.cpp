#include "GSMHandler.h"
#include <Arduino.h>

GSMHandler::GSMHandler(Stream& serial) : gsmSerial(serial), gsmSignal("No Signal"), gsmNumber("Unavailable"), gsmCSQ(-1) {
}

void GSMHandler::begin() {
    gsmSerial.begin(9600);
    delay(100);
    sendATCommand("AT");
}

void GSMHandler::update() {
    while (gsmSerial.available()) {
        char c = gsmSerial.read();
        if (c == '\n') {
            processLine(gsmLine);
            gsmLine = "";
        } else if (c != '\r') {
            gsmLine += c;
        }
    }
    
    if (millis() - lastGsmMs >= 2000) {
        lastGsmMs = millis();
        requestGSMInfo();
    }
}

void GSMHandler::requestGSMInfo() {
    sendATCommand("AT+CNUM");
    sendATCommand("AT+CSQ");
}

void GSMHandler::processLine(const String& line) {
    if (line.startsWith("+CNUM:")) {
        parsePhoneNumber(line);
    } else if (line.startsWith("+CSQ:")) {
        parseSignalQuality(line);
    }
}

void GSMHandler::parsePhoneNumber(const String& line) {
    int firstQuote = line.indexOf('"', 6);
    int secondQuote = line.indexOf('"', firstQuote + 1);
    if (firstQuote >= 0 && secondQuote > firstQuote) {
        gsmNumber = line.substring(firstQuote + 1, secondQuote);
    }
}

void GSMHandler::parseSignalQuality(const String& line) {
    int commaPos = line.indexOf(',');
    if (commaPos > 0) {
        String csqStr = line.substring(6, commaPos);
        gsmCSQ = csqStr.toInt();
        gsmSignal = csqToDbm(gsmCSQ);
    }
}

String GSMHandler::csqToDbm(int csq) {
    if (csq < 0 || csq > 31) return "No Signal";
    int dbm = (2 * csq) - 113;
    return String(dbm) + " dBm";
}

void GSMHandler::sendATCommand(const String& command) {
    gsmSerial.println(command);
    delay(100);
}