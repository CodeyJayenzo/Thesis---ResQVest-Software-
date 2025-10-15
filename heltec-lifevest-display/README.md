# Heltec LifeVest Display Project

This project is designed for the Heltec ESP32 LoRa V3, utilizing a 128x64 OLED display to provide real-time telemetry and status updates for a life vest system. The system integrates various sensors, including GPS, GSM, and a magnetometer, to monitor and display critical information.

## Project Structure

The project is organized into several directories, each serving a specific purpose:

- **src/**: Contains the main application code.
  - **main.cpp**: Entry point of the application, initializes the system and manages the main loop.
  - **display/**: Manages the OLED display and screen transitions.
    - **DisplayManager.h/cpp**: Handles display updates and transitions between screens.
    - **screens/**: Contains individual screen implementations.
      - **BaseScreen.h/cpp**: Base class for all screens.
      - **GSMScreen.h/cpp**: Displays GSM information.
      - **LoRaScreen.h/cpp**: Displays LoRa status.
      - **GPSMagScreen.h/cpp**: Displays GPS and magnetometer data.
      - **DeviceScreen.h/cpp**: Displays device information.
      - **SystemScreen.h/cpp**: Displays system status.
    - **transitions/**: Implements screen transition effects.
      - **Transition.h**: Interface for screen transitions.
      - **SlideTransition.cpp**: Implements slide transitions.
      - **FadeTransition.cpp**: Implements fade transitions.
  - **sensors/**: Manages sensor data retrieval and processing.
    - **GPSHandler.h/cpp**: Handles GPS data.
    - **GSMHandler.h/cpp**: Handles GSM data.
    - **MagnetometerHandler.h/cpp**: Handles magnetometer data.
  - **communication/**: Manages communication protocols.
    - **LoRaManager.h/cpp**: Handles LoRa communication.
    - **TelemetryBuilder.h/cpp**: Constructs telemetry data for transmission.
  - **input/**: Manages button inputs.
    - **ButtonHandler.h/cpp**: Handles button interactions.
  - **utils/**: Contains utility functions.
    - **BatteryMonitor.h/cpp**: Monitors battery status.
    - **TimeUtils.h/cpp**: Provides time-related utility functions.
  - **config/**: Contains configuration settings.
    - **Config.h**: Configuration constants.
    - **PinDefinitions.h**: Pin assignments for hardware components.
- **include/**: Contains version information.
  - **version.h**: Version details for the project.
- **lib/**: Documentation for any libraries used.
- **test/**: Documentation for testing procedures.
- **platformio.ini**: Configuration file for PlatformIO.
- **README.md**: Project documentation.

## Setup Instructions

1. **Clone the Repository**: Clone this repository to your local machine.
2. **Install Dependencies**: Ensure you have the necessary libraries installed for the ESP32 and OLED display.
3. **Configure PlatformIO**: Open the `platformio.ini` file and adjust any settings as necessary for your environment.
4. **Upload the Code**: Connect your Heltec ESP32 LoRa V3 and upload the code using PlatformIO.
5. **Power On**: Once uploaded, power on the device to see the display in action.

## Usage Guidelines

- **Single Click**: Navigate through the different screens displaying various information.
- **Double Click**: Toggle the display on and off.

## Contributing

Contributions are welcome! Please feel free to submit a pull request or open an issue for any enhancements or bug fixes.

## License

This project is licensed under the MIT License. See the LICENSE file for more details.