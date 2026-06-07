# GPS Tracking System - Maritime Safety Dashboard

A real-time GPS tracking system for maritime safety featuring life vests and receiver devices with LoRa communication, WebSocket updates, and MongoDB storage.

## 🚀 Features

- **Real-time Tracking**: Live GPS location updates on Google Maps
- **Device Management**: Register and manage life vests and receiver devices
- **SOS Alerts**: Emergency alert system with instant notifications
- **WebSocket Integration**: Real-time bidirectional communication
- **Multi-user Support**: Admin and worker role management
- **Geofencing**: Create circular and rectangular geofence zones
- **Battery Monitoring**: Track device battery levels
- **GSM Integration**: Phone number tracking and signal monitoring
- **Hotlines Management**: Emergency contact database
- **Dark Green Theme**: Professional maritime-themed UI

## 📋 Prerequisites

- Python 3.8 or higher
- MongoDB 4.4 or higher
- Google Maps API key
- ESP32 devices (Heltec LoRa V3)

## 🔧 Installation

### 1. Clone the Repository

```bash
git clone https://github.com/marasigannathan77/gps-tracking-system.git
cd gps-tracking-system
```

### 2. Create Virtual Environment

```bash
python -m venv venv

# Windows
venv\Scripts\activate

# Linux/Mac
source venv/bin/activate
```

### 3. Install Dependencies

```bash
pip install -r requirements.txt
```

### 4. Configure Environment Variables

Create a `.env` file in the root directory:

```env
# Google Maps API Key
GOOGLE_MAPS_API_KEY=your_google_maps_api_key_here

# Flask Secret Key
SECRET_KEY=your_secret_key_here

# MongoDB Connection
MONGO_URI=mongodb://localhost:27017/gps_tracking_db

# Ngrok Auth Token (optional for remote access)
NGROK_AUTHTOKEN=your_ngrok_token_here

# Server Ports
PORT=5000
WS_PORT=8766
```

### 5. Start MongoDB

```bash
# Windows
mongod --dbpath C:\data\db

# Linux/Mac
sudo systemctl start mongodb
```

### 6. Run the Application

```bash
python app.py
```

The application will automatically:
- Start Flask server on port 5000
- Start WebSocket server on port 8766
- Initialize MongoDB collections

Access the dashboard at: `http://localhost:5000`

## 📱 ESP32 Setup (PlatformIO)

### Life Vest Device

```bash
cd c_code
# Upload life.cpp to Heltec LoRa V3
pio run -t upload
```

### Receiver Device

```bash
cd c_code
# Upload rec.cpp to Heltec LoRa V3
pio run -t upload
```

## 🎯 Usage

### Admin Account

Default login:
- Email: `admin@admin.com`
- Password: `admin`

### Dashboard Features

1. **Device Registration**
   - Click "+ Add Device"
   - Enter Device ID and Device Key
   - Select type (Life Vest or Receiver)

2. **View Real-time Data**
   - GPS location updates every 5 seconds
   - Battery percentage monitoring
   - SOS status tracking

3. **Map Controls**
   - Click device to view details
   - Create geofence zones (Circle/Box)
   - Select and delete geofences

4. **User Management**
   - Navigate to Management page
   - Add workers or admins
   - Edit user permissions

## 📊 System Architecture

```
┌─────────────┐         ┌──────────────┐         ┌─────────────┐
│   ESP32     │         │   Flask      │         │   MongoDB   │
│  Life Vest  │◄───────►│   Server     │◄───────►│   Database  │
└─────────────┘  LoRa   └──────────────┘         └─────────────┘
      │                        │
      │                        │ WebSocket
      │                  ┌─────▼─────┐
      │                  │ WebSocket │
      │                  │  Server   │
      │                  └─────┬─────┘
      │                        │
      │                  ┌─────▼─────┐
      └──────────────────►  Dashboard│
           LoRa           │    Web    │
                          └───────────┘
```

## 🗂️ Project Structure

```
RESQTrack/
├── app.py                     # Main Flask application
├── database.py                # MongoDB database layer
├── websocket_server.py        # Real-time WebSocket server
├── start.py                   # Entry point (Flask + WebSocket + Tunnel)
├── hotline_library.py         # Emergency hotline data
├── .env                       # Environment variables
├── .gitignore                 # Git ignore rules
│
├── static/
│   ├── css/
│   │   ├── shared.css                    # Global shared styles
│   │   ├── styles.css                    # Homepage styles
│   │   ├── dashboard_style.css           # Dashboard styles
│   │   ├── login_style.css               # Login page styles
│   │   ├── management_style.css          # Management page styles
│   │   ├── alarm_history_style.css       # Alarm history styles
│   │   ├── location_history_style.css    # Location history styles
│   │   ├── hotlines_style.css            # Hotline page styles
│   │   ├── emergency_access_style.css    # Emergency access styles
│   │   └── emergency_responder_style.css # Responder page styles
│   │
│   ├── js/
│   │   ├── dashboard.js                  # Live map, geofence, SOS alerts
│   │   ├── websocket_client.js           # WebSocket client handler
│   │   ├── leaflet_map.js                # Leaflet map utilities
│   │   ├── login_sign-up_page.js         # Login form handling
│   │   ├── homepage.js                   # Homepage interactions
│   │   ├── management.js                 # Worker account operations
│   │   ├── alarm_history.js              # Alarm table and filtering
│   │   ├── location_history.js           # Location trail playback
│   │   ├── hotlines.js                   # Hotline search
│   │   ├── emergency_access.js           # Emergency code entry
│   │   └── emergency_responder.js        # Responder alert view
│   │
│   ├── img/                              # Images and icons
│   ├── data/                             # Static data files
│   └── uploads/avatars/                  # User avatar uploads
│
├── templates/
│   ├── login_sign-up_page.html           # Login and registration
│   ├── homepage.html                     # Landing page
│   ├── dashboard.html                    # Main monitoring dashboard
│   ├── management.html                   # Worker account management
│   ├── alarm_history.html                # SOS and geofence alarm logs
│   ├── location_history.html             # Device location trail
│   ├── hotlines.html                     # Emergency hotline directory
│   ├── emergency_access.html             # Public emergency info page
│   └── emergency_responder.html          # Responder emergency view
│
├── c_code/                               # ESP32 firmware files
│
└── trash/                                # Unused/backup files
```

## 🔌 API Endpoints

### Authentication
- `POST /api/login` - User login
- `POST /api/signup` - User registration
- `GET /logout` - User logout

### Devices
- `GET /api/devices` - List all devices
- `POST /api/devices` - Register new device
- `DELETE /api/devices/<device_id>` - Delete device

### Telemetry
- `GET /api/telemetry` - Get all telemetry
- `GET /api/telemetry/<device_id>` - Get device telemetry

### Users
- `GET /api/profile` - Get user profile
- `POST /api/profile` - Update profile
- `GET /api/workers` - List workers (admin only)
- `POST /api/workers` - Create worker (admin only)

### Hotlines
- `GET /api/hotlines` - List emergency hotlines
- `POST /api/hotlines` - Add hotline
- `PUT /api/hotlines/<id>` - Update hotline
- `DELETE /api/hotlines/<id>` - Delete hotline

## 🔐 Security

- Passwords hashed with Werkzeug SHA256
- Session-based authentication
- Device key verification for WebSocket
- Role-based access control (Admin/Worker)
- CORS protection

## 🐛 Troubleshooting

### Map Not Loading
- Verify Google Maps API key in `.env`
- Check browser console for errors
- Enable required APIs in Google Cloud Console

### WebSocket Connection Failed
- Ensure port 8766 is not blocked by firewall
- Check if WebSocket server is running
- Try `ws://localhost:8766` instead of IP address

### Device Not Appearing
- Verify device_id and device_key match
- Check ESP32 serial monitor for errors
- Ensure LoRa frequency matches (915MHz/433MHz)

### MongoDB Connection Error
- Start MongoDB service
- Check MONGO_URI in `.env`
- Verify database permissions

## � Dependencies

```
# Core Flask Dependencies
Flask==3.0.0
Flask-CORS==4.0.0
Werkzeug==3.0.1

# Database
pymongo==4.6.0
dnspython==2.4.2

# WebSocket Server
websockets==12.0

# Authentication & Security
python-dotenv==1.0.0
cryptography==41.0.7

# Date & Time Utilities
python-dateutil==2.8.2

# HTTP Requests
requests==2.31.0

# JSON Web Tokens
PyJWT==2.8.0

# Email Support
Flask-Mail==0.9.1

# Ngrok Integration (for remote access)
pyngrok==7.0.1

# Additional Utilities
colorama==0.4.6
typing-extensions==4.9.0
```

Install all dependencies:
```bash
pip install Flask==3.0.0 Flask-CORS==4.0.0 Werkzeug==3.0.1 pymongo==4.6.0 dnspython==2.4.2 websockets==12.0 python-dotenv==1.0.0 cryptography==41.0.7 python-dateutil==2.8.2 requests==2.31.0 PyJWT==2.8.0 Flask-Mail==0.9.1 pyngrok==7.0.1 colorama==0.4.6 typing-extensions==4.9.0
```

## 📄 Program Listing

### Embedded Firmware

| File | Description |
|------|-------------|
| `mainlife.cpp` | LifeVest transmitter firmware — GPS tracking, LoRa data transmission with Miniz compression, SOS button alerts, GSM fallback SMS, and OLED display |
| `mainrec.cpp` | Receiver station firmware — receives and decompresses LoRa data, forwards it to the web server via WebSocket, handles WiFi provisioning, device registration, SMS relay, and geofence alerts |

### Backend

| File | Description |
|------|-------------|
| `app.py` | Main Flask web application — user login, device management, geofence monitoring, SOS alerts, alarm/location history, emergency access |
| `websocket_server.py` | Real-time WebSocket server — receives telemetry from receiver, stores in MongoDB, forwards commands, monitors signal loss |
| `database.py` | Database layer for MongoDB — manages devices, telemetry, users, emergencies, and geofences |
| `start.py` | Application entry point — launches Flask server, WebSocket server, and Tunnelmole |
| `hotline_library.py` | Philippine emergency hotline reference data |

### Frontend Pages

| File | Description |
|------|-------------|
| `login_sign-up_page.html` | Login and registration |
| `homepage.html` | Landing page |
| `dashboard.html` | Main monitoring dashboard with live map |
| `management.html` | Worker account management |
| `alarm_history.html` | SOS and geofence alarm logs |
| `location_history.html` | Device location trail |
| `hotlines.html` | Emergency hotline directory |
| `emergency_access.html` | Public emergency info page |
| `emergency_responder.html` | Responder emergency view |

### JavaScript

| File | Description |
|------|-------------|
| `dashboard.js` | Live map tracking, geofence drawing, SOS alerts, device management |
| `websocket_client.js` | WebSocket client connection handler |
| `leaflet_map.js` | Leaflet map utilities |
| `login_sign-up_page.js` | Login form handling |
| `homepage.js` | Homepage interactions |
| `management.js` | Worker account operations |
| `alarm_history.js` | Alarm table and filtering |
| `location_history.js` | Location trail playback |
| `hotlines.js` | Hotline search |
| `emergency_access.js` | Emergency code entry |
| `emergency_responder.js` | Responder alert view |

### Data Flow

LifeVest sends GPS and SOS data via LoRa to the Receiver. The Receiver forwards it over WebSocket to the Web Server, which stores it in MongoDB and displays it on the Dashboard. Commands flow in reverse. The Receiver also sends SMS during SOS emergencies.

**Protocols used:** LoRa (915 MHz), WebSocket, HTTP REST, GSM/SMS

### Key Features

- Real-time GPS tracking with live map
- LoRa long-range communication (3–4 km)
- Miniz data compression
- SOS emergency alert with SMS
- Geofence monitoring with breach alerts
- Multiple lifevests per receiver
- ESP-Touch WiFi provisioning
- Role-based dashboard (admin/worker)
- Emergency access codes for responders
- Offline-resilient command queue
- GSM fallback when LoRa is lost

## �📝 License

MIT License - See LICENSE file for details

## 👥 Contributors

- Jayenzo Marasigan - Lead Developer

## 📞 Support

For issues and questions:
- GitHub Issues: [Project Issues](https://github.com/marasigannathan77/gps-tracking-system/issues)
- Email: jayenzo.marasigan@example.com

## 🙏 Acknowledgments

- Heltec ESP32 LoRa V3 library
- Flask framework
- MongoDB database
- Google Maps API
- RadioLib for LoRa communication

---

**⚠️ Warning**: This system is designed for maritime safety. Always test thoroughly before deployment in real-world scenarios.