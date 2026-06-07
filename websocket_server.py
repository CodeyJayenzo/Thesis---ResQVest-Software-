import asyncio
import websockets
import json
import time
import secrets
import string
from datetime import datetime, timedelta
import traceback
import database  # ✅ ADD THIS

# ANSI Color codes
class Colors:
    GREEN = '\033[92m'
    YELLOW = '\033[93m'
    RED = '\033[91m'
    BLUE = '\033[94m'
    CYAN = '\033[96m'
    MAGENTA = '\033[95m'
    WHITE = '\033[97m'
    BOLD = '\033[1m'
    RESET = '\033[0m'
    GRAY = '\033[90m'

# Store connected clients
connected_clients = set()
web_clients = set()

# ✅ Track geofence breach state per device (only send command on transition)
# device_id -> True (currently breached) / False (currently safe)
device_geofence_state = {}

# ✅ Track last heartbeat time for each device (signal loss detection)
device_last_seen = {}

def print_log(message, color=Colors.CYAN):
    """Print colored log message"""
    timestamp = datetime.now().strftime("%H:%M:%S")
    print(f"{color}[{timestamp}] {message}{Colors.RESET}")

def print_separator():
    """Print a clean separator line"""
    print("=" * 80)

async def handle_miniz_telemetry(websocket, data):
    """Handle Miniz-decompressed telemetry from receiver (LoRa or GSM fallback)"""
    try:
        device_id = data.get("device_id", "Unknown")
        telemetry = data.get("data", {})
        stats = data.get("stats", {})
        rssi = data.get("rssi", 0)
        snr = data.get("snr", 0.0)
        timestamp = data.get("timestamp", "")
        
        # ✅ Detect communication mode — GSM fallback or LoRa
        comm_mode = data.get("comm_mode", "LoRa")
        if telemetry.get("cm") == "G":
            comm_mode = "GSM"
        
        original_size = stats.get("original_size", 0)
        compressed_size = stats.get("compressed_size", 0)
        was_compressed = stats.get("was_compressed", False)
        compression_ratio = stats.get("compression_ratio", 0)
        
        # ✅ Log header — distinguish GSM fallback from normal LoRa
        if comm_mode == "GSM":
            print_log("╔" + "═"*78 + "╗", Colors.YELLOW)
            print_log("║" + " "*18 + "📱 GSM FALLBACK TELEMETRY RECEIVED" + " "*24 + "║", Colors.YELLOW)
            print_log("╠" + "═"*78 + "╣", Colors.YELLOW)
        else:
            print_log("╔" + "═"*78 + "╗", Colors.GREEN)
            print_log("║" + " "*20 + "🗜️  MINIZ TELEMETRY RECEIVED" + " "*28 + "║", Colors.GREEN)
            print_log("╠" + "═"*78 + "╣", Colors.GREEN)
        print_log(f"║  Device ID: {device_id:<63} ║", Colors.WHITE)
        print_log(f"║  RSSI: {rssi} dBm | SNR: {snr:.2f} dB" + " "*(78 - len(f"  RSSI: {rssi} dBm | SNR: {snr:.2f} dB") - 2) + "║", Colors.CYAN)
        print_log(f"║  Timestamp: {timestamp:<61} ║", Colors.GRAY)
        print_log("╠" + "═"*78 + "╣", Colors.BLUE)
        
        if was_compressed:
            print_log(f"║  📦 Original Size:    {original_size} bytes" + " "*(78 - len(f"  📦 Original Size:    {original_size} bytes") - 2) + "║", Colors.WHITE)
            print_log(f"║  🗜️  Compressed Size:  {compressed_size} bytes" + " "*(78 - len(f"  🗜️  Compressed Size:  {compressed_size} bytes") - 2) + "║", Colors.WHITE)
            print_log(f"║  📊 Compression Ratio: {compression_ratio:.1f}%" + " "*(78 - len(f"  📊 Compression Ratio: {compression_ratio:.1f}%") - 2) + "║", Colors.GREEN)
            print_log(f"║  💾 Bytes Saved:      {original_size - compressed_size} bytes" + " "*(78 - len(f"  💾 Bytes Saved:      {original_size - compressed_size} bytes") - 2) + "║", Colors.GREEN)
        else:
            print_log(f"║  ⚠️  Was NOT compressed (sent uncompressed)" + " "*(78 - len(f"  ⚠️  Was NOT compressed (sent uncompressed)") - 2) + "║", Colors.YELLOW)
            print_log(f"║  📦 Packet Size: {compressed_size} bytes" + " "*(78 - len(f"  📦 Packet Size: {compressed_size} bytes") - 2) + "║", Colors.WHITE)
        
        print_log("╠" + "═"*78 + "╣", Colors.BLUE)
        
        # Display telemetry data
        device = telemetry.get("d", "Unknown")
        emergency = telemetry.get("em", 0) == 1
        
        print_log(f"║  🛰️  Device: {device:<62} ║", Colors.CYAN)
        
        geofence_breach = telemetry.get("gb", 0) == 1
        
        if emergency:
            print_log(f"║  🚨 EMERGENCY MODE ACTIVE!" + " "*52 + "║", Colors.RED + Colors.BOLD)
        elif geofence_breach:
            print_log(f"║  ⚠️  GEOFENCE BREACH - Outside safe zone!" + " "*39 + "║", Colors.YELLOW + Colors.BOLD)
        else:
            print_log(f"║  ✓ Normal mode" + " "*63 + "║", Colors.GREEN)
        
        # GPS
        if "lt" in telemetry and "ln" in telemetry:
            lat = telemetry["lt"]
            lon = telemetry["ln"]
            fix = telemetry.get("fx", "Unknown")
            sat_count = telemetry.get("sc_count", 0)
            sat_snr = telemetry.get("sc_snr", 0)
            gps_str = f"  📍 GPS: {lat}, {lon} ({fix})"
            print_log(f"║{gps_str:<79}║", Colors.GREEN)
            if sat_count > 0:
                sat_str = f"  🛰️  Satellites: {sat_count} | Avg SNR: {sat_snr:.1f} dB"
                print_log(f"║{sat_str:<79}║", Colors.CYAN)
        else:
            fix = telemetry.get("fx", "No Fix")
            sat_count = telemetry.get("sc_count", 0)
            if sat_count > 0:
                print_log(f"║  📍 GPS: {fix} | Satellites: {sat_count}" + " "*(78 - len(f"  📍 GPS: {fix} | Satellites: {sat_count}") - 2) + "║", Colors.YELLOW)
            else:
                print_log(f"║  📍 GPS: {fix}" + " "*(78 - len(f"  📍 GPS: {fix}") - 2) + "║", Colors.YELLOW)
        
        # Battery
        if "bt" in telemetry:
            battery_v = telemetry["bt"]
            battery_p = telemetry.get("bp", 0)
            charging = telemetry.get("ch", 0) == 1
            charge_icon = "⚡" if charging else "🔋"
            battery_str = f"  {charge_icon} Battery: {battery_v}V ({battery_p}%)"
            
            # ⚡ Charging trend indicator (sol no longer sent — defaults to 0)
            
            print_log(f"║{battery_str:<79}║", Colors.BLUE)
        
        # GSM status (simplified — only signal strength sent from lifevest)
        if "ph" in telemetry:
            phone = telemetry["ph"]
            signal = telemetry.get("sg", -1)
            
            gsm_str = f"  📱 Phone: {phone} | Signal: {signal} CSQ"
            print_log(f"║{gsm_str:<79}║", Colors.MAGENTA)
        
        # Magnetometer (direction & orientation only)
        if "dr" in telemetry:
            direction = telemetry.get("dr", "?")
            orientation = telemetry.get("or", "?")
            mag_str = f"  🧭 Direction: {direction} | Orientation: {orientation}"
            print_log(f"║{mag_str:<79}║", Colors.CYAN)
        
        print_log("╚" + "═"*78 + "╝\n", Colors.GREEN)
        
        # ✅ **STORE IN DATABASE**
        telemetry_doc = {
            "device_type": "lifevest",  # Or extract from telemetry["d"]
            "gps": {},
            "battery": {},
            "gsm": {},
            "lora": {},
            "magnetometer": {},
            "sos_status": "Idle",
            "comm_mode": comm_mode,  # ✅ "LoRa" or "GSM"
            "timestamp": datetime.utcnow(),
            "rssi": rssi,
            "snr": snr,
            "compression_stats": stats
        }
        
        # Parse compact telemetry fields
        # Always populate GPS status/satellites — only add lat/lng when a fix exists
        telemetry_doc["gps"] = {
            "fix_status": telemetry.get("fx", "No Fix"),
            "satellite_count": int(telemetry.get("sc_count", 0)),
            "average_snr": 0
        }
        if "lt" in telemetry and "ln" in telemetry:
            telemetry_doc["gps"]["latitude"] = float(telemetry["lt"])
            telemetry_doc["gps"]["longitude"] = float(telemetry["ln"])
        
        if "bt" in telemetry:
            telemetry_doc["battery"] = {
                "voltage": float(telemetry["bt"]),
                "percent": int(telemetry.get("bp", 0)),
                "charging": telemetry.get("ch", 0) == 1,
                "solar_state": 0
            }
        
        if "ph" in telemetry:
            sg_val = telemetry.get("sg", -1)
            # Convert to int if possible
            try:
                sg_val = int(sg_val)
            except (ValueError, TypeError):
                sg_val = -1
            has_signal = sg_val > 0 and sg_val != 99
            telemetry_doc["gsm"] = {
                "number": telemetry["ph"],
                "signal_strength": sg_val,
                "sim_status": "OK" if has_signal else "UNKNOWN",
                "network_registration": 1 if has_signal else -1,
                "sim_ready": has_signal,
                "sms_capable": False,
                "smsc_number": ""
            }
        
        if "dr" in telemetry:
            telemetry_doc["magnetometer"] = {
                "heading": 0,
                "direction": telemetry.get("dr", "?"),
                "orientation": telemetry.get("or", "?")
            }
        
        # ✅ LoRa link quality (receiver RSSI + lifevest feedback)
        telemetry_doc["lora"] = {
            "last_rssi": rssi,                              # Receiver's RSSI when it got this packet
            "last_snr": snr,                                # Receiver's SNR
            "life_rssi": telemetry.get("lrssi", 0),         # Lifevest's RSSI from ACK
            "rssi_level": telemetry.get("rlvl", "Unknown"),  # RSSI classification
            "ack_failures": telemetry.get("ackf", 0)        # Consecutive ACK failures
        }
        
        # ✅ Derive SOS status from emergency flag ("so" field removed from payload)
        sos_status = "Emergency" if telemetry.get("em", 0) == 1 else "Idle"
        emergency_flag = telemetry.get("em", 0) == 1
        geofence_breach = telemetry.get("gb", 0) == 1
        
        # ✅ Server-side geofence state is AUTHORITATIVE
        # If the server already knows the device is breached (from geofence check),
        # keep it as breached even if LIFE hasn't received the LoRa command yet (gb=0).
        if device_geofence_state.get(device_id, False):
            geofence_breach = True
        
        if emergency_flag or sos_status in ["Emergency", "Active"]:
            telemetry_doc["sos_status"] = "Active"  # Force to "Active" for dashboard
        elif geofence_breach or sos_status == "Geofence":
            telemetry_doc["sos_status"] = "Geofence"  # Geofence breach status
        else:
            telemetry_doc["sos_status"] = "Idle"
        
        # ✅ Add geofence breach flag
        telemetry_doc["geofence_breach"] = geofence_breach
        
        # ✅ Save to database ONLY if device is registered OR in emergency mode
        device_registered = database.validate_device(device_id)
        device_org_id = device_registered.get("org_id") if device_registered else None
        
        # Tag telemetry with org_id for multi-tenant isolation
        if device_org_id:
            telemetry_doc["org_id"] = device_org_id
        
        if device_registered or telemetry_doc["sos_status"] == "Active":
            success = database.store_telemetry(device_id, telemetry_doc)
            
            if success:
                print_log(f"💾 Saved to database: {device_id}", Colors.GREEN)
                
                # ✅ Store location point for location history trail
                gps_data = telemetry_doc.get("gps", {})
                lat_val = gps_data.get("latitude", 0)
                lng_val = gps_data.get("longitude", 0)
                if lat_val and lng_val and lat_val != 0 and lng_val != 0:
                    try:
                        database.store_location_point(device_id, {
                            "latitude": lat_val,
                            "longitude": lng_val,
                            "speed": gps_data.get("speed", 0),
                            "satellites": gps_data.get("satellites", 0),
                            "sos_status": telemetry_doc.get("sos_status", "Idle"),
                            "battery_percent": telemetry_doc.get("battery", {}).get("percent", 0),
                            "source": "lifevest_telemetry"
                        }, org_id=device_org_id)
                        # Also save as last known location
                        database.save_last_known_location(device_id, {
                            "latitude": lat_val,
                            "longitude": lng_val,
                            "device_type": "lifevest",
                            "speed": gps_data.get("speed", 0),
                            "satellites": gps_data.get("satellites", 0),
                            "battery_percent": telemetry_doc.get("battery", {}).get("percent", 0),
                            "sos_status": telemetry_doc.get("sos_status", "Idle"),
                            "source": "lifevest_telemetry"
                        })
                    except Exception as loc_err:
                        print_log(f"⚠️ Location history save failed: {loc_err}", Colors.YELLOW)
                
                # Track device heartbeat for signal loss detection
                device_last_seen[device_id] = datetime.utcnow()
            else:
                print_log(f"❌ Database save failed: {device_id}", Colors.RED)
        else:
            # Log to unknown_devices so admins can see unregistered devices
            database.log_unknown_device(device_id, packet_data={
                "gps": telemetry_doc.get("gps", {}),
                "battery": telemetry_doc.get("battery", {}),
            })
            print_log(f"⚠️ Skipping storage - {device_id} not registered (not in SOS)", Colors.YELLOW)
        
        # ✅ SOS ALERT MANAGEMENT: Auto-create / auto-update / auto-resolve
        sos_col = database.get_collection("emergencies")
        gps_doc = telemetry_doc.get("gps", {})
        bat_doc = telemetry_doc.get("battery", {})
        gsm_doc = telemetry_doc.get("gsm", {})
        
        if emergency_flag:
            existing_alert = sos_col.find_one({"device_id": device_id, "resolved": False})
            
            if not existing_alert:
                # ✅ CHECK: Was an alert JUST resolved? (false alarm / resolve / victim saved)
                # If so, LIFE missed the reset command — resend it instead of creating a duplicate alert
                # Window: 30 seconds — LIFE typically resets on 1st or 2nd attempt
                recently_resolved = sos_col.find_one(
                    {"device_id": device_id, "resolved": True,
                     "resolved_at": {"$gte": datetime.utcnow() - timedelta(seconds=30)}},
                    sort=[("resolved_at", -1)]
                )
                
                if recently_resolved:
                    # ✅ RETRY: Alert was resolved but LIFE still in SOS — resend reset_sos
                    reset_msg = json.dumps({
                        "type": "command",
                        "target_id": device_id,
                        "target_key": telemetry.get("k", "key123"),
                        "command": "reset_sos"
                    })
                    sent_count = 0
                    for client in connected_clients:
                        if client not in web_clients:
                            try:
                                await client.send(reset_msg)
                                sent_count += 1
                            except:
                                pass
                    resolution_type = recently_resolved.get("resolution_type", "resolved")
                    if sent_count > 0:
                        print_log(f"📡 RETRY reset_sos → {device_id} (alert {resolution_type} but LIFE still em=1)", Colors.YELLOW)
                    else:
                        print_log(f"⚠️  No receivers — can't retry reset_sos for {device_id}", Colors.RED)
                    # SKIP creating a new alert — the old one is already resolved
                else:
                    # 🚨 NEW SOS: Create alert document with 6-digit access key
                    access_key = ''.join(secrets.choice(string.ascii_uppercase) for _ in range(6))
                    alert_doc = {
                        "device_id": device_id,
                        "org_id": device_org_id,
                        "latitude": gps_doc.get("latitude", 0),
                        "longitude": gps_doc.get("longitude", 0),
                        "gps_status": gps_doc.get("fix_status", "No Fix"),
                        "satellite_count": gps_doc.get("satellite_count", 0),
                        "battery": bat_doc.get("percent", 0),
                        "gsm_signal": gsm_doc.get("signal_strength", -1),
                        "phone": gsm_doc.get("number", ""),
                        "timestamp": datetime.utcnow(),
                        "resolved": False,
                        "triggered_by": "device",
                        "access_key": access_key,
                        "access_key_created": datetime.utcnow(),
                        "emergency_responding": False,
                        # ✅ Registration status — never blocks emergency
                        "is_registered": bool(device_registered),
                        "device_status": "REGISTERED" if device_registered else "UNREGISTERED",
                    }
                    result = sos_col.insert_one(alert_doc)
                    new_alert_id = str(result.inserted_id)
                    print_log(f"🚨 SOS ALERT CREATED: {new_alert_id} | {device_id} | Key: {access_key}", Colors.RED)
                    print("")
                    print(f"{Colors.RED}{'='*44}{Colors.RESET}")
                    print(f"{Colors.RED}{Colors.BOLD}  EMERGENCY ACTIVE:{Colors.RESET}")
                    print(f"{Colors.CYAN}{Colors.BOLD}  http://localhost:5000/emergency{Colors.RESET}")
                    print(f"{Colors.RED}{'='*44}{Colors.RESET}")
                    print("")

                    # ✅ LOG UNKNOWN DEVICE to separate collection — NEVER auto-register
                    # SAFETY: Emergency signals are NEVER rejected due to registration status
                    if not device_registered:
                        database.log_unknown_device(device_id, packet_data={
                            "gps": gps_doc, "battery": bat_doc, "gsm": gsm_doc,
                        }, emergency_active=True)
                        print_log(f"📋 UNKNOWN DEVICE logged (NOT registered): {device_id}", Colors.YELLOW)
                    
                    await broadcast_to_web_clients({
                        "type": "sos_created",
                        "device_id": device_id,
                        "alert_id": new_alert_id,
                        "access_key": access_key,
                        "latitude": gps_doc.get("latitude", 0),
                        "longitude": gps_doc.get("longitude", 0),
                        "battery": bat_doc.get("percent", 0),
                        "timestamp": datetime.utcnow().isoformat()
                    })
            else:
                # UPDATE existing alert with latest GPS / battery
                update_fields = {"battery": bat_doc.get("percent", existing_alert.get("battery", 0))}
                if gps_doc.get("latitude") and gps_doc.get("longitude"):
                    update_fields["latitude"] = gps_doc["latitude"]
                    update_fields["longitude"] = gps_doc["longitude"]
                    update_fields["satellite_count"] = gps_doc.get("satellite_count", 0)
                    update_fields["last_location_update"] = datetime.utcnow()
                sos_col.update_one({"_id": existing_alert["_id"]}, {"$set": update_fields})
        else:
            # em=0 → device deactivated SOS, auto-resolve any open alert
            existing_alert = sos_col.find_one({"device_id": device_id, "resolved": False})
            if existing_alert:
                sos_col.update_one(
                    {"_id": existing_alert["_id"]},
                    {"$set": {
                        "resolved": True,
                        "resolved_at": datetime.utcnow(),
                        "resolved_by": "device_deactivated",
                        "auto_resolved": True
                    }}
                )
                print_log(f"✅ SOS DEACTIVATED by device: {device_id}", Colors.GREEN)

                # ✅ Update system_logs record if it was unregistered
                if not device_registered:
                    database.get_collection("system_logs").update_one(
                        {"log_type": "unknown_device", "device_id": device_id},
                        {"$set": {
                            "emergency_active": False,
                            "last_resolved_at": datetime.utcnow(),
                        }}
                    )
                await broadcast_to_web_clients({
                    "type": "sos_deactivated",
                    "device_id": device_id,
                    "alert_id": str(existing_alert["_id"])
                })
        
        # ✅ CHECK GEOFENCE if GPS is valid — ONLY for registered devices
        # Deleted/unregistered devices must NOT trigger geofence breach commands
        if "lt" in telemetry and "ln" in telemetry and device_registered:
            try:
                lat = float(telemetry["lt"])
                lng = float(telemetry["ln"])
                
                # Skip geofence check for invalid GPS (0,0 or very small values)
                if lat == 0.0 and lng == 0.0:
                    print_log(f"[Geofence] Skipping — GPS is 0,0 (no fix)", Colors.GRAY)
                else:
                    # Check if inside any geofence
                    from app import check_point_in_geofences
                    inside, geofence_id, distance = check_point_in_geofences(lat, lng, org_id=device_org_id)
                    
                    print_log(f"[Geofence] Result for {device_id}: inside={inside}, gf_id={geofence_id}, dist={distance}", Colors.CYAN)
                    
                    # ✅ If no geofences exist (inside is None), clear any stale breach state
                    if inside is None:
                        was_breached = device_geofence_state.get(device_id, False)
                        if was_breached:
                            device_geofence_state[device_id] = False
                            print_log(f"✅ No geofences exist — clearing breach state for {device_id}", Colors.GREEN)
                            # Reset telemetry status
                            if not (telemetry.get("em", 0) == 1):
                                database.get_collection("telemetry").update_one(
                                    {"device_id": device_id},
                                    {"$set": {
                                        "data.geofence_breach": False,
                                        "data.sos_status": "Idle"
                                    }}
                                )
                            # Send geofence_clear to receiver
                            clear_msg = json.dumps({
                                "type": "command",
                                "target_id": device_id,
                                "target_key": telemetry.get("k", "key123"),
                                "command": "geofence_clear"
                            })
                            for client in connected_clients:
                                if client not in web_clients:
                                    try:
                                        await client.send(clear_msg)
                                    except:
                                        pass
                    
                    elif not inside:
                        # Device is OUTSIDE a geofence
                        was_already_breached = device_geofence_state.get(device_id, False)
                        
                        if not was_already_breached:
                            # ✅ TRANSITION: inside → outside (first detection)
                            device_geofence_state[device_id] = True
                            print_log(f"⚠️  Device {device_id} EXITED geofence!", Colors.YELLOW)
                            print_log(f"   Location: {lat}, {lng}", Colors.YELLOW)
                        
                        # ✅ ALWAYS update telemetry while outside
                        if not (telemetry.get("em", 0) == 1):  # Don't override Active SOS
                            database.get_collection("telemetry").update_one(
                                {"device_id": device_id},
                                {"$set": {
                                    "data.geofence_breach": True,
                                    "data.sos_status": "Geofence"
                                }}
                            )
                            if not was_already_breached:
                                print_log(f"📝 Updated telemetry: geofence_breach=True, sos_status=Geofence", Colors.YELLOW)
                        
                        # ✅ RESEND geofence_breach command on EVERY telemetry while outside
                        # LoRa is unreliable — the LIFE may miss the first packet
                        geofence_msg = json.dumps({
                            "type": "command",
                            "target_id": device_id,
                            "target_key": telemetry.get("k", "key123"),
                            "command": "geofence_breach",
                            "breach_location": {"lat": lat, "lng": lng}
                        })
                        sent_count = 0
                        for client in connected_clients:
                            if client not in web_clients:
                                try:
                                    await client.send(geofence_msg)
                                    sent_count += 1
                                except:
                                    pass
                        if sent_count > 0:
                            print_log(f"📡 Sent geofence_breach command to {sent_count} receiver(s) {'(FIRST)' if not was_already_breached else '(RETRY)'}", Colors.YELLOW)
                        else:
                            print_log(f"⚠️  No receivers connected — geofence_breach not sent", Colors.RED)
                    
                    else:
                        # Device is INSIDE a geofence
                        was_breached = device_geofence_state.get(device_id, False)
                        
                        if was_breached:
                            # ✅ TRANSITION: outside → inside (first detection)
                            device_geofence_state[device_id] = False
                            print_log(f"✅ Device {device_id} RE-ENTERED geofence {geofence_id}", Colors.GREEN)
                        
                        # ✅ ALWAYS update telemetry while inside
                        if not (telemetry.get("em", 0) == 1):
                            database.get_collection("telemetry").update_one(
                                {"device_id": device_id},
                                {"$set": {
                                    "data.geofence_breach": False,
                                    "data.sos_status": "Idle"
                                }}
                            )
                            if was_breached:
                                print_log(f"📝 Updated telemetry: geofence_breach=False, sos_status=Idle", Colors.GREEN)
                        
                        # ✅ RESEND geofence_clear while LIFE still reports gb=1
                        # The LIFE may have missed the first clear via LoRa
                        life_still_breached = telemetry.get("gb", 0) == 1 or telemetry.get("so", "") == "Geofence"
                        if was_breached or life_still_breached:
                            clear_msg = json.dumps({
                                "type": "command",
                                "target_id": device_id,
                                "target_key": telemetry.get("k", "key123"),
                                "command": "geofence_clear"
                            })
                            sent_count = 0
                            for client in connected_clients:
                                if client not in web_clients:
                                    try:
                                        await client.send(clear_msg)
                                        sent_count += 1
                                    except:
                                        pass
                            if sent_count > 0:
                                print_log(f"📡 Sent geofence_clear to {sent_count} receiver(s) {'(FIRST)' if was_breached else '(RETRY — LIFE still gb=1)'}", Colors.GREEN)
                            else:
                                print_log(f"⚠️  No receivers connected — geofence_clear not sent", Colors.RED)
                        
            except Exception as e:
                print_log(f"❌ Geofence check error: {e}", Colors.RED)
                import traceback
                traceback.print_exc()
        
        # Broadcast to web clients
        await broadcast_to_web_clients({
            "type": "miniz_telemetry",
            "device_id": device_id,
            "telemetry": telemetry,
            "stats": stats,
            "rssi": rssi,
            "snr": snr,
            "comm_mode": comm_mode,  # ✅ "LoRa" or "GSM" for frontend
            "timestamp": timestamp
        })
        
    except Exception as e:
        print_log(f"❌ Miniz telemetry error: {e}", Colors.RED)
        traceback.print_exc()

async def handle_receiver_status(websocket, data):
    """Handle receiver status updates"""
    try:
        device_info = data.get("device") or data.get("devicee") or {}
        device_id = device_info.get("id", "Unknown")
        device_type = device_info.get("type", "")
        
        if device_type == "receiver_status":
            print_log("╔" + "═"*78 + "╗", Colors.BLUE)
            print_log("║" + " "*25 + "RECEIVER STATUS UPDATE" + " "*32 + "║", Colors.BLUE)
            print_log("╠" + "═"*78 + "╣", Colors.BLUE)
            print_log(f"║  Device ID: {device_id:<64} ║", Colors.WHITE)
            
            # GPS Info
            gps_info = data.get("gps", {})
            gps_lat = gps_info.get("latitude")
            gps_lng = gps_info.get("longitude")
            gps_fix = gps_info.get("fix", "Unknown")
            
            if gps_lat and gps_lng:
                gps_str = f"  📍 GPS: {gps_lat}, {gps_lng}"
                print_log(f"║{gps_str:<79}║", Colors.GREEN)
            else:
                print_log(f"║  📍 GPS: {gps_fix}" + " "*(78 - len(f"  📍 GPS: {gps_fix}") - 2) + "║", Colors.YELLOW)
            
            # ✅ PART 1: Display satellite data
            sat_count = gps_info.get("satellite_count", 0)
            sat_snr = gps_info.get("signal_strength", 0)
            if sat_count > 0:
                sat_str = f"  🛰️  Satellites: {sat_count} (SNR: {sat_snr}dB)"
                print_log(f"║{sat_str:<79}║", Colors.CYAN)
            
            # GSM Info with SMS capability verification
            gsm_info = data.get("gsm", {})
            gsm_number = gsm_info.get("number", "N/A")
            gsm_signal = gsm_info.get("signal", "N/A")
            gsm_status = gsm_info.get("sim_status", "UNKNOWN")
            network_reg = gsm_info.get("network_registration", -1)
            sim_ready = gsm_info.get("sim_ready", False)
            sms_capable_flag = gsm_info.get("sms_capable", False)  # ✅ VERIFIED
            smsc_number = gsm_info.get("smsc_number", "")
            
            # Determine SMS capability with SMSC verification
            sms_capable = "✅ CAN SEND SMS"
            status_color = Colors.GREEN
            
            if gsm_status == "NO_SIM":
                sms_capable = "❌ NO SIM - Insert SIM card"
                status_color = Colors.RED
            elif gsm_status == "NO_LOAD":
                sms_capable = "💰 NO LOAD - SIM has zero or expired load/credit - LOAD NOW!"
                status_color = Colors.RED
            elif not sim_ready:
                sms_capable = "⚠️ SIM NOT READY - Initializing..."
                status_color = Colors.YELLOW
            elif not sms_capable_flag or len(smsc_number) == 0:
                sms_capable = "💰 INSUFFICIENT LOAD - Load has expired or zero balance - RELOAD SIM"
                status_color = Colors.RED
            elif gsm_status == "DENIED":
                sms_capable = "🚫 DENIED - Check SIM validity/expiry"
                status_color = Colors.RED
            elif gsm_status == "NOT_REGISTERED":
                sms_capable = "📵 NOT REGISTERED - Cannot send"
                status_color = Colors.RED
            elif gsm_status == "NO_SIGNAL":
                sms_capable = "📶 NO SIGNAL - Cannot send"
                status_color = Colors.YELLOW
            elif gsm_status == "OK":
                if network_reg == 1:
                    sms_capable = f"✅ READY (Home) - SMSC: {smsc_number}"
                elif network_reg == 5:
                    sms_capable = f"✅ READY (Roaming) - SMSC: {smsc_number}"
            
            print_log(f"║  📱 GSM: {gsm_number} | Signal: {gsm_signal}" + " "*(78 - len(f"  📱 GSM: {gsm_number} | Signal: {gsm_signal}") - 2) + "║", Colors.MAGENTA)
            print_log(f"║  📶 SIM Status: {sms_capable}" + " "*(78 - len(f"  📶 SIM Status: {sms_capable}") - 2) + "║", status_color)
            
            # LoRa Info
            lora_info = data.get("lora", {})
            packets_rx = lora_info.get("packets_received", 0)
            packets_fwd = lora_info.get("packets_forwarded", 0)
            
            print_log(f"║  📊 Packets: Rx={packets_rx} | Fwd={packets_fwd}" + " "*(78 - len(f"  📊 Packets: Rx={packets_rx} | Fwd={packets_fwd}") - 2) + "║", Colors.WHITE)
            
            # Compression stats
            comp_info = data.get("compression", {})
            if comp_info.get("count", 0) > 0:
                avg_time = comp_info.get("avg_time_ms", 0)
                print_log(f"║  🗜️  Avg decompress: {avg_time}ms" + " "*(78 - len(f"  🗜️  Avg decompress: {avg_time}ms") - 2) + "║", Colors.GREEN)
            
            print_log("╚" + "═"*78 + "╝\n", Colors.BLUE)
            
            # ✅ **STORE RECEIVER TELEMETRY**
            receiver_doc = {
                "device_type": "receiver",
                "gps": {},
                "gsm": {},
                "lora": {},
                "timestamp": datetime.utcnow()
            }
            
            # ✅ Tag with org_id so org-scoped queries include the receiver
            device_record = database.validate_device(device_id)
            if device_record and device_record.get("org_id"):
                receiver_doc["org_id"] = device_record["org_id"]
            
            # GPS
            gps_info = data.get("gps", {})
            if gps_info.get("latitude"):
                receiver_doc["gps"] = {
                    "latitude": gps_info["latitude"],
                    "longitude": gps_info["longitude"],
                    "fix_status": gps_info.get("fix", "No Fix"),
                    # ✅ PART 1: Add satellite data
                    "satellite_count": gps_info.get("satellite_count", 0),
                    "signal_strength": gps_info.get("signal_strength", 0),
                    "fix_quality": gps_info.get("fix_quality", 0),
                    "hdop": gps_info.get("hdop"),
                    "satellites_used": gps_info.get("satellites_used", 0)
                }
            else:
                receiver_doc["gps"] = {
                    "fix_status": gps_info.get("fix", "No Fix"),
                    "satellite_count": gps_info.get("satellite_count", 0),
                    "signal_strength": gps_info.get("signal_strength", 0)
                }
            
            # GSM
            gsm_info = data.get("gsm", {})
            # Use raw CSQ number ("csq" field) if available, fallback to "signal"
            raw_csq = gsm_info.get("csq", -1)
            signal_val = gsm_info.get("signal", "N/A")
            # If csq is a valid number, use it; otherwise try parsing "signal" string
            try:
                csq_num = int(raw_csq)
            except (ValueError, TypeError):
                csq_num = -1
            if csq_num < 0 or csq_num == 99:
                # Try to extract from signal string like "24" or "-65dBm"
                try:
                    csq_num = int(str(signal_val).replace('dBm', '').strip())
                except (ValueError, TypeError):
                    csq_num = -1
            receiver_doc["gsm"] = {
                "number": gsm_info.get("number", "N/A"),
                "signal_strength": csq_num,
                # ✅ ENHANCED: Add SIM status fields including SMS capability verification
                "sim_status": gsm_info.get("sim_status", "UNKNOWN"),
                "network_registration": gsm_info.get("network_registration", -1),
                "sim_ready": gsm_info.get("sim_ready", False),
                "sms_capable": gsm_info.get("sms_capable", False),  # ✅ VERIFIED
                "smsc_number": gsm_info.get("smsc_number", "")  # SMS Service Center
            }
            
            # LoRa stats
            lora_info = data.get("lora", {})
            receiver_doc["lora"] = {
                "packets_received": lora_info.get("packets_received", 0),
                "packets_forwarded": lora_info.get("packets_forwarded", 0),
                "packets_dropped": lora_info.get("packets_dropped", 0),
                "last_rssi": lora_info.get("rssi", 0),
                "last_snr": lora_info.get("snr", 0.0)
            }
            
            # ✅ Save to database
            success = database.store_telemetry(device_id, receiver_doc)
            
            # ✅ Track receiver heartbeat for signal loss detection
            device_last_seen[device_id] = datetime.utcnow()
            
            if success:
                print_log(f"💾 Saved receiver status: {device_id}", Colors.BLUE)
                
                # ✅ Also save receiver's last known location for persistence across refresh
                gps_data = receiver_doc.get("gps", {})
                rec_lat = gps_data.get("latitude")
                rec_lng = gps_data.get("longitude")
                if rec_lat and rec_lng:
                    try:
                        database.save_last_known_location(device_id, {
                            "latitude": rec_lat,
                            "longitude": rec_lng,
                            "device_type": "receiver",
                            "satellite_count": gps_data.get("satellite_count", 0),
                            "signal_strength": gps_data.get("signal_strength", 0),
                            "source": "receiver_status"
                        })
                    except Exception as loc_err:
                        print_log(f"⚠️ Receiver last-known save failed: {loc_err}", Colors.YELLOW)
            
            await broadcast_to_web_clients({
                "type": "receiver_status",
                "data": data
            })
        
    except Exception as e:
        print_log(f"❌ Receiver status error: {e}", Colors.RED)
        traceback.print_exc()

async def handle_device_verification(websocket, data):
    """Handle device registration verification from receiver.
    
    Server-side check: looks up device_id + device_key in the 'devices' collection.
    Only responds with success if the device is actually registered in the database.
    """
    try:
        device_id = data.get("device_id")
        device_key = data.get("device_key")
        
        print_log("╔" + "═"*78 + "╗", Colors.MAGENTA)
        print_log("║" + " "*20 + "🔐 DEVICE VERIFICATION REQUEST" + " "*27 + "║", Colors.MAGENTA)
        print_log("╠" + "═"*78 + "╣", Colors.MAGENTA)
        print_log(f"║  Device ID: {device_id:<63} ║", Colors.WHITE)
        
        # ✅ ACTUAL DATABASE CHECK — don't trust client-side verification_result
        device = database.validate_device(device_id)
        
        if device and device.get("device_key") == device_key:
            verification_result = "success"
            print_log(f"║  Result: {'FOUND IN DATABASE':<60} ║", Colors.GREEN)
            print_log("╚" + "═"*78 + "╝\n", Colors.MAGENTA)
            
            # Update verification log
            verification_collection = database.get_collection("system_logs")
            verification_collection.update_one(
                {"log_type": "device_verification", "device_id": device_id, "status": "pending"},
                {
                    "$set": {
                        "status": "verified",
                        "verified_at": datetime.utcnow()
                    }
                },
                upsert=True
            )
            print_log(f"✓ Device {device_id} verified — exists in database", Colors.GREEN)
            
            # ✅ Send registration_response back to device
            response = {
                "type": "registration_response",
                "success": True,
                "device_id": device_id,
                "timestamp": datetime.utcnow().isoformat()
            }
            await websocket.send(json.dumps(response))
            print_log(f"✓ Sent registration confirmation to {device_id}", Colors.GREEN)
        else:
            verification_result = "not_registered"
            reason = "Device not found" if not device else "Invalid device key"
            print_log(f"║  Result: {reason:<60} ║", Colors.RED)
            print_log("╚" + "═"*78 + "╝\n", Colors.MAGENTA)
            
            print_log(f"✗ Device {device_id} verification REJECTED — {reason}", Colors.RED)
            
            # ✅ Send failure response back to device
            response = {
                "type": "registration_response",
                "success": False,
                "error": reason,
                "device_id": device_id,
                "timestamp": datetime.utcnow().isoformat()
            }
            await websocket.send(json.dumps(response))
        
        # ✅ Broadcast result to web clients
        await broadcast_to_web_clients({
            "type": "device_verification_result",
            "device_id": device_id,
            "result": verification_result,
            "timestamp": datetime.utcnow().isoformat()
        })
        
    except Exception as e:
        print_log(f"❌ Device verification error: {e}", Colors.RED)
        traceback.print_exc()

async def handle_reg_check(websocket, data):
    """Handle registration check relay from receiver (lifevest asking if registered)"""
    try:
        device_id = data.get("device_id", "")
        device_key = data.get("device_key", "")
        
        print_log(f"🔐 [REG_CHECK] Checking registration for: {device_id}", Colors.CYAN)
        
        # Look up device in database
        status = database.get_device_registration_status(device_id, device_key)
        
        print_log(f"   → Status: {status}", Colors.GREEN if status == "registered" else Colors.YELLOW)
        
        # Send response back to receiver (which will relay via LoRa to lifevest)
        response = {
            "type": "reg_check_response",
            "device_id": device_id,
            "device_key": device_key,
            "status": status
        }
        await websocket.send(json.dumps(response))
        
    except Exception as e:
        print_log(f"❌ reg_check error: {e}", Colors.RED)
        traceback.print_exc()

async def handle_get_pending_commands(websocket, data):
    """Re-send any pending or recently-sent commands to receiver after reconnect.
    
    Solves the problem where commands are marked 'sent_to_receiver' but the
    receiver disconnected before processing them. On reconnect the receiver
    requests these, and the server re-sends anything still relevant.
    """
    try:
        receiver_id = data.get("receiver_id", "")
        print_log(f"📥 [PENDING] Receiver {receiver_id} requesting pending commands after reconnect", Colors.CYAN)

        commands_collection = database.get_collection("receiver_commands")

        # Find commands that are still 'pending' (regardless of age — registration/deregistration
        # commands must survive receiver being offline for hours/days), OR were 'sent_to_receiver'
        # within the last 120 seconds (they may have been lost during WS drop).
        cutoff = datetime.utcnow() - timedelta(seconds=120)
        query = {
            "$or": [
                {"status": "pending"},
                {"status": "sent_to_receiver", "forwarded_at": {"$gte": cutoff}},
                {"status": "sent_to_receiver", "forwarded_at": None},
            ]
        }
        missed_commands = list(commands_collection.find(query))
        
        resent_count = 0
        for cmd_doc in missed_commands:
            raw_command = cmd_doc.get("command", {})
            cmd_id = cmd_doc.get("_id")
            old_status = cmd_doc.get("status")
            
            command = raw_command
            if isinstance(command, str):
                try:
                    command = json.loads(command)
                except Exception:
                    command = {}

            # Determine if this is an SMS command or a device command
            is_sms = isinstance(command, dict) and command.get("to") and command.get("message")
            is_device_cmd = isinstance(command, dict) and command.get("type") == "command" and command.get("command")
            
            if not is_sms and not is_device_cmd:
                continue

            try:
                await websocket.send(json.dumps(command))
                resent_count += 1
                
                # Mark as sent_to_receiver (again) with fresh timestamp
                commands_collection.update_one(
                    {"_id": cmd_id},
                    {"$set": {"status": "sent_to_receiver", "forwarded_at": datetime.utcnow()}}
                )
                cmd_label = command.get("command", command.get("to", "?"))
                print_log(f"   ↩️  Re-sent ({old_status}): {cmd_label}", Colors.GREEN)
                
                # ✅ After successfully re-delivering DEVICE_DEREGISTERED, hard-delete the device doc
                if isinstance(command, dict) and command.get("command") == "DEVICE_DEREGISTERED":
                    target_id = command.get("target_id", "")
                    if target_id:
                        try:
                            database.hard_delete_device(target_id)
                            print_log(f"   🗑️  Hard-deleted device {target_id} after re-delivery", Colors.GREEN)
                        except Exception as hd_err:
                            print_log(f"   ⚠️  Failed to hard-delete {target_id}: {hd_err}", Colors.YELLOW)
            except Exception as e:
                print_log(f"   ❌ Failed to re-send command: {e}", Colors.RED)
        
        if resent_count > 0:
            print_log(f"✅ [PENDING] Re-sent {resent_count} command(s) to {receiver_id}", Colors.GREEN)
        else:
            print_log(f"✅ [PENDING] No missed commands for {receiver_id}", Colors.GRAY)
    
    except Exception as e:
        print_log(f"❌ get_pending_commands error: {e}", Colors.RED)
        traceback.print_exc()

async def handle_client(websocket, path):
    """Handle incoming WebSocket connections"""
    client_address = websocket.remote_address
    print_log(f"Client connected: {client_address[0]}:{client_address[1]}", Colors.GREEN)
    
    is_web_client = False
    last_status_log_time = {}
    
    try:
        connected_clients.add(websocket)
        
        async for message in websocket:
            try:
                data = json.loads(message)
                msg_type = data.get("type", "unknown")
                
                # Check if type is buried in device info
                if msg_type == "unknown":
                    device_info = data.get("device") or data.get("devicee")
                    if device_info and isinstance(device_info, dict):
                        msg_type = device_info.get("type", "unknown")
                
                # Rate limit logging
                if msg_type == "receiver_status":
                    current_time = time.time()
                    client_key = f"{client_address[0]}:{client_address[1]}"
                    
                    if client_key not in last_status_log_time or \
                       current_time - last_status_log_time[client_key] > 30:
                        last_status_log_time[client_key] = current_time
                        print_log(f"📡 Receiver status from {client_address[0]} (next log in 30s)", Colors.BLUE)
                elif msg_type == "register_web":
                    print_log(f"🌐 Web client registering: {client_address[0]}", Colors.CYAN)
                elif msg_type == "miniz_telemetry":
                    pass  # Will be logged in handler
                elif msg_type != "unknown":
                    print_log(f"Message from {client_address[0]}: {msg_type}", Colors.CYAN)
                
                # Handle messages
                if msg_type in ("miniz_telemetry", "sos_alert", "gsm_fallback_telemetry"):
                    await handle_miniz_telemetry(websocket, data)
                
                elif msg_type == "receiver_status":
                    await handle_receiver_status(websocket, data)
                
                elif msg_type == "device_verification":  # ✅ NEW
                    await handle_device_verification(websocket, data)
                
                elif msg_type == "reg_check":
                    await handle_reg_check(websocket, data)
                
                elif msg_type == "get_pending_commands":
                    await handle_get_pending_commands(websocket, data)
                
                elif msg_type == "register_web":
                    web_clients.add(websocket)
                    is_web_client = True
                    await websocket.send(json.dumps({"registered": True}))
                    print_log(f"✓ Web client registered: {client_address[0]}", Colors.GREEN)
                
                elif msg_type == "command":
                    target_id = data.get("target_id")
                    command = data.get("command")
                    print_log(f"→ Forwarding: {command} to {target_id}", Colors.MAGENTA)
                    
                    # Forward to receivers
                    for client in connected_clients:
                        if client != websocket and client not in web_clients:
                            try:
                                await client.send(message)
                            except:
                                pass
                
                elif msg_type == "sms_sent":
                    # REC confirmed SMS was sent via GSM
                    sms_to = data.get("to", "?")
                    sms_status = data.get("status", "unknown")
                    print_log("╔" + "═"*60 + "╗", Colors.GREEN)
                    print_log(f"║  [STEP 5/5] PASSED  SMS DELIVERED BY REC GSM", Colors.GREEN)
                    print_log(f"║  To: {sms_to}", Colors.GREEN)
                    print_log(f"║  Status: {sms_status}", Colors.GREEN)
                    print_log(f"║  ALL 5 STEPS COMPLETE — SMS SENT SUCCESSFULLY", Colors.GREEN)
                    print_log("╚" + "═"*60 + "╝", Colors.GREEN)
                    
                    # Update receiver_commands status
                    try:
                        cmds = database.get_collection("receiver_commands")
                        cmds.update_many(
                            {"status": "sent_to_receiver", "command.to": sms_to},
                            {"$set": {"status": "delivered", "delivered_at": datetime.utcnow()}}
                        )
                    except:
                        pass
                
                elif msg_type == "sms_failed":
                    sms_to = data.get("to", "?")
                    reason = data.get("reason", "unknown")
                    print_log("╔" + "═"*60 + "╗", Colors.RED)
                    print_log(f"║  [STEP 5/5] FAILED  SMS DELIVERY FAILED", Colors.RED)
                    print_log(f"║  To: {sms_to}", Colors.RED)
                    print_log(f"║  Reason: {reason}", Colors.RED)
                    print_log("╚" + "═"*60 + "╝", Colors.RED)
            
            except json.JSONDecodeError:
                print_log(f"❌ Invalid JSON from {client_address[0]}", Colors.RED)
            except Exception as e:
                print_log(f"❌ Error processing message: {e}", Colors.RED)
                traceback.print_exc()
    
    except websockets.ConnectionClosed:
        print_log(f"Client disconnected: {client_address[0]}:{client_address[1]}", Colors.YELLOW)
    
    finally:
        connected_clients.discard(websocket)
        if is_web_client:
            web_clients.discard(websocket)

async def broadcast_to_web_clients(message):
    """Broadcast message to all web dashboard clients"""
    if not web_clients:
        return
    
    json_message = json.dumps(message)
    
    disconnected = set()
    for client in web_clients:
        try:
            await client.send(json_message)
        except:
            disconnected.add(client)
    
    for client in disconnected:
        web_clients.discard(client)

async def monitor_signal_loss():
    """Background task: detect devices that stopped sending telemetry (signal loss)
    If a device hasn't sent data in SIGNAL_LOSS_THRESHOLD seconds, log alarm event."""
    SIGNAL_LOSS_THRESHOLD = 60   # ⚡ 60s without telemetry = signal lost (tolerates SOS/SMS blocking)
    CHECK_INTERVAL = 10           # ⚡ Check every 10 seconds (was 30s)
    alerted_devices = set()       # Track devices we already alerted for

    while True:
        try:
            await asyncio.sleep(CHECK_INTERVAL)
            now = datetime.utcnow()

            for device_id, last_seen in list(device_last_seen.items()):
                elapsed = (now - last_seen).total_seconds()

                if elapsed > SIGNAL_LOSS_THRESHOLD and device_id not in alerted_devices:
                    # Device lost signal
                    alerted_devices.add(device_id)
                    print_log(f"⚠️ SIGNAL LOST: {device_id} (no data for {int(elapsed)}s)", Colors.RED)

                    try:
                        database.log_alarm_event({
                            "device_id": device_id,
                            "event_type": "SIGNAL_LOST",
                            "status": "triggered",
                            "notes": f"No telemetry received for {int(elapsed)} seconds"
                        })
                    except Exception as e:
                        print_log(f"⚠️ Signal loss alarm log failed: {e}", Colors.YELLOW)

                elif elapsed <= SIGNAL_LOSS_THRESHOLD and device_id in alerted_devices:
                    # Device came back online
                    alerted_devices.discard(device_id)
                    print_log(f"✅ SIGNAL RESTORED: {device_id}", Colors.GREEN)

                    try:
                        database.log_alarm_event({
                            "device_id": device_id,
                            "event_type": "SIGNAL_LOST",
                            "status": "resolved",
                            "notes": "Device signal restored"
                        })
                    except Exception as e:
                        print_log(f"⚠️ Signal restore log failed: {e}", Colors.YELLOW)

        except Exception as e:
            print_log(f"⚠️ Signal loss monitor error: {e}", Colors.YELLOW)
            await asyncio.sleep(5)


async def check_and_forward_sms_commands():
    """Poll database for pending SMS commands and forward to receiver"""
    last_check_log = 0
    while True:
        try:
            # Check for pending commands every 0.5 seconds
            await asyncio.sleep(0.5)
            
            # Debug: Show periodic status
            current_time = time.time()
            if current_time - last_check_log > 30:
                print_log(f"📡 SMS Polling: {len(connected_clients)} clients connected", Colors.GRAY)
                last_check_log = current_time
            
            commands_collection = database.get_collection("receiver_commands")
            
            # Debug: Check all commands in database
            all_commands = list(commands_collection.find())
            if current_time - last_check_log > 30:
                print_log(f"📊 Database check: {len(all_commands)} total commands", Colors.GRAY)
                for cmd in all_commands:
                    print_log(f"   - Status: {cmd.get('status')}, Receiver: {cmd.get('receiver_id')}", Colors.GRAY)
            
            pending_commands = commands_collection.find({"status": "pending"})
            
            pending_count = 0
            forwarded_count = 0
            expired_count = 0
            for cmd_doc in pending_commands:
                pending_count += 1
                # receiver_id may be absent on non-SMS docs (e.g. geofence/vibration use target_id)
                receiver_id = str(cmd_doc.get("receiver_id") or cmd_doc.get("target_id") or "N/A")
                raw_command = cmd_doc.get("command", {})
                cmd_id = cmd_doc.get("_id")

                # Parse command if stored as a JSON string
                command = raw_command
                if isinstance(command, str):
                    try:
                        command = json.loads(command)
                    except Exception:
                        command = {}

                created_at = cmd_doc.get("created_at")

                # Determine if this is an SMS command or a device command (false_alarm, reset_sos, etc.)
                is_sms = isinstance(command, dict) and command.get("to") and command.get("message")
                is_device_cmd = isinstance(command, dict) and command.get("type") == "command" and command.get("command")
                
                if not is_sms and not is_device_cmd:
                    # Unknown command type — expire stale ones
                    if not created_at:
                        commands_collection.update_one(
                            {"_id": cmd_id},
                            {"$set": {"status": "expired", "expired_at": datetime.utcnow()}}
                        )
                        expired_count += 1
                    elif (datetime.utcnow() - created_at).total_seconds() > 120:
                        commands_collection.update_one(
                            {"_id": cmd_id},
                            {"$set": {"status": "expired", "expired_at": datetime.utcnow()}}
                        )
                        expired_count += 1
                    continue  # Skip unknown commands
                
                # ✅ Handle device commands (false_alarm, reset_sos, etc.) — forward via WebSocket to REC
                if is_device_cmd:
                    cmd_name = command.get("command", "?")
                    target_id = command.get("target_id", "?")
                    print_log(f"📡 DEVICE COMMAND: {cmd_name} → {target_id}", Colors.YELLOW)
                    
                    sent_count = 0
                    for client in connected_clients:
                        if client not in web_clients:
                            try:
                                await client.send(json.dumps(command))
                                sent_count += 1
                            except:
                                pass
                    
                    if sent_count > 0:
                        commands_collection.update_one(
                            {"_id": cmd_id},
                            {"$set": {"status": "sent_to_receiver", "forwarded_at": datetime.utcnow()}}
                        )
                        forwarded_count += 1
                        print_log(f"✅ {cmd_name} sent to {sent_count} receiver(s)", Colors.GREEN)
                        
                        # ✅ After successfully delivering DEVICE_DEREGISTERED, hard-delete the device doc
                        # (it was soft-deleted by app.py and kept alive until this delivery)
                        if cmd_name == "DEVICE_DEREGISTERED":
                            try:
                                database.hard_delete_device(target_id)
                                print_log(f"🗑️  Hard-deleted device {target_id} after confirmed delivery", Colors.GREEN)
                            except Exception as hd_err:
                                print_log(f"⚠️  Failed to hard-delete {target_id}: {hd_err}", Colors.YELLOW)
                    else:
                        print_log(f"⚠️  No receivers connected — {cmd_name} remains pending", Colors.YELLOW)
                    continue
                
                # Skip/expire SMS commands older than 2 minutes (stale)
                if not created_at:
                    # No timestamp = definitely stale; expire immediately
                    commands_collection.update_one(
                        {"_id": cmd_id},
                        {"$set": {"status": "expired", "expired_at": datetime.utcnow()}}
                    )
                    expired_count += 1
                    continue
                
                age_seconds = (datetime.utcnow() - created_at).total_seconds()
                if age_seconds > 120:
                    print_log(f"⏭️  Expiring stale SMS command (age: {age_seconds:.0f}s)", Colors.YELLOW)
                    commands_collection.update_one(
                        {"_id": cmd_id},
                        {"$set": {"status": "expired", "expired_at": datetime.utcnow()}}
                    )
                    expired_count += 1
                    continue
                
                # Get message details
                sms_message = command.get('message', '')
                message_length = len(sms_message)
                phone_number = command.get('to', 'N/A')
                
                print_log("╔" + "═"*78 + "╗", Colors.MAGENTA)
                print_log("║" + " "*15 + "SMS PIPELINE — STEP 3/5 REACHED" + " "*31 + "║", Colors.MAGENTA)
                print_log("╠" + "═"*78 + "╣", Colors.MAGENTA)
                print_log(f"║  [STEP 3/5] PASSED  websocket_server found pending SMS in DB", Colors.GREEN)
                print_log(f"║  Receiver: {receiver_id:<64} ║", Colors.WHITE)
                print_log(f"║  To: {phone_number:<70} ║", Colors.CYAN)
                print_log(f"║  Message Length: {message_length} characters" + " "*(78 - len(f"  Message Length: {message_length} characters") - 2) + "║", Colors.YELLOW)
                print_log("╠" + "═"*78 + "╣", Colors.MAGENTA)
                print_log("║  Message Content:" + " "*59 + "║", Colors.CYAN)
                
                # Display message line by line
                for line in sms_message.split('\n'):
                    display_line = line[:74]  # Truncate if too long
                    print_log(f"║    {display_line:<74} ║", Colors.WHITE)
                
                print_log("╠" + "═"*78 + "╣", Colors.MAGENTA)
                
                # Find receiver WebSocket client
                receiver_found = False
                print_log(f"║  Searching {len(connected_clients)} connected clients...", Colors.CYAN)
                
                for client in connected_clients:
                    # Skip web clients
                    if client in web_clients:
                        continue
                    
                    # Send to all non-web clients (receivers)
                    try:
                        message_json = json.dumps(command)
                        await client.send(message_json)
                        print_log(f"║  [STEP 4/5] PASSED  Forwarded SMS to REC via WebSocket", Colors.GREEN)
                        receiver_found = True
                    except Exception as e:
                        print_log(f"║  [STEP 4/5] FAILED  WebSocket send error: {e}", Colors.RED)
                
                if receiver_found:
                    # Mark command as sent
                    commands_collection.update_one(
                        {"_id": cmd_id},
                        {"$set": {
                            "status": "sent_to_receiver",
                            "forwarded_at": datetime.utcnow()
                        }}
                    )
                    forwarded_count += 1
                    print_log("║  DB status updated: sent_to_receiver", Colors.GREEN)
                    print_log(f"║  [STEP 5/5] WAITING  REC GSM sends via AT commands ...", Colors.YELLOW)
                    print_log(f"║  Check PlatformIO Serial Monitor for Step 5", Colors.GRAY)
                else:
                    print_log("║  [STEP 4/5] BLOCKED  No REC connected via WebSocket!", Colors.RED)
                    print_log(f"║  Total clients: {len(connected_clients)}, Web clients: {len(web_clients)}, Non-web: {len(connected_clients) - len(web_clients)}", Colors.YELLOW)
                    print_log(f"║  SMS stays 'pending' — will retry on next poll", Colors.YELLOW)
                
                print_log("╚" + "═"*78 + "╝\n", Colors.MAGENTA)
            
            # Only log when something actually happened
            if forwarded_count > 0:
                print_log(f"📤 SMS forwarded to receiver: {forwarded_count} command(s)", Colors.GREEN)
            if expired_count > 0:
                print_log(f"🗑️  Expired {expired_count} stale command(s)", Colors.YELLOW)
                
        except Exception as e:
            print_log(f"❌ SMS command polling error: {e}", Colors.RED)
            traceback.print_exc()

async def start_server(host="0.0.0.0", port=8765):
    """Start WebSocket server"""
    print_log("╔" + "═"*78 + "╗", Colors.GREEN)
    print_log("║" + " "*20 + "WebSocket Server Miniz v1.0" + " "*31 + "║", Colors.GREEN)
    print_log("╠" + "═"*78 + "╣", Colors.GREEN)
    print_log(f"║  Host: {host:<68} ║", Colors.WHITE)
    print_log(f"║  Port: {port:<68} ║", Colors.WHITE)
    print_log(f"║  Compression: Miniz 3.1.0{' '*52} ║", Colors.CYAN)
    print_log(f"║  SMS Command Polling: ENABLED{' '*43} ║", Colors.CYAN)
    print_log("╚" + "═"*78 + "╝", Colors.GREEN)
    print()
    
    # Start SMS command polling in background
    asyncio.create_task(check_and_forward_sms_commands())
    print_log("📱 SMS command polling started (checks every 2 seconds)", Colors.CYAN)
    
    # Start signal loss monitoring in background
    asyncio.create_task(monitor_signal_loss())
    print_log("📡 Signal loss monitor started (checks every 30 seconds)", Colors.CYAN)
    print()
    
    async with websockets.serve(
        handle_client, host, port,
        max_size=10*1024*1024,
        ping_interval=10,   # ⚡ send WS ping every 10s (default 20)
        ping_timeout=20,    # ⚡ drop dead connections after 20s
        compression=None,   # ⚡ data is already miniz-compressed; skip double-compression
    ):
        print_log(f"🚀 Server running on ws://{host}:{port}", Colors.GREEN)
        print_log(f"📡 Waiting for connections...\n", Colors.CYAN)
        await asyncio.Future()

if __name__ == "__main__":
    try:
        asyncio.run(start_server())
    except KeyboardInterrupt:
        print_log("\n🛑 Server stopped by user", Colors.YELLOW)
    except Exception as e:
        print_log(f"❌ Server error: {e}", Colors.RED)
        traceback.print_exc()