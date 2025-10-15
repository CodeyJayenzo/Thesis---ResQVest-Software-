#include "TimeUtils.h"
#include <time.h>

String getCurrentTimestamp() {
    struct tm timeinfo;
    if (!getLocalTime(&timeinfo)) {
        return "Error getting time";
    }
    char buffer[30];
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeinfo);
    return String(buffer);
}

unsigned long getCurrentMillis() {
    return millis();
}

void delayMillis(unsigned long milliseconds) {
    delay(milliseconds);
}