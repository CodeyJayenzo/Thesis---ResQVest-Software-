import os
from pyngrok import ngrok
from dotenv import load_dotenv

# Load .env (NGROK_AUTHTOKEN, PORT, etc.)
load_dotenv()

PORT = int(os.getenv("PORT", 5000))
WS_PORT = os.getenv("WS_PORT")  # optional, e.g., 5001 for your WS server

# Auth (optional but recommended)
token = os.getenv("NGROK_AUTHTOKEN")
if token:
    ngrok.set_auth_token(token)

# Open HTTP tunnel for Flask
try:
    http_tunnel = ngrok.connect(addr=PORT, proto="http", bind_tls=True)
    print(f"[ngrok] Flask public URL: {http_tunnel.public_url}")
    print("[ngrok] Inspector: http://127.0.0.1:4040")
    if WS_PORT:
        ws_tunnel = ngrok.connect(addr=int(WS_PORT), proto="http", bind_tls=True)
        print(f"[ngrok] WS public URL: {ws_tunnel.public_url}")
except Exception as e:
    print(f"[ngrok] Failed to start tunnel: {e}")
    raise

# Expose to app via env if needed
os.environ["PUBLIC_BASE_URL"] = http_tunnel.public_url

# Import and run your Flask app
from app import app  # assumes app = Flask(__name__) in app.py

# Run without reloader to avoid double-start under ngrok
app.run(host="0.0.0.0", port=PORT, debug=False, use_reloader=False)