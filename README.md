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
gps-tracking-system/
├── app.py                    # Main Flask application
├── database.py              # MongoDB operations
├── services.py              # Business logic
├── websocket_server.py      # WebSocket server
├── requirements.txt         # Python dependencies
├── .env                     # Environment variables
├── .gitignore              # Git ignore rules
│
├── static/
│   ├── css/
│   │   ├── dashboard_style.css
│   │   ├── homepage_style.css
│   │   ├── login_style.css
│   │   ├── management_style.css
│   │   └── hotlines_style.css
│   │
│   ├── js/
│   │   ├── dashboard.js
│   │   ├── websocket_client.js
│   │   ├── management.js
│   │   └── hotlines.js
│   │
│   └── img/
│       └── default_avatar.png
│
├── templates/
│   ├── dashboard.html
│   ├── homepage.html
│   ├── login_sign-up_page.html
│   ├── management.html
│   └── hotlines.html
│
├── c_code/                  # ESP32 firmware
│   ├── life.cpp            # Life vest code
│   └── rec.cpp             # Receiver code
│
└── data_dictionary.txt      # Database schema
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

## 📝 License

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