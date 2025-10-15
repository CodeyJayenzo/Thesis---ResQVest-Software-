import asyncio
import websockets
import json
from datetime import datetime
import database

# ANSI Color codes for terminal
class Colors:
    GREEN = '\033[92m'
    YELLOW = '\033[93m'
    RED = '\033[91m'
    CYAN = '\033[96m'
    MAGENTA = '\033[95m'
    BOLD = '\033[1m'
    RESET = '\033[0m'
    GRAY = '\033[90m'

# Store connected clients
connected_clients = set()

def print_log(message, color=Colors.CYAN):
    """Print colored log message"""
    timestamp = datetime.now().strftime('%H:%M:%S')
    print(f"{color}[{timestamp}] {message}{Colors.RESET}")

async def handle_client(websocket, path):
    """Handle individual WebSocket client connection"""
    client_id = f"{websocket.remote_address[0]}:{websocket.remote_address[1]}"
    print_log(f"Client connected: {client_id}", Colors.GREEN)
    connected_clients.add(websocket)
    
    try:
        # Send welcome message
        await websocket.send(json.dumps({
            "type": "connection",
            "status": "connected",
            "message": "WebSocket server connected",
            "timestamp": datetime.utcnow().isoformat()
        }))
        
        async for message in websocket:
            try:
                data = json.loads(message)
                msg_type = data.get('type')
                
                print_log(f"Message from {client_id}: {msg_type}", Colors.CYAN)
                
                # Handle different message types
                if msg_type == 'telemetry':
                    await handle_telemetry(websocket, data)
                elif msg_type == 'sos':
                    await handle_sos(websocket, data)
                elif msg_type == 'device_register':
                    await handle_device_register(websocket, data)
                elif msg_type == 'ping':
                    await websocket.send(json.dumps({
                        "type": "pong",
                        "timestamp": datetime.utcnow().isoformat()
                    }))
                else:
                    print_log(f"Unknown message type: {msg_type}", Colors.YELLOW)
                    
            except json.JSONDecodeError as e:
                print_log(f"Invalid JSON from {client_id}: {e}", Colors.RED)
            except Exception as e:
                print_log(f"Error processing message: {e}", Colors.RED)
                
    except websockets.exceptions.ConnectionClosed:
        print_log(f"Client disconnected: {client_id}", Colors.YELLOW)
    except Exception as e:
        print_log(f"Error with client {client_id}: {e}", Colors.RED)
    finally:
        connected_clients.discard(websocket)
        print_log(f"Client removed: {client_id} (Total: {len(connected_clients)})", Colors.GRAY)

async def handle_telemetry(websocket, data):
    """Handle telemetry data from devices"""
    device_id = data.get('device_id')
    device_key = data.get('device_key')
    telemetry = data.get('data', {})
    
    if not device_id or not device_key:
        await websocket.send(json.dumps({
            "type": "error",
            "error": "Missing device_id or device_key"
        }))
        return
    
    # Verify device exists and key matches
    device = database.get_collection("devices").find_one({
        "device_id": device_id,
        "device_key": device_key
    })
    
    if not device:
        print_log(f"Unauthorized device: {device_id}", Colors.RED)
        await websocket.send(json.dumps({
            "type": "error",
            "error": "Unauthorized device"
        }))
        return
    
    print_log(f"Telemetry from {device_id}", Colors.GREEN)
    
    # Pretty print to terminal
    print("\n" + "="*70)
    print(f"{Colors.BOLD}[TELEMETRY] {datetime.now().strftime('%H:%M:%S')}{Colors.RESET}")
    print("="*70)
    print(f"{Colors.CYAN}Device: {Colors.BOLD}{device_id}{Colors.RESET}")
    
    if 'gps' in telemetry:
        gps = telemetry['gps']
        print(f"\n{Colors.GREEN}📍 GPS:{Colors.RESET}")
        print(f"  Lat: {gps.get('latitude', 'N/A')}, Lng: {gps.get('longitude', 'N/A')}")
    
    if 'battery' in telemetry:
        battery = telemetry['battery']
        percent = battery.get('percent', 0)
        color = Colors.GREEN if percent > 50 else (Colors.YELLOW if percent > 20 else Colors.RED)
        print(f"\n{Colors.YELLOW}🔋 Battery: {color}{percent}%{Colors.RESET}")
    
    if 'sos_status' in telemetry:
        sos = telemetry['sos_status']
        color = Colors.RED if sos == 'Active' else Colors.GREEN
        print(f"\n{color}🚨 SOS: {sos}{Colors.RESET}")
    
    print("="*70 + "\n")
    
    # Store in database
    try:
        database.store_telemetry(device_id, telemetry)
        
        # Broadcast to all connected clients
        await broadcast_to_clients({
            "type": "telemetry",
            "device_id": device_id,
            "data": telemetry,
            "timestamp": datetime.utcnow().isoformat()
        })
        
        # Send acknowledgment
        await websocket.send(json.dumps({
            "type": "ack",
            "message": "Telemetry received",
            "device_id": device_id
        }))
        
    except Exception as e:
        print_log(f"Error storing telemetry: {e}", Colors.RED)

async def handle_sos(websocket, data):
    """Handle SOS alerts from devices"""
    device_id = data.get('device_id')
    device_key = data.get('device_key')
    sos_data = data.get('data', {})
    
    if not device_id or not device_key:
        await websocket.send(json.dumps({
            "type": "error",
            "error": "Missing device_id or device_key"
        }))
        return
    
    # Verify device
    device = database.get_collection("devices").find_one({
        "device_id": device_id,
        "device_key": device_key
    })
    
    if not device:
        print_log(f"Unauthorized SOS from: {device_id}", Colors.RED)
        return
    
    print_log(f"🚨 SOS ALERT from {device_id}", Colors.RED)
    
    # Store SOS alert
    try:
        database.store_sos_alert(device_id, sos_data)
        
        # Broadcast SOS to all clients
        await broadcast_to_clients({
            "type": "sos",
            "device_id": device_id,
            "data": sos_data,
            "timestamp": datetime.utcnow().isoformat()
        }, exclude=websocket)
        
        # Send acknowledgment
        await websocket.send(json.dumps({
            "type": "sos_ack",
            "message": "SOS alert received",
            "device_id": device_id
        }))
        
    except Exception as e:
        print_log(f"Error storing SOS: {e}", Colors.RED)

async def handle_device_register(websocket, data):
    """Handle device registration"""
    device_id = data.get('device_id')
    device_key = data.get('device_key')
    
    if not device_id or not device_key:
        await websocket.send(json.dumps({
            "type": "error",
            "error": "Missing device_id or device_key"
        }))
        return
    
    # Verify device credentials
    device = database.get_collection("devices").find_one({
        "device_id": device_id,
        "device_key": device_key
    })
    
    if device:
        print_log(f"Device registered: {device_id}", Colors.GREEN)
        await websocket.send(json.dumps({
            "type": "register_success",
            "device_id": device_id,
            "message": "Device registered successfully"
        }))
        
        # Notify other clients about device status
        await broadcast_to_clients({
            "type": "device_status",
            "device_id": device_id,
            "status": "online",
            "timestamp": datetime.utcnow().isoformat()
        }, exclude=websocket)
    else:
        print_log(f"Registration failed: {device_id}", Colors.RED)
        await websocket.send(json.dumps({
            "type": "error",
            "error": "Invalid device credentials"
        }))

async def broadcast_to_clients(message, exclude=None):
    """Broadcast message to all connected clients except excluded one"""
    if connected_clients:
        message_str = json.dumps(message)
        tasks = []
        for client in connected_clients:
            if client != exclude:
                tasks.append(client.send(message_str))
        
        if tasks:
            await asyncio.gather(*tasks, return_exceptions=True)

async def main():
    """Start WebSocket server"""
    host = "0.0.0.0"
    port = 8766
    
    print("\n" + "="*70)
    print(f"{Colors.BOLD}{Colors.CYAN}WebSocket Server Starting...{Colors.RESET}")
    print("="*70)
    print(f"{Colors.GREEN}Host: {host}")
    print(f"Port: {port}")
    print(f"Ready to accept connections...{Colors.RESET}")
    print("="*70 + "\n")
    
    async with websockets.serve(handle_client, host, port):
        await asyncio.Future()  # Run forever

if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print_log("Server stopped by user", Colors.YELLOW)
    except Exception as e:
        print_log(f"Server error: {e}", Colors.RED)