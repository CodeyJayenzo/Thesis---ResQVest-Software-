"""
RESQTrack — One-click launcher
Starts: Flask (port 5000) + WebSocket server (port 8765) + Tunnelmole tunnel
Press Ctrl+C to stop everything.
"""

import subprocess
import sys
import os
import signal
import time
import re

FLASK_PORT = 5000
WS_PORT = 8765
DIR = os.path.dirname(os.path.abspath(__file__))

procs = []

def kill_all():
    """Kill all child processes."""
    for p in procs:
        try:
            p.terminate()
        except Exception:
            pass
    # Give them a moment, then force-kill
    time.sleep(1)
    for p in procs:
        try:
            p.kill()
        except Exception:
            pass

def kill_port(port):
    """Kill any process using the given port (Windows only)."""
    try:
        result = subprocess.run(
            ["netstat", "-ano"],
            capture_output=True, text=True, timeout=5
        )
        for line in result.stdout.splitlines():
            if f":{port}" in line and "LISTENING" in line:
                parts = line.split()
                pid = parts[-1]
                if pid.isdigit() and int(pid) > 0:
                    subprocess.run(["taskkill", "/F", "/PID", pid],
                                   capture_output=True, timeout=5)
                    print(f"  Killed stale process on port {port} (PID {pid})")
    except Exception:
        pass

def main():
    global procs

    print("=" * 60)
    print("  RESQTrack — Starting all services")
    print("=" * 60)

    # Free ports from any previous run
    print("\n[0] Freeing ports...")
    kill_port(FLASK_PORT)
    kill_port(WS_PORT)
    time.sleep(1)

    python = sys.executable

    # 1) Start WebSocket server
    print("\n[1/3] Starting WebSocket server (port 8765)...")
    ws_proc = subprocess.Popen(
        [python, "websocket_server.py"],
        cwd=DIR,
        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP
    )
    procs.append(ws_proc)
    time.sleep(1)
    if ws_proc.poll() is not None:
        print("  ✗ WebSocket server failed to start!")
        kill_all()
        return
    print("  ✓ WebSocket server running")

    # 2) Start Flask app
    print(f"\n[2/3] Starting Flask server (port {FLASK_PORT})...")
    flask_proc = subprocess.Popen(
        [python, "app.py"],
        cwd=DIR,
        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP
    )
    procs.append(flask_proc)
    time.sleep(2)
    if flask_proc.poll() is not None:
        print("  ✗ Flask server failed to start!")
        kill_all()
        return
    print("  ✓ Flask server running")

    # 3) Start Tunnelmole
    print(f"\n[3/3] Starting Tunnelmole tunnel (port {FLASK_PORT})...")
    # Use npx to run tunnelmole (works even if tmole cmd is not on PATH)
    # Try tmole first, fall back to npx tunnelmole
    tmole_cmd = None
    for cmd in [["tmole", str(FLASK_PORT)], ["npx", "tunnelmole", str(FLASK_PORT)]]:
        try:
            test = subprocess.Popen(cmd, cwd=DIR, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
            tmole_cmd = cmd
            test.terminate()
            break
        except FileNotFoundError:
            continue
    if tmole_cmd is None:
        # Last resort: call via shell
        tmole_cmd = ["cmd", "/c", "tmole", str(FLASK_PORT)]

    tmole_proc = subprocess.Popen(
        tmole_cmd,
        cwd=DIR,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP,
        shell=(tmole_cmd[0] == "cmd")
    )
    procs.append(tmole_proc)

    # Read tmole output to capture the public URL
    tunnel_url = None
    try:
        deadline = time.time() + 15  # wait up to 15 seconds
        while time.time() < deadline:
            line = tmole_proc.stdout.readline()
            if not line:
                if tmole_proc.poll() is not None:
                    break
                continue
            line = line.strip()
            if line:
                print(f"  tmole: {line}")
            # Look for the https URL
            match = re.search(r'(https?://\S+\.tunnelmole\.\S+)', line)
            if match:
                tunnel_url = match.group(1)
                break
            # Also try generic https URL pattern
            if not tunnel_url:
                match2 = re.search(r'(https://\S+)', line)
                if match2:
                    tunnel_url = match2.group(1)
                    break
    except Exception:
        pass

    if not tunnel_url:
        print("  ⚠ Could not detect tunnel URL automatically.")
        print("    Check the tmole output above for the link.")
    
    print("\n" + "=" * 60)
    print("  ✅ ALL SERVICES RUNNING")
    print("=" * 60)
    print(f"  Flask        : http://localhost:{FLASK_PORT}")
    print(f"  WebSocket    : ws://localhost:{WS_PORT}")
    if tunnel_url:
        print(f"  Public Tunnel: {tunnel_url}")
    print("=" * 60)
    print("\n  Press Ctrl+C to stop everything.\n")

    # Keep running — wait for any child to exit or Ctrl+C
    try:
        while True:
            # If Flask or WS dies, stop everything
            if flask_proc.poll() is not None:
                print("\n⚠ Flask server exited unexpectedly!")
                break
            if ws_proc.poll() is not None:
                print("\n⚠ WebSocket server exited unexpectedly!")
                break
            # Continue printing tmole output
            if tmole_proc.stdout:
                try:
                    line = tmole_proc.stdout.readline()
                    if line and line.strip():
                        print(f"  tmole: {line.strip()}")
                except Exception:
                    pass
            time.sleep(0.5)
    except KeyboardInterrupt:
        print("\n\n🛑 Shutting down all services...")

    kill_all()
    print("✓ All services stopped.\n")


if __name__ == "__main__":
    main()
