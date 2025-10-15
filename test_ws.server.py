"""
WebSocket test server.
Stores latest telemetry per device_key.
Sends registration confirmation to clients.
Pretty-prints telemetry data with proper formatting.

✅ NEW BEHAVIOR:
- Receiver data is shown only if receiver key is registered
- Life vest data (inside receiver's LoRa received_data) is shown ONLY if life vest key is also registered
- Must register both keys separately to see both data sets

Usage:
  pip install websockets
  python test_ws.server.py
Console commands:
  register <KEY>    -> register a device key
  list              -> list stored device keys
  all               -> show all stored telemetry
  quit / exit       -> stop
"""

import asyncio
import json
import websockets
import sys
import time
import socket
from datetime import datetime

HOST = "0.0.0.0"
PORT = 8765
PATH = "/ws"

clients = set()
latest = {}  # device_key -> telemetry object (dict)
registered_keys = set()  # device_keys that are registered/authorized
lock = asyncio.Lock()

# ✅ ANSI Color codes for terminal
class Colors:
    GREEN = '\033[92m'
    YELLOW = '\033[93m'
    RED = '\033[91m'
    BLUE = '\033[94m'
    CYAN = '\033[96m'
    MAGENTA = '\033[95m'
    BOLD = '\033[1m'
    RESET = '\033[0m'
    GRAY = '\033[90m'

def format_timestamp():
    """Get current timestamp formatted"""
    return datetime.now().strftime("%H:%M:%S")

def print_separator():
    """Print a clean separator line"""
    print("─" * 70)

def print_header(title, color=Colors.CYAN):
    """Print a formatted header box"""
    print(f"\n{color}╔{'═' * (len(title) + 2)}╗")
    print(f"║ {title} ║")
    print(f"╚{'═' * (len(title) + 2)}╝{Colors.RESET}")

def format_status_icon(value, check_for_ok=True):
    """Return colored status icon"""
    if value is None or value == "null" or value == "":
        return f"{Colors.GRAY}—{Colors.RESET}"
    
    if check_for_ok:
        if isinstance(value, bool):
            return f"{Colors.GREEN}✓{Colors.RESET}" if value else f"{Colors.RED}✗{Colors.RESET}"
        
        value_lower = str(value).lower()
        if "ok" in value_lower or "connected" in value_lower or "fix" in value_lower:
            return f"{Colors.GREEN}✓{Colors.RESET}"
        elif "fail" in value_lower or "error" in value_lower or "no" in value_lower:
            return f"{Colors.RED}✗{Colors.RESET}"
        elif "warn" in value_lower or "stale" in value_lower:
            return f"{Colors.YELLOW}⚠{Colors.RESET}"
    
    return str(value)

def format_value(value, unit="", null_placeholder="—"):
    """Format a value with null handling"""
    if value is None or value == "null" or value == "":
        return f"{Colors.GRAY}{null_placeholder}{Colors.RESET}"
    return f"{value}{unit}"

def print_gps_data(gps_data, indent="  "):
    """Print GPS data in formatted way"""
    print(f"{indent}{Colors.BOLD}GPS:{Colors.RESET}")
    
    lat = gps_data.get("latitude")
    lng = gps_data.get("longitude")
    fix = gps_data.get("fix_status", "Unknown")
    signal = gps_data.get("signal_strength", "Unknown")
    
    if lat and lng and lat != "null" and lng != "null":
        print(f"{indent}  Latitude:  {Colors.GREEN}{lat}{Colors.RESET}")
        print(f"{indent}  Longitude: {Colors.GREEN}{lng}{Colors.RESET}")
    else:
        print(f"{indent}  Position: {Colors.GRAY}Waiting for fix...{Colors.RESET}")
    
    fix_icon = format_status_icon(fix, check_for_ok=True)
    print(f"{indent}  Fix Status: {fix_icon} {fix}")
    print(f"{indent}  Signal: {format_value(signal)}")

def print_gsm_data(gsm_data, indent="  "):
    """Print GSM data in formatted way"""
    print(f"{indent}{Colors.BOLD}GSM:{Colors.RESET}")
    
    number = gsm_data.get("number", "N/A")
    signal = gsm_data.get("signal_strength", "N/A")
    
    if number and number != "N/A" and number != "null":
        print(f"{indent}  Number: {Colors.CYAN}{number}{Colors.RESET}")
    else:
        print(f"{indent}  Number: {Colors.GRAY}Unavailable{Colors.RESET}")
    
    print(f"{indent}  Signal Strength: {format_value(signal)}")

def print_lora_data(lora_data, indent="  "):
    """Print LoRa data in formatted way"""
    print(f"{indent}{Colors.BOLD}LoRa:{Colors.RESET}")
    
    status = lora_data.get("status", "Unknown")
    last_from = lora_data.get("last_received_from", "None")
    
    status_icon = format_status_icon(status, check_for_ok=True)
    print(f"{indent}  Status: {status_icon} {status}")
    print(f"{indent}  Last From: {format_value(last_from, null_placeholder='None')}")

def print_wifi_data(wifi_data, indent="  "):
    """Print WiFi data in formatted way"""
    print(f"{indent}{Colors.BOLD}WiFi:{Colors.RESET}")
    
    connected = wifi_data.get("connected", False)
    ssid = wifi_data.get("ssid", "N/A")
    rssi = wifi_data.get("rssi", 0)
    ip = wifi_data.get("ip", "N/A")
    
    conn_icon = format_status_icon(connected, check_for_ok=False)
    print(f"{indent}  Connected: {conn_icon}")
    
    if connected:
        print(f"{indent}  SSID: {Colors.CYAN}{ssid}{Colors.RESET}")
        print(f"{indent}  IP: {Colors.CYAN}{ip}{Colors.RESET}")
        print(f"{indent}  RSSI: {rssi} dBm")
    else:
        print(f"{indent}  Status: {Colors.RED}Disconnected{Colors.RESET}")

def print_status_data(status_data, indent="  "):
    """Print status data in formatted way"""
    print(f"{indent}{Colors.BOLD}Status:{Colors.RESET}")
    
    wifi_conn = status_data.get("wifi_connected", False)
    server_conn = status_data.get("server_connected", False)
    last_update = status_data.get("last_update", "N/A")
    uptime = status_data.get("uptime_seconds", 0)
    
    wifi_icon = format_status_icon(wifi_conn, check_for_ok=False)
    server_icon = format_status_icon(server_conn, check_for_ok=False)
    
    print(f"{indent}  WiFi: {wifi_icon}")
    print(f"{indent}  Server: {server_icon}")
    print(f"{indent}  Last Update: {format_value(last_update)}")
    print(f"{indent}  Uptime: {uptime}s")

def print_lifevest_data(lv_data, indent="  "):
    """Print Life Vest telemetry data"""
    
    # Device info
    if "device" in lv_data:
        device = lv_data["device"]
        device_id = device.get("id", "Unknown")
        print(f"{indent}{Colors.BOLD}Device ID:{Colors.RESET} {Colors.MAGENTA}{device_id}{Colors.RESET}")
    
    # GPS
    if "gps" in lv_data:
        gps = lv_data["gps"]
        lat = gps.get("latitude")
        lng = gps.get("longitude")
        fix = gps.get("fix_status", "Unknown")
        
        print(f"{indent}{Colors.BOLD}GPS:{Colors.RESET}")
        if lat and lng and lat != "null":
            print(f"{indent}  Position: {Colors.GREEN}{lat}, {lng}{Colors.RESET}")
        else:
            print(f"{indent}  Position: {Colors.GRAY}No fix{Colors.RESET}")
        
        fix_icon = format_status_icon(fix, check_for_ok=True)
        print(f"{indent}  Fix: {fix_icon} {fix}")
    
    # ✅ FIXED: Battery display - check both "percent" and "percentage"
    if "battery" in lv_data:
        battery = lv_data["battery"]
        
        # Try both field names for compatibility
        percent = battery.get("percent", battery.get("percentage", 0))
        voltage = battery.get("voltage", 0)
        charging = battery.get("charging", False)
        
        # Handle voltage if it's a string with "V" suffix
        if isinstance(voltage, str):
            voltage = voltage.replace("V", "").strip()
            try:
                voltage = float(voltage)
            except:
                voltage = 0
        
        bat_color = Colors.GREEN if percent > 50 else (Colors.YELLOW if percent > 20 else Colors.RED)
        charge_icon = "⚡" if charging else ""
        
        print(f"{indent}{Colors.BOLD}Battery:{Colors.RESET} {bat_color}{percent}%{Colors.RESET} ({voltage}V) {charge_icon}")
    
    # Magnetometer
    if "magnetometer" in lv_data:
        mag = lv_data["magnetometer"]
        direction = mag.get("direction", "Unknown")
        heading = mag.get("heading", 0)
        orientation = mag.get("orientation", "Unknown")
        
        print(f"{indent}{Colors.BOLD}Magnetometer:{Colors.RESET} {Colors.CYAN}{direction}{Colors.RESET} (Heading {heading}°, {orientation})")
    
    # SOS Status
    if "sos_status" in lv_data:
        sos = lv_data.get("sos_status", "Idle")
        sos_color = Colors.RED if sos != "Idle" else Colors.GREEN
        print(f"{indent}{Colors.BOLD}SOS:{Colors.RESET} {sos_color}{sos}{Colors.RESET}")
    
    # GSM
    if "gsm" in lv_data:
        gsm = lv_data["gsm"]
        number = gsm.get("number", "N/A")
        signal = gsm.get("signal_strength", "N/A")
        
        print(f"{indent}{Colors.BOLD}GSM:{Colors.RESET}")
        if number and number != "N/A":
            print(f"{indent}  Number: {Colors.CYAN}{number}{Colors.RESET}")
        print(f"{indent}  Signal: {format_value(signal)}")
    
    # Timestamp
    if "timestamp" in lv_data:
        ts = lv_data.get("timestamp", "N/A")
        print(f"{indent}{Colors.BOLD}Timestamp:{Colors.RESET} {format_value(ts)}")

def print_formatted_telemetry(data):
    """Main function to print beautifully formatted telemetry"""
    
    # Header with timestamp
    print("\n")
    print_separator()
    print(f"{Colors.BOLD}[DATA UPDATE] {format_timestamp()}{Colors.RESET}")
    print_separator()
    
    # Extract device key
    device_key = None
    if "device" in data and isinstance(data["device"], dict):
        device_key = data["device"].get("key")
    elif "device_key" in data:
        device_key = data["device_key"]
    
    # ✅ RECEIVER SECTION (only show if receiver key is registered)
    if device_key and "rec" in device_key.lower():
        device_id = data.get("device", {}).get("id", "Unknown")
        print_header(f"RECEIVER ({device_id})", Colors.CYAN)
        
        # GPS
        if "gps" in data:
            print_gps_data(data["gps"])
        
        # GSM
        if "gsm" in data:
            print_gsm_data(data["gsm"])
        
        # LoRa
        if "lora" in data:
            print_lora_data(data["lora"])
        
        # Status
        if "status" in data:
            print_status_data(data["status"])
        
        # ✅ Check for Life Vest data in LoRa received_data
        if "lora" in data and "received_data" in data["lora"]:
            received = data["lora"]["received_data"]
            
            # Check if it's valid life vest data
            if isinstance(received, dict) and received:
                device_in_received = received.get("device", {})
                lv_id = device_in_received.get("id", "")
                lv_key = device_in_received.get("key", "")
                
                # ✅ KEY LOGIC: Only show life vest data if its key is ALSO registered
                if lv_id and lv_id != "null" and lv_id != "":
                    if lv_key and lv_key in registered_keys:
                        # Life vest is registered - show its data
                        print("\n")
                        print_header(f"LIFE VEST ({lv_id})", Colors.MAGENTA)
                        print_lifevest_data(received)
                    else:
                        # Life vest data exists but not registered
                        print(f"\n{Colors.YELLOW}[INFO] Life vest '{lv_id}' detected but not registered.{Colors.RESET}")
                        print(f"{Colors.GRAY}       Register '{lv_key}' to view its telemetry.{Colors.RESET}")
                        print(f"{Colors.GRAY}       Type: register {lv_key}{Colors.RESET}")
                else:
                    print(f"\n{Colors.GRAY}[INFO] No life vest data yet — waiting for device...{Colors.RESET}")
            else:
                print(f"\n{Colors.GRAY}[INFO] No life vest data yet — waiting for device...{Colors.RESET}")
        else:
            print(f"\n{Colors.GRAY}[INFO] No life vest data yet — waiting for device...{Colors.RESET}")
    
    # ✅ LIFE VEST SECTION (standalone - only if life vest key is registered)
    elif device_key and "key" in device_key.lower():
        device_id = data.get("device", {}).get("id", "Unknown")
        print_header(f"LIFE VEST ({device_id})", Colors.MAGENTA)
        print_lifevest_data(data)
    
    print("\n")

# ✅ Function to check if port is available
def is_port_available(port):
    """Check if a port is available"""
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        sock.bind(('0.0.0.0', port))
        sock.close()
        return True
    except OSError:
        return False

# ✅ Function to find available port
def find_available_port(start_port=8765, max_attempts=10):
    """Find an available port starting from start_port"""
    for port in range(start_port, start_port + max_attempts):
        if is_port_available(port):
            return port
    return None

# ✅ Function to kill process using port (Windows)
def kill_process_on_port(port):
    """Kill process using the specified port on Windows"""
    try:
        import os
        import subprocess
        
        # Find PID using the port
        result = subprocess.run(
            f'netstat -ano | findstr :{port}',
            shell=True,
            capture_output=True,
            text=True
        )
        
        if result.stdout:
            lines = result.stdout.strip().split('\n')
            for line in lines:
                if 'LISTENING' in line:
                    parts = line.split()
                    pid = parts[-1]
                    
                    print(f"\n  Found process PID {pid} using port {port}")
                    print(f"  Attempting to kill process...")
                    
                    # Kill the process
                    kill_result = subprocess.run(
                        f'taskkill /PID {pid} /F',
                        shell=True,
                        capture_output=True,
                        text=True
                    )
                    
                    if kill_result.returncode == 0:
                        print(f"  ✓ Successfully killed process {pid}")
                        time.sleep(1)  # Wait for port to be released
                        return True
                    else:
                        print(f"  ✗ Failed to kill process {pid}")
                        print(f"    {kill_result.stderr}")
                        return False
        
        return False
    except Exception as e:
        print(f"  Error: {e}")
        return False

async def handle_client(ws, path):
    if path != PATH:
        await ws.close(code=1008, reason="Bad path")
        return
    clients.add(ws)
    peer = ws.remote_address
    print(f"\n{Colors.GREEN}[+] Client connected: {peer}{Colors.RESET}")
    
    client_key = None
    
    try:
        async for message in ws:
            try:
                data = json.loads(message)
            except Exception:
                continue
            
            # Extract device info from nested structure
            device_key = None
            
            # Check for direct device_key field
            if "device_key" in data:
                device_key = data["device_key"]
            
            # Check for device.key structure (receiver format)
            elif "device" in data and isinstance(data["device"], dict):
                device_key = data["device"].get("key")
            
            # Check for nested receiver/lifevest format
            elif "receiver" in data and isinstance(data["receiver"], dict):
                if "device" in data["receiver"] and isinstance(data["receiver"]["device"], dict):
                    device_key = data["receiver"]["device"].get("key")
            
            if device_key:
                client_key = device_key
                
                # Store telemetry
                async with lock:
                    latest[device_key] = data
                    
                    # Check if registered
                    is_registered = device_key in registered_keys
                
                # Send registration status back
                response = {
                    "type": "auth_response",
                    "registered": is_registered,
                    "device_key": device_key
                }
                await ws.send(json.dumps(response))
                
                # If device is registered, print the formatted data
                if is_registered:
                    print_formatted_telemetry(data)
                else:
                    print(f"\n{Colors.YELLOW}[DATA] Received from: {device_key} (not registered){Colors.RESET}")
                    print(f"{Colors.GRAY}       Type: register {device_key}{Colors.RESET}")
    
    except websockets.ConnectionClosed:
        pass
    finally:
        clients.discard(ws)
        print(f"\n{Colors.RED}[-] Client disconnected: {peer}{Colors.RESET}")

def print_help():
    print("\n" + "="*70)
    print("                    WEBSOCKET SERVER COMMANDS")
    print("="*70)
    print("  register <KEY>       - Register a device to allow data display")
    print("  send <ID> <KEY> <CMD> - Send command to life vest")
    print("  <DEVICE_KEY>         - Show latest telemetry for device")
    print("  list                 - List all connected devices")
    print("  all                  - Show all stored telemetry")
    print("  help                 - Show this help message")
    print("  clear                - Clear screen")
    print("  quit / exit          - Stop server")
    print("="*70)
    print("\n  Command Examples:")
    print("  > register recKey001                   (register receiver)")
    print("  > register key123                      (register life vest)")
    print("  > send lifev01 key123 trigger pin 1    (send command)")
    print("="*70 + "\n")

def print_device_input_help():
    print("\n" + "="*70)
    print("                  REGISTER DEVICES")
    print("="*70)
    print("\n  ✅ To view receiver telemetry:")
    print("     > register recKey001")
    print("\n  ✅ To view life vest telemetry (requires receiver also registered):")
    print("     > register recKey001")
    print("     > register key123")
    print("\n  📌 Note: Life vest data is transmitted through receiver via LoRa")
    print("           Both keys must be registered to see both data sets")
    print("="*70 + "\n")

async def console_loop():
    loop = asyncio.get_event_loop()
    
    print_help()
    print_device_input_help()
    
    while True:
        try:
            print("\n" + "-"*70)
            line = await loop.run_in_executor(None, input, "CMD> ")
        except (EOFError, KeyboardInterrupt):
            print("\n\nExiting server...")
            for c in list(clients):
                await c.close()
            return
        
        line = line.strip()
        if not line:
            continue
        
        # Help command
        if line.lower() == "help":
            print_help()
            print_device_input_help()
            continue
        
        # Clear command
        if line.lower() == "clear":
            import os
            os.system('cls' if os.name == 'nt' else 'clear')
            print_help()
            continue
        
        # Quit command
        if line.lower() in ("quit", "exit"):
            print("\n[!] Stopping server...")
            for c in list(clients):
                await c.close()
            asyncio.get_event_loop().stop()
            return
        
        # List command
        if line.lower() == "list":
            async with lock:
                print("\n" + "="*70)
                print("                    DEVICE STATUS")
                print("="*70)
                
                if latest:
                    print(f"\n{Colors.CYAN}📡 Connected Devices:{Colors.RESET}")
                    for i, key in enumerate(sorted(latest.keys()), 1):
                        status = f"{Colors.GREEN}✓ REGISTERED{Colors.RESET}" if key in registered_keys else f"{Colors.GRAY}✗ NOT REGISTERED{Colors.RESET}"
                        print(f"  {i}. {Colors.BOLD}{key:20s}{Colors.RESET} [{status}]")
                else:
                    print(f"\n  {Colors.GRAY}No devices connected yet{Colors.RESET}")
                
                if registered_keys:
                    print(f"\n{Colors.GREEN}✓ Registered Keys:{Colors.RESET}")
                    for i, key in enumerate(sorted(registered_keys), 1):
                        print(f"  {i}. {Colors.BOLD}{key}{Colors.RESET}")
                else:
                    print(f"\n  {Colors.GRAY}No keys registered yet{Colors.RESET}")
                
                print(f"\n  {Colors.BOLD}Total clients: {len(clients)}{Colors.RESET}")
                print("="*70)
            continue
        
        # All command
        if line.lower() == "all":
            async with lock:
                if not latest:
                    print(f"\n{Colors.YELLOW}[!] No telemetry data stored{Colors.RESET}")
                else:
                    for k, v in latest.items():
                        print_formatted_telemetry(v)
            continue
        
        # Register command
        parts = line.split()
        if len(parts) == 2 and parts[0].lower() == "register":
            key = parts[1]
            async with lock:
                registered_keys.add(key)
            
            print("\n" + "="*70)
            print(f"{Colors.GREEN}✓ Device registered: {Colors.BOLD}{key}{Colors.RESET}")
            print("="*70)
            print(f"\n  Telemetry from '{Colors.BOLD}{key}{Colors.RESET}' will now be displayed")
            
            # Notify all connected clients with this key
            for ws in list(clients):
                try:
                    response = {
                        "type": "auth_response",
                        "registered": True,
                        "device_key": key
                    }
                    await ws.send(json.dumps(response))
                except:
                    pass
            continue
        
        # Command sending
        if line.startswith("send "):
            parts = line.split()
            if len(parts) >= 4:
                # Format: send <device_id> <device_key> <command...>
                target_id = parts[1]
                target_key = parts[2]
                command = " ".join(parts[3:])
                
                success = await send_command_to_device(target_id, target_key, command)
                if success:
                    print(f"{Colors.GREEN}✓ Command queued{Colors.RESET}")
                else:
                    print(f"{Colors.RED}✗ No receivers connected{Colors.RESET}")
            else:
                print("Usage: send <device_id> <device_key> <command>")
                print("Example: send lifev01 key123 trigger pin 1")
            continue
        
        # Treat line as device_key lookup
        async with lock:
            data = latest.get(line)
        
        if data:
            print_formatted_telemetry(data)
        else:
            print(f"\n{Colors.YELLOW}[!] No telemetry found for device key: '{line}'{Colors.RESET}")
            print("    Type 'list' to see available devices")

async def send_command_to_device(target_id, target_key, command):
    """Send command to a specific device via connected receiver"""
    cmd_packet = {
        "command": command,
        "target_id": target_id,
        "target_key": target_key,
        "timestamp": time.time()
    }
    
    # Send to all connected receivers
    sent_count = 0
    for ws in list(clients):
        try:
            await ws.send(json.dumps(cmd_packet))
            sent_count += 1
        except:
            pass
    
    print(f"\n{Colors.CYAN}[CMD] Sent '{command}' to {target_id} via {sent_count} receiver(s){Colors.RESET}")
    return sent_count > 0

async def main():
    global PORT
    
    # ✅ Check if default port is available
    if not is_port_available(PORT):
        print("\n" + "="*70)
        print("⚠️  WARNING: Port 8765 is already in use!")
        print("="*70)
        
        # ✅ Ask user what to do
        print("\n  Options:")
        print("  1. Kill the process using port 8765 (recommended)")
        print("  2. Use a different port")
        print("  3. Exit and manually fix")
        
        choice = input("\n  Choose option (1/2/3): ").strip()
        
        if choice == "1":
            print("\n  Attempting to kill process on port 8765...")
            if kill_process_on_port(PORT):
                print("  ✓ Port 8765 is now available!")
                time.sleep(1)
            else:
                print("\n  ✗ Failed to automatically kill process")
                print("  Run this command manually:")
                print("    netstat -ano | findstr :8765")
                print("    taskkill /PID <PID> /F")
                return
        
        elif choice == "2":
            new_port = find_available_port(PORT + 1)
            if new_port:
                print(f"\n  🔄 Using port: {new_port}")
                PORT = new_port
            else:
                print("\n  ✗ No available ports found!")
                return
        
        else:
            print("\n  Exiting...")
            return
    
    print("\n" + "="*70)
    print(f"{Colors.BOLD}           WEBSOCKET TELEMETRY SERVER{Colors.RESET}")
    print("="*70)
    print(f"\n  🌐 Server Address: {Colors.CYAN}ws://{HOST}:{PORT}{PATH}{Colors.RESET}")
    print(f"  📡 Listening for connections...")
    print(f"\n  Type '{Colors.YELLOW}help{Colors.RESET}' for commands")
    print("="*70)
    
    # ✅ Start server
    try:
        async with websockets.serve(handle_client, HOST, PORT):
            await console_loop()
    except OSError as e:
        print(f"\n❌ Failed to start server: {e}")
        print("\n  Port is still in use. Try:")
        print("  1. Close all Python windows")
        print("  2. Run: netstat -ano | findstr :8765")
        print("  3. Run: taskkill /PID <PID> /F")
        print("  4. Restart computer")

if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print(f"\n\n{Colors.YELLOW}[!] Server stopped by user{Colors.RESET}")
        sys.exit(0)
    except Exception as e:
        print(f"\n{Colors.RED}❌ Error: {e}{Colors.RESET}")
        sys.exit(1)