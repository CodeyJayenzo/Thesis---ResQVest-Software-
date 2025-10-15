#ifndef TIMEUTILS_H
#define TIMEUTILS_H

#include <Arduino.h>

class TimeUtils {
public:
    static String getCurrentTimestamp();
    static String formatDuration(unsigned long duration);
};

#endif // TIMEUTILS_H