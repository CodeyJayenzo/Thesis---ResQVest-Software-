#ifndef CONFIG_H
#define CONFIG_H

// Device Configuration
static const char* DEVICE_ID = "lifev01";
static const char* DEVICE_KEY = "key123";

// LoRa Configuration
static const float LORA_FREQUENCY = 915.0f;
static const float LORA_BANDWIDTH = 125.0f;
static const int LORA_SPREADING_FACTOR = 9;
static const int LORA_POWER = 15;

// Telemetry Configuration
static const uint32_t TELEMETRY_INTERVAL_MS = 5000;

// Display Configuration
static const uint8_t TOTAL_SCREENS = 5;
static const uint32_t DISPLAY_REFRESH_MS = 1000;

// GPS Configuration
static const int GPS_RX_PIN = 7;
static const int GPS_TX_PIN = 6;
static const int GPS_BAUD = 9600;

// GSM Configuration
static const int GSM_RX_PIN = 19;
static const int GSM_TX_PIN = 20;
static const int GSM_RESET_PIN = 21;

// Magnetometer I2C Configuration
static const int I2C_SDA_PIN = 41;
static const int I2C_SCL_PIN = 42;
#define HMC5883L_ADDR 0x1E

// Battery Configuration
static constexpr float BATTERY_V_EMPTY = 3.55f;
static constexpr float BATTERY_V_FULL = 3.90f;

#endif // CONFIG_H