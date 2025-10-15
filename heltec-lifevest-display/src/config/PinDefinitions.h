#ifndef PINDEFINITIONS_H
#define PINDEFINITIONS_H

// Pin definitions for the Heltec ESP32 LoRa V3
const int GPS_RX_PIN = 7;      // GPS module RX pin
const int GPS_TX_PIN = 6;      // GPS module TX pin
const int GSM_RX_PIN = 19;     // GSM module RX pin
const int GSM_TX_PIN = 20;     // GSM module TX pin
const int GSM_RESET_PIN = 21;  // GSM module reset pin
const int I2C_SDA_PIN = 41;    // I2C SDA pin for magnetometer
const int I2C_SCL_PIN = 42;    // I2C SCL pin for magnetometer
const int VEXT_PIN = 5;        // Vext pin for display power

#endif // PINDEFINITIONS_H