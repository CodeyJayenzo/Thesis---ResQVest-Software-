#ifndef TELEMETRYBUILDER_H
#define TELEMETRYBUILDER_H

#include <ArduinoJson.h>

class TelemetryBuilder {
public:
    TelemetryBuilder(const char* deviceId, const char* deviceKey);
    String buildTelemetry(float latitude, float longitude, const String& gpsStatus, const String& gsmNumber, const String& gsmSignal, const String& magData, const String& batteryStatus);
    
private:
    const char* deviceId;
    const char* deviceKey;
};

#endif // TELEMETRYBUILDER_H