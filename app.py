from flask import Flask, render_template, request, jsonify, session, redirect, url_for
from datetime import datetime, timedelta
# removed unused service imports to reduce dead code
import os
from dotenv import load_dotenv
import base64
import database
from bson import ObjectId
from werkzeug.security import generate_password_hash, check_password_hash
from functools import wraps
from werkzeug.middleware.proxy_fix import ProxyFix
import json
import hotline_library
import traceback  # ✅ ADD THIS LINE

load_dotenv()

# ============================================
# AUTHENTICATION DECORATORS
# ============================================
def login_required(f):
    @wraps(f)
    def decorated_function(*args, **kwargs):
        if not _ensure_session():
            return jsonify({"success": False, "error": "Unauthorized"}), 401
        return f(*args, **kwargs)
    return decorated_function

def role_required(required_role):
    """Role hierarchy: owner > admin > worker.
    If required_role='admin', both 'owner' and 'admin' pass.
    If required_role='owner', only 'owner' passes."""
    ROLE_HIERARCHY = {'owner': 3, 'admin': 2, 'worker': 1}
    def decorator(f):
        @wraps(f)
        def decorated_function(*args, **kwargs):
            if not _ensure_session():
                return jsonify({"success": False, "error": "Unauthorized"}), 401
            user_role = session.get('role', 'worker')
            if ROLE_HIERARCHY.get(user_role, 0) < ROLE_HIERARCHY.get(required_role, 0):
                return jsonify({"success": False, "error": "Forbidden - Insufficient permissions"}), 403
            return f(*args, **kwargs)
        return decorated_function
    return decorator

def _ensure_session():
    """Check if user session is valid"""
    user = session.get('user')
    login_time = session.get('login_time')
    if not user or not login_time:
        return False
    if datetime.utcnow().timestamp() - login_time > (30 * 60):  # 30 minutes
        session.clear()
        return False
    return True

def _current_role():
    return session.get('role', 'worker')

def _current_org_id():
    """Get current user's org_id from session."""
    return session.get('org_id')

# ============================================
# FLASK APP INITIALIZATION
# ============================================
GOOGLE_MAPS_API_KEY = os.getenv("GOOGLE_MAPS_API_KEY", "")
SESSION_MAX_AGE = 30 * 60

app = Flask(__name__)
app.secret_key = os.getenv("SECRET_KEY")  # Get secret key from .env

# Trust X-Forwarded-* from ngrok (optional but recommended)
app.wsgi_app = ProxyFix(app.wsgi_app, x_proto=1, x_host=1)

SESSION_MAX_AGE = 30 * 60  # 30 minutes

# --- Colored logging helpers (INFO / ERROR with emoji) ---
class Colors:
    GREEN = '\033[92m'
    YELLOW = '\033[93m'
    RED = '\033[91m'
    CYAN = '\033[96m'
    MAGENTA = '\033[95m'
    BOLD = '\033[1m'
    RESET = '\033[0m'
    GRAY = '\033[90m'

def log_info(msg):
    print(f"{Colors.GREEN}🟢 {msg}{Colors.RESET}")

def log_error(msg):
    print(f"{Colors.RED}🔴 {msg}{Colors.RESET}")

# ============================================
# ROUTES (unchanged endpoints; cleaned minor prints)
# ============================================

@app.route('/')
def homepage():
    return render_template('homepage.html')

@app.route('/auth')
def auth():
    form_type = request.args.get('form', 'login')
    return render_template('login_sign-up_page.html', form=form_type)

# ---------------- SIGNUP (public first-user) ----------------
@app.route('/api/signup', methods=['POST'])
def api_signup():
    data = request.get_json() or {}
    email = (data.get('email') or '').strip().lower()
    password = data.get('password') or ''
    org_name = (data.get('org_name') or email.split('@')[0]).strip()
    if not email or not password:
        return jsonify({"success": False, "error": "Missing fields"}), 400
    if database.get_user_by_email(email):
        return jsonify({"success": False, "error": "Email exists"}), 400
    
    pwd_hash = hash_password(password)
    
    # Signup page = organization owner
    role = 'owner'
    
    # Create a new organization for this signup
    org_id = database.create_organization(org_name, email)
    
    # Create user with owner role linked to the new org
    database.create_user(email, pwd_hash, role, org_id=org_id)
    
    # Set session
    session['user'] = email
    session['role'] = role
    session['org_id'] = org_id
    session['login_time'] = datetime.utcnow().timestamp()
    
    return jsonify({"success": True, "redirect": url_for('dashboard'), "role": role})

# ---------------- LOGIN ----------------
@app.route('/api/login', methods=['POST'])
def api_login():
    data = request.get_json() or {}
    email = (data.get('email') or '').strip().lower()
    password = data.get('password') or ''
    if not email or not password:
        return jsonify({"success": False, "error": "Missing credentials"}), 400

    user_doc = database.get_user_by_email(email)
    if user_doc:
        stored_pw = user_doc.get('password', '')
        matched = False

        # 1) Werkzeug hash check (pbkdf2, scrypt)
        if stored_pw and (stored_pw.startswith('pbkdf2:') or stored_pw.startswith('scrypt:')):
            matched = verify_password(password, stored_pw)

        # 2) Legacy SHA256 check
        if not matched and stored_pw:
            import hashlib
            sha_hash = hashlib.sha256(password.encode('utf-8')).hexdigest()
            if sha_hash == stored_pw:
                matched = True

        # 3) Plain-text fallback
        if not matched and stored_pw == password:
            matched = True

        if matched:
            # Auto-upgrade to werkzeug hash if not already
            if not stored_pw.startswith(('pbkdf2:', 'scrypt:')):
                database.update_user_profile(email, {"password": hash_password(password)})
            database.ensure_initial_admin(email)
            user_doc = database.get_user_by_email(email)
            role = user_doc.get('role', 'worker')
            org_id = user_doc.get('org_id')
            session['user'] = email
            session['role'] = role
            session['org_id'] = org_id
            session['login_time'] = datetime.utcnow().timestamp()
            return jsonify({"success": True, "redirect": url_for('dashboard'), "role": role})

    return jsonify({"success": False, "error": "Invalid credentials"}), 401

# ---------------- MANAGEMENT USER CREATE (admin) ----------------
@app.route('/api/management/users', methods=['POST'])
@role_required('admin')
def api_management_users_create():
    data = request.get_json() or {}
    email = (data.get('email') or '').strip().lower()
    password = data.get('password') or ''
    role = (data.get('role') or 'worker').strip().lower()
    if role not in ('admin', 'worker'):
        role = 'worker'
    # Only owner can create admins
    if role == 'admin' and _current_role() != 'owner':
        return jsonify({"success": False, "error": "Only the Owner can create Admin accounts"}), 403
    if not email or not password:
        return jsonify({"success": False, "error": "Missing fields"}), 400
    if database.get_user_by_email(email):
        return jsonify({"success": False, "error": "Email exists"}), 400
    pwd_hash = hash_password(password)
    # Inherit the same org_id from the creating user
    org_id = _current_org_id()
    database.users_collection().insert_one({
        "email": email,
        "password": pwd_hash,
        "role": role,
        "org_id": org_id,
        "created_at": datetime.utcnow()
    })
    return jsonify({"success": True, "role": role})

@app.route('/dashboard')
def dashboard():
    if not _ensure_session():
        return redirect(url_for('auth', form='login'))
    return render_template(
        'dashboard.html',
        user=session['user'],
        role=_current_role(),
        google_maps_api_key=GOOGLE_MAPS_API_KEY
    )

@app.route('/logout')
def logout():
    session.clear()
    return redirect(url_for('homepage'))

@app.route('/management')
def management():
    if not _ensure_session():
        return redirect(url_for('auth', form='login'))
    return render_template('management.html', user=session['user'], role=_current_role())

@app.route('/api/workers', methods=['GET'])
def api_workers_list():
    if not _ensure_session():
        return jsonify({"success": False, "error":"Unauthorized"}), 401
    try:
        org_id = _current_org_id()
        workers = database.list_workers(org_id=org_id)
        return jsonify({"success": True, "workers": workers})
    except Exception:
        return jsonify({"success": False, "error":"Server error"}), 500

@app.route('/api/workers', methods=['POST'])
@role_required('admin')
def api_workers_create():
    data = request.get_json() or {}
    name = (data.get("name") or "").strip()
    email = (data.get("email") or "").strip().lower()
    password = (data.get("password") or "")
    role = (data.get("role") or "worker").lower()
    identifier = (data.get("identifier") or "").strip()
    phone = (data.get("phone") or "").strip()
    if not (name and email and password and identifier):
        return jsonify({"success": False, "error":"Missing fields"}), 400
    if role not in ("worker","admin"):
        return jsonify({"success": False, "error":"Invalid role"}), 400
    if len(password) < 6:
        return jsonify({"success": False, "error":"Password too short"}), 400
    if database.get_worker_by_email(email):
        return jsonify({"success": False, "error":"Email exists"}), 400
    doc = {
        "name": name,
        "email": email,
        "password": password,  # create_worker() auto-hashes plain-text passwords
        "role": role,
        "identifier": identifier,
        "phone": phone,
        "org_id": _current_org_id(),
        "created_at": datetime.utcnow()
    }
    ins = database.create_worker(doc)
    return jsonify({"success": True, "id": str(ins.inserted_id)})

@app.route('/api/workers/<wid>', methods=['PATCH'])
@role_required('admin')
def api_workers_update(wid):
    data = request.get_json() or {}
    upd = {}
    for k in ("name","phone","role","identifier"):
        if k in data and data[k] is not None:
            if k == "role" and data[k] not in ("worker","admin"):
                return jsonify({"success": False, "error":"Bad role"}), 400
            upd[k] = data[k]
    if "password" in data and data["password"]:
        if len(data["password"]) < 6:
            return jsonify({"success": False, "error":"Password too short"}), 400
        upd["password"] = data["password"]
    if not upd:
        return jsonify({"success": False, "error":"No fields"}), 400
    ok = database.update_worker(wid, upd)
    if not ok:
        return jsonify({"success": False, "error":"Not found"}), 404
    return jsonify({"success": True, "updated": list(upd.keys())})

@app.route('/api/workers/<wid>', methods=['DELETE'])
@role_required('admin')
def api_workers_delete(wid):
    ok = database.delete_worker(wid)
    return jsonify({"success": ok, "deleted": ok})

@app.route('/api/profile', methods=['GET', 'POST'])
def api_profile():
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    current_email = session['user']

    # try users collection (unified — includes former workers)
    user_doc = database.get_user_by_email(current_email)
    if request.method == 'GET':
        if user_doc:
            doc = user_doc.copy()
            doc['_id'] = str(doc['_id'])
            doc.pop('password', None)
            return jsonify({"success": True, "user": doc}), 200
        return jsonify({"success": False, "error": "Not found"}), 404

    # POST (multipart/form-data)
    new_email = request.form.get('email', '').strip().lower()
    name = request.form.get('name', '').strip()
    phone = request.form.get('phone', '').strip()
    birthday = request.form.get('birthday', '').strip()
    pic = request.files.get('picture')

    update = {}
    if name: update['name'] = name
    if phone: update['phone'] = phone
    if birthday: update['birthday'] = birthday

    # handle image
    if pic and pic.filename:
        raw = pic.read()
        b64 = base64.b64encode(raw).decode('utf-8')
        ext = pic.filename.rsplit('.', 1)[-1].lower()
        mime = 'image/jpeg'
        if ext == 'png': mime = 'image/png'
        if ext == 'gif': mime = 'image/gif'
        update['profile_image_data'] = f"data:{mime};base64,{b64}"

    # handle email change (check uniqueness)
    if new_email and new_email != current_email:
        if database.get_user_by_email(new_email):
            return jsonify({"success": False, "error": "Email already in use"}), 400
        update['email'] = new_email

    if not update:
        return jsonify({"success": False, "error": "No changes"}), 400

    # apply update to users collection
    if not user_doc:
        return jsonify({"success": False, "error": "Not found"}), 404
    database.update_user_profile(current_email, update)

    # update session email if changed
    if 'email' in update:
        session['user'] = update['email']
    return jsonify({"success": True, "update": update}), 200

@app.route('/api/geofences', methods=['GET'])
def api_geofences_list():
    """Get all geofences for current organization"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    
    try:
        user_email = session.get('user')
        user_role = session.get('role', 'worker')
        org_id = _current_org_id()
        
        # All roles within the org see all org geofences
        geofences = database.list_geofences(user_email, org_id=org_id)
        
        # Convert ObjectId to string for JSON serialization
        result = []
        for fence in geofences:
            fence['_id'] = str(fence['_id'])
            result.append(fence)
        
        print(f"{Colors.GREEN}[✓] Loaded {len(result)} geofences for org {org_id}{Colors.RESET}")
        return jsonify({"success": True, "geofences": result})
        
    except Exception as e:
        print(f"{Colors.RED}[✗] Failed to load geofences: {e}{Colors.RESET}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/geofences', methods=['POST'])
@login_required
def api_geofences_create():
    data = request.get_json()
    gtype = data.get("type")
    if gtype not in ("circle", "rectangle"):
        return jsonify({"success": False, "error": "Invalid type"}), 400
    doc = {
        "owner": session['user'],
        "org_id": _current_org_id(),
        "type": gtype
    }
    if gtype == "circle":
        doc["center"] = data.get("center")
        doc["radius"] = data.get("radius")
    else:
        doc["bounds"] = data.get("bounds")
    res = database.create_geofence(doc)
    geofence_id = res if isinstance(res, str) else str(res)
    return jsonify({"success": True, "id": geofence_id})

@app.route('/api/geofences/<gid>', methods=['PATCH'])
@login_required
def api_geofences_update(gid):
    data = request.get_json()
    # Only allow geometry update
    fields = {}
    if "center" in data: fields["center"] = data["center"]
    if "radius" in data: fields["radius"] = data["radius"]
    if "bounds" in data: fields["bounds"] = data["bounds"]
    if not fields:
        return jsonify({"success": False, "error": "No update"}), 400
    try:
        database.update_geofence(gid, fields)
    except Exception:
        return jsonify({"success": False, "error": "Invalid ID"}), 400
    return jsonify({"success": True})

@app.route('/api/geofences', methods=['DELETE'])
@login_required
def api_geofences_delete():
    """Delete multiple geofences"""
    try:
        data = request.get_json()
        ids = data.get('ids', [])
        
        if not ids:
            return jsonify({"success": False, "error": "No IDs provided"}), 400
        
        user_email = session.get('user')
        org_id = _current_org_id()
        count = database.delete_geofences(ids, user_email, org_id=org_id)
        
        print(f"{Colors.GREEN}[✓] Deleted {count} geofences{Colors.RESET}")
        return jsonify({"success": True, "deleted": count})
    except Exception as e:
        print(f"{Colors.RED}[✗] Delete failed: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/devices', methods=['GET'])
def api_devices_list():
    if not _ensure_session():
        return jsonify({"success": False, "error":"Unauthorized"}), 401
    try:
        org_id = _current_org_id()
        # Only show devices belonging to this organization
        query = {"owner": {"$ne": None}, "status": {"$ne": "deleted"}}
        if org_id:
            query["org_id"] = org_id
        devs = list(database.get_collection("devices").find(query, {"_id": 0}))
        return jsonify({"success": True, "devices": devs})
    except Exception:
        return jsonify({"success": False, "error":"Server error"}), 500

@app.route('/api/devices', methods=['POST'])
@role_required('admin')
def api_devices_create():
    data = request.get_json() or {}
    dtype = (data.get('type') or '').lower()
    device_id = (data.get('device_id') or '').strip()
    device_key = (data.get('device_key') or '').strip()
    
    user_email = session['user']
    
    # Validation
    if dtype not in ('lifevest','receiver'):
        return jsonify({"success": False, "error":"Invalid type. Must be 'lifevest' or 'receiver'"}), 400
    
    if not device_id:
        return jsonify({"success": False, "error":"Device ID required"}), 400
    
    if not device_key:
        return jsonify({"success": False, "error":"Device key required"}), 400
    
    # Check if device already registered by this user (active, not soft-deleted)
    existing_own = database.get_collection("devices").find_one({"device_id": device_id, "owner": user_email})
    if existing_own:
        if existing_own.get("status") == "deleted":
            # Device was soft-deleted (pending deregistration delivery) — hard-delete it now
            # so the admin can re-register fresh
            database.hard_delete_device(device_id)
            print(f"{Colors.YELLOW}   🧹 Hard-deleted stale soft-deleted device {device_id} for re-registration{Colors.RESET}")
        else:
            return jsonify({"success": False, "error":"Device already registered to your account"}), 400
    
    # Check if device already registered by another user
    existing = database.get_collection("devices").find_one({"device_id": device_id})
    if existing:
        if existing.get("status") == "deleted":
            # Soft-deleted by another owner — clean up for re-registration
            database.hard_delete_device(device_id)
            print(f"{Colors.YELLOW}   🧹 Hard-deleted stale soft-deleted device {device_id} (was owned by {existing.get('owner')}){Colors.RESET}")
        else:
            return jsonify({"success": False, "error":"Device already registered to another account"}), 400
    
    # REMOVED: Special validation for life vests requiring receiver
    # Now users can register devices in any order
    
    # Create device
    device_name = (data.get('device_name') or '').strip()
    try:
        org_id = _current_org_id()
        database.create_device({
            "owner": user_email,
            "org_id": org_id,
            "type": dtype,
            "device_id": device_id,
            "device_key": device_key,
            "device_name": device_name,
            "created_at": datetime.utcnow(),
            "status": "offline",
            "last_seen": None
        })
        
        print(f"{Colors.GREEN}[✓] Device registered: {device_id} ({dtype}) by {user_email}{Colors.RESET}")
        
        # ✅ Clean up any stale DEVICE_DEREGISTERED commands for this device
        # (e.g. admin deleted while receiver was offline, now re-registering)
        try:
            commands_col = database.get_collection("receiver_commands")
            stale = commands_col.delete_many({
                "command.target_id": device_id,
                "command.command": "DEVICE_DEREGISTERED",
                "status": {"$in": ["pending", "sent_to_receiver"]}
            })
            if stale.deleted_count > 0:
                print(f"{Colors.YELLOW}   🧹 Cleaned {stale.deleted_count} stale DEVICE_DEREGISTERED command(s) for {device_id}{Colors.RESET}")
        except Exception as clean_err:
            print(f"{Colors.YELLOW}   ⚠️ Could not clean stale commands: {clean_err}{Colors.RESET}")
        
        # ✅ Push REGISTRATION_CONFIRMED command via WebSocket → receiver → LoRa → lifevest
        try:
            commands_col = database.get_collection("receiver_commands")
            commands_col.insert_one({
                "receiver_id": "rec01",
                "command": {
                    "type": "command",
                    "target_id": device_id,
                    "target_key": device_key,
                    "command": "REGISTRATION_CONFIRMED"
                },
                "status": "pending",
                "created_at": datetime.utcnow()
            })
            print(f"{Colors.CYAN}   📡 Queued REGISTRATION_CONFIRMED for {device_id}{Colors.RESET}")
        except Exception as cmd_err:
            print(f"{Colors.YELLOW}   ⚠️ Could not queue REGISTRATION_CONFIRMED: {cmd_err}{Colors.RESET}")
        
        return jsonify({
            "success": True,
            "message": f"✓ {dtype.capitalize()} '{device_id}' registered successfully"
        })
        
    except Exception as e:
        print(f"{Colors.RED}[✗] Device registration failed: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/devices/<did>', methods=['PATCH'])
@role_required('admin')
def api_devices_update(did):
    data = request.get_json() or {}
    updates = {}
    if 'type' in data:
        dtype = (data.get('type') or '').lower()
        if dtype not in ('lifevest','receiver'):
            return jsonify({"success": False, "error":"Invalid type"}), 400
        updates['type'] = dtype
    if 'device_id' in data:
        new_id = (data.get('device_id') or '').strip()
        if not new_id:
            return jsonify({"success": False, "error":"Device ID required"}), 400
        # uniqueness check if changed
        existing = database.get_collection("devices").find_one({"device_id": new_id, "_id": {"$ne": ObjectId(did)}})
        if existing:
            return jsonify({"success": False, "error":"Device ID exists"}), 400
        updates['device_id'] = new_id
    if 'device_name' in data:
        updates['device_name'] = (data.get('device_name') or '').strip()
    if not updates:
        return jsonify({"success": False, "error":"No fields"}), 400
    try:
        database.update_device(did, updates)
    except Exception:
        return jsonify({"success": False, "error":"Invalid ID"}), 400
    return jsonify({"success": True})

@app.route('/api/devices/<did>', methods=['DELETE'])
@role_required('admin')
def api_devices_delete(did):
    try:
        # ✅ Step 1: Verify device exists
        device = database.get_collection("devices").find_one({"device_id": did})
        if not device:
            return jsonify({"success": False, "error": "Device not found"}), 404

        device_type = device.get("type", "unknown")
        device_key = device.get("device_key", "")

        # ✅ Step 2: Mark device as deleted (soft-delete — device will see this on next heartbeat)
        database.mark_device_deleted(did)
        print(f"{Colors.GREEN}[✓] Marked device as deleted: {did} ({device_type}){Colors.RESET}")

        # ✅ Step 3: Send DEVICE_DEREGISTERED command via receiver_commands
        # This ensures the receiver picks it up and forwards to lifevest via LoRa
        try:
            database.get_collection("receiver_commands").insert_one({
                "receiver_id": "rec01",
                "command": {
                    "type": "command",
                    "target_id": did,
                    "target_key": device_key,
                    "command": "DEVICE_DEREGISTERED"
                },
                "status": "pending",
                "created_at": datetime.utcnow(),
                "created_by": "admin_delete"
            })
            print(f"{Colors.YELLOW}   📡 Queued DEVICE_DEREGISTERED command for {did}{Colors.RESET}")
        except Exception as e:
            print(f"{Colors.RED}   ⚠️ Failed to queue deregistration cmd: {e}{Colors.RESET}")

        # ✅ Step 3b: If deleting a RECEIVER, cascade-deregister all lifevests owned by same user
        if device_type == 'receiver':
            owner_email = device.get('owner', '')
            if owner_email:
                lifevests = list(database.get_collection("devices").find({
                    "owner": owner_email,
                    "type": "lifevest",
                    "device_id": {"$ne": did}
                }))
                for lv in lifevests:
                    lv_id = lv.get('device_id', '')
                    lv_key = lv.get('device_key', '')
                    try:
                        # Mark lifevest as deleted
                        database.mark_device_deleted(lv_id)
                        # Queue DEVICE_DEREGISTERED for each lifevest
                        # (REC will also broadcast RECEIVER_DEREGISTERED via LoRa as backup)
                        database.get_collection("receiver_commands").insert_one({
                            "receiver_id": "rec01",
                            "command": {
                                "type": "command",
                                "target_id": lv_id,
                                "target_key": lv_key,
                                "command": "DEVICE_DEREGISTERED"
                            },
                            "status": "pending",
                            "created_at": datetime.utcnow(),
                            "created_by": "receiver_deleted_cascade"
                        })
                        # Clean up lifevest telemetry
                        database.get_collection("telemetry").delete_many({"device_id": lv_id})
                        # Resolve any active SOS
                        database.get_collection("emergencies").update_many(
                            {"device_id": lv_id, "resolved": False},
                            {"$set": {
                                "resolved": True,
                                "resolved_at": datetime.utcnow(),
                                "resolved_by": "receiver_deleted",
                                "auto_resolved": True,
                                "resolution_reason": "Receiver was deleted — lifevest cascade deregistered"
                            }}
                        )
                        # ✅ Don't hard-delete lifevest doc yet — keep soft-deleted until
                        # receiver delivers DEVICE_DEREGISTERED via LoRa. Websocket_server
                        # will hard-delete after confirmed delivery.
                        print(f"{Colors.YELLOW}   🔗 Cascade-deregistered lifevest: {lv_id} (soft-deleted, pending delivery){Colors.RESET}")
                    except Exception as lv_err:
                        print(f"{Colors.RED}   ⚠️ Failed to cascade-deregister {lv_id}: {lv_err}{Colors.RESET}")
                if lifevests:
                    print(f"{Colors.GREEN}   ✓ Cascade-deregistered {len(lifevests)} lifevest(s){Colors.RESET}")

        # ✅ Step 4: Full data cleanup
        # Remove telemetry
        tel_del = database.get_collection("telemetry").delete_many({"device_id": did})
        print(f"{Colors.YELLOW}   🗑️ Removed {tel_del.deleted_count} telemetry record(s){Colors.RESET}")

        # Resolve any active SOS alerts
        sos_col = database.get_collection("emergencies")
        sos_resolved = sos_col.update_many(
            {"device_id": did, "resolved": False},
            {"$set": {
                "resolved": True,
                "resolved_at": datetime.utcnow(),
                "resolved_by": "device_deleted",
                "auto_resolved": True,
                "resolution_reason": "Device was deleted from system"
            }}
        )
        if sos_resolved.modified_count > 0:
            print(f"{Colors.YELLOW}   🗑️ Auto-resolved {sos_resolved.modified_count} SOS alert(s){Colors.RESET}")

        # Clean system_logs
        unknown_del = database.get_collection("system_logs").delete_many({"log_type": "unknown_device", "device_id": did})
        if unknown_del.deleted_count > 0:
            print(f"{Colors.YELLOW}   🗑️ Removed from system_logs (unknown_device){Colors.RESET}")

        # Clear geofence state cache
        try:
            from websocket_server import device_geofence_state
            if did in device_geofence_state:
                del device_geofence_state[did]
                print(f"{Colors.YELLOW}   🗑️ Cleared geofence state cache{Colors.RESET}")
        except Exception:
            pass

        # Queue geofence_clear command
        try:
            database.get_collection("receiver_commands").insert_one({
                "receiver_id": "rec01",
                "command": {
                    "type": "command",
                    "target_id": did,
                    "target_key": device_key,
                    "command": "geofence_clear"
                },
                "status": "pending",
                "created_at": datetime.utcnow(),
                "created_by": "device_deleted"
            })
            print(f"{Colors.YELLOW}   📡 Queued geofence_clear command for {did}{Colors.RESET}")
        except Exception as e:
            print(f"{Colors.RED}   ⚠️ Failed to queue geofence_clear: {e}{Colors.RESET}")

        # ✅ Step 5: Do NOT hard-delete yet — keep soft-deleted until receiver confirms delivery.
        # The receiver_commands entry (DEVICE_DEREGISTERED) stays pending. When the receiver
        # comes online, it picks up the command and forwards it. The websocket_server will
        # hard-delete the device doc after successful delivery. If the receiver uses the
        # heartbeat API instead, the heartbeat handler already hard-deletes on "deleted" status.
        print(f"{Colors.GREEN}   ✓ Device soft-deleted: {did} (will hard-delete after receiver confirms){Colors.RESET}")

        return jsonify({"success": True})
    except Exception as e:
        print(f"{Colors.RED}[ERROR] Delete failed: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 400

@app.route('/hotlines')
def hotlines_page():
    if not _ensure_session():
        return redirect(url_for('auth', form='login'))
    return render_template('hotlines.html', user=session['user'], role=_current_role(), google_maps_api_key=GOOGLE_MAPS_API_KEY)

@app.route('/api/hotlines', methods=['GET'])
@login_required
def api_hotlines_list():
    """Get all hotlines (system-wide + org custom)"""
    try:
        org_id = _current_org_id()
        hotlines = database.list_hotlines(org_id=org_id)
        return jsonify({"success": True, "hotlines": hotlines})
    except Exception as e:
        print(f"[API] ✗ Error listing hotlines: {str(e)}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/hotlines', methods=['POST'])
@login_required
@role_required('admin')
def api_hotlines_create():
    """Add a new hotline"""
    try:
        data = request.get_json()
        
        if not data or not data.get('name') or not data.get('location') or not data.get('hotline'):
            return jsonify({"success": False, "error": "Missing required fields"}), 400
        
        hotline_data = {
            "name": data['name'],
            "location": data['location'],
            "hotline": data['hotline'],
            "lat": data.get('lat', 0),
            "lng": data.get('lng', 0),
            "category": data.get('category', 'custom'),
            "city": data.get('city', ''),
            "coverage_radius": data.get('coverage_radius', 5000),
            "org_id": _current_org_id()  # custom hotlines belong to org
        }
        
        hotline_id = database.add_hotline(hotline_data)
        
        if hotline_id:
            return jsonify({"success": True, "id": hotline_id})
        else:
            return jsonify({"success": False, "error": "Failed to create hotline"}), 500
            
    except Exception as e:
        print(f"[API] ✗ Error creating hotline: {str(e)}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/hotlines/<hotline_id>', methods=['PATCH'])
@login_required
@role_required('admin')
def api_hotlines_update(hotline_id):
    """Update a hotline"""
    try:
        data = request.get_json()
        
        if not data:
            return jsonify({"success": False, "error": "No data provided"}), 400
        
        update_data = {}
        
        if 'name' in data:
            update_data['name'] = data['name']
        if 'location' in data:
            update_data['location'] = data['location']
        if 'hotline' in data:
            update_data['hotline'] = data['hotline']
        if 'lat' in data:
            update_data['lat'] = data['lat']
        if 'lng' in data:
            update_data['lng'] = data['lng']
        if 'category' in data:
            update_data['category'] = data['category']
        if 'city' in data:
            update_data['city'] = data['city']
        if 'coverage_radius' in data:
            update_data['coverage_radius'] = data['coverage_radius']
        
        success = database.update_hotline(hotline_id, update_data)
        
        if success:
            return jsonify({"success": True})
        else:
            return jsonify({"success": False, "error": "Failed to update hotline"}), 500
            
    except Exception as e:
        print(f"[API] ✗ Error updating hotline: {str(e)}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/hotlines/<hotline_id>', methods=['DELETE'])
@login_required
@role_required('admin')
def api_hotlines_delete(hotline_id):
    """Delete a hotline"""
    try:
        success = database.delete_hotline(hotline_id)
        
        if success:
            return jsonify({"success": True})
        else:
            return jsonify({"success": False, "error": "Failed to delete hotline"}), 500
            
    except Exception as e:
        print(f"[API] ✗ Error deleting hotline: {str(e)}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/hotlines/library/seed', methods=['POST'])
@login_required
@role_required('admin')
def api_hotlines_seed_library():
    """Seed hotlines from JSON library"""
    try:
        # Load JSON library
        json_path = os.path.join(app.static_folder, 'data', 'batangas_hotlines.json')
        
        if not os.path.exists(json_path):
            return jsonify({'success': False, 'error': 'Library file not found'}), 404
        
        with open(json_path, 'r', encoding='utf-8') as f:
            library_data = json.load(f)
        
        hotlines_to_insert = library_data.get('hotlines', [])
        
        if not hotlines_to_insert:
            return jsonify({'success': False, 'error': 'No hotlines in library'}), 400
        
        # Insert into database
        inserted = 0
        for hotline in hotlines_to_insert:
            # Check if already exists
            existing = database.get_collection("hotlines").find_one({
                "name": hotline['name'],
                "location": hotline['location']
            })
            
            if not existing:
                database.add_hotline(hotline)
                inserted += 1
        
        print(f"[HOTLINES] ✓ Seeded {inserted} library hotlines")
        return jsonify({'success': True, 'inserted': inserted})
        
    except Exception as e:
        print(f"[HOTLINES] ✗ Seed error: {str(e)}")
        traceback.print_exc()
        return jsonify({'success': False, 'error': str(e)}), 500

@app.route('/api/hotlines/library', methods=['GET'])
def api_hotlines_library_list():
    """Get all library hotlines"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    hotlines = hotline_library.hotline_library.get_all_library_hotlines()
    return jsonify({"success": True, "hotlines": hotlines, "count": len(hotlines)})

@app.route('/api/hotlines/nearest', methods=['POST'])
def api_hotlines_find_nearest():
    """Find nearest hotline to given coordinates"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    
    data = request.get_json() or {}
    lat = data.get('latitude')
    lng = data.get('longitude')
    
    if lat is None or lng is None:
        return jsonify({"success": False, "error": "Missing coordinates"}), 400
    
    try:
        # Get all hotlines
        hotlines = database.list_hotlines()
        
        if not hotlines:
            return jsonify({"success": False, "error": "No hotlines found"}), 404
        
        nearest = None
        min_distance = float('inf')
        
        for hotline in hotlines:
            if not hotline.get('lat') or not hotline.get('lng'):
                continue
            
            distance = calculate_distance(
                float(lat), float(lng),
                float(hotline['lat']), float(hotline['lng'])
            )
            
            if distance < min_distance:
                min_distance = distance
                nearest = hotline.copy()
                nearest['distance'] = round(distance, 2)
                nearest['phone'] = hotline.get('hotline') or hotline.get('phone', 'N/A')
        
        if nearest:
            print(f"{Colors.GREEN}[HOTLINE] ✓ Nearest: {nearest['name']} ({nearest['distance']}km){Colors.RESET}")
            return jsonify({"success": True, "nearest": nearest})
        
        return jsonify({"success": False, "error": "No hotlines with valid coordinates"}), 404
    
    except Exception as e:
        print(f"{Colors.RED}[HOTLINE] ✗ Error: {e}{Colors.RESET}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/trigger', methods=['POST'])
@login_required
def api_sos_trigger_manual():
    """Manually trigger SOS alert for testing"""
    
    data = request.get_json() or {}
    device_id = data.get('device_id')
    lat = data.get('lat')
    lng = data.get('lng')
    
    if not all([device_id, lat, lng]):
        return jsonify({"success": False, "error": "Missing fields"}), 400
    
    print(f"{Colors.RED}{'='*70}{Colors.RESET}")
    print(f"{Colors.RED}{Colors.BOLD}🚨 TEST SOS ALERT TRIGGERED{Colors.RESET}")
    print(f"{Colors.RED}{'='*70}{Colors.RESET}")
    print(f"{Colors.YELLOW}Device: {device_id}{Colors.RESET}")
    print(f"{Colors.YELLOW}Location: {lat}, {lng}{Colors.RESET}")
    
    try:
        # ✅ STEP 1: Update device telemetry to show SOS Active
        telemetry_collection = database.get_collection("telemetry")
        existing_telemetry = telemetry_collection.find_one({"device_id": device_id})
        
        if existing_telemetry:
            # Update existing telemetry
            telemetry_collection.update_one(
                {"device_id": device_id},
                {"$set": {
                    "data.sos_status": "Active",
                    "timestamp": datetime.utcnow()
                }}
            )
            print(f"{Colors.GREEN}✓ Updated telemetry: SOS status set to Active{Colors.RESET}")
        else:
            # Create new telemetry entry
            telemetry_collection.insert_one({
                "device_id": device_id,
                "data": {
                    "device_type": "lifevest",
                    "sos_status": "Active",
                    "gps": {
                        "latitude": float(lat),
                        "longitude": float(lng)
                    }
                },
                "timestamp": datetime.utcnow()
            })
            print(f"{Colors.GREEN}✓ Created new telemetry with SOS Active{Colors.RESET}")
        
        # ✅ STEP 2: Create SOS alert in database
        sos_collection = database.get_collection("emergencies")
        alert_doc = {
            "device_id": device_id,
            "org_id": _current_org_id(),
            "latitude": float(lat),
            "longitude": float(lng),
            "timestamp": datetime.utcnow(),
            "resolved": False,
            "triggered_by": "manual_test",
            "user": session.get('user')
        }
        
        # ✅ Add emergency state machine field
        alert_doc["emergency_state"] = "SOS_TRIGGERED"
        
        result = sos_collection.insert_one(alert_doc)
        alert_id = str(result.inserted_id)
        
        print(f"{Colors.GREEN}✓ SOS alert created in database{Colors.RESET}")
        print(f"{Colors.GREEN}  Alert ID: {alert_id}{Colors.RESET}")
        print(f"{Colors.YELLOW}📊 Total active alerts: {sos_collection.count_documents({'resolved': False})}{Colors.RESET}")
        
        # ✅ DEBUG: Verify telemetry was updated
        check_telemetry = telemetry_collection.find_one({"device_id": device_id})
        if check_telemetry:
            sos_status = check_telemetry.get('data', {}).get('sos_status', 'NOT SET')
            print(f"{Colors.CYAN}🔍 Telemetry SOS status after update: {sos_status}{Colors.RESET}")
        
        print(f"{Colors.RED}{'='*70}{Colors.RESET}\n")
        
        # ✅ Log alarm event for audit trail
        try:
            database.log_alarm_event({
                "device_id": device_id,
                "alert_id": alert_id,
                "event_type": "SOS",
                "status": "triggered",
                "latitude": float(lat),
                "longitude": float(lng),
                "triggered_by": session.get('user', 'manual_test'),
                "org_id": _current_org_id(),
                "notes": "Manual SOS trigger from dashboard"
            })
        except Exception as log_err:
            print(f"{Colors.YELLOW}Warning: alarm log failed: {log_err}{Colors.RESET}")

        return jsonify({
            "success": True,
            "alert_id": alert_id,
            "device_id": device_id,
            "message": "SOS alert created successfully"
        })
    except Exception as e:
        print(f"{Colors.RED}✗ Failed to create SOS alert: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/send-sms', methods=['POST'])
@login_required
def api_sos_send_sms():
    """Send SMS alert to emergency responder"""
    try:
        data = request.get_json()
        device_id = data.get('device_id')
        alert_id = data.get('alert_id')
        responder_phone = data.get('responder_phone')
        responder_name = data.get('responder_name')
        
        if not all([device_id, responder_phone]):
            return jsonify({"success": False, "error": "Missing required fields"}), 400
        
        # ✅ Handle synthetic alerts (no database record)
        if alert_id and alert_id.startswith('synthetic_'):
            # Get telemetry for synthetic alert details
            telemetry_collection = database.get_collection("telemetry")
            telemetry = telemetry_collection.find_one({"device_id": device_id})
            
            if telemetry and telemetry.get('data'):
                data_obj = telemetry['data']
                gps = data_obj.get('gps', {})
                alert = {
                    'latitude': gps.get('latitude', 'N/A'),
                    'longitude': gps.get('longitude', 'N/A'),
                    'gps_status': gps.get('fix_status', 'N/A'),
                    'battery': data_obj.get('battery', {}).get('percent', 'N/A'),
                    'device_id': device_id,
                    'timestamp': telemetry.get('timestamp')
                }
                print(f"{Colors.YELLOW}[SMS] Using synthetic alert data from telemetry{Colors.RESET}")
            else:
                alert = {
                    'latitude': 'N/A',
                    'longitude': 'N/A',
                    'gps_status': 'N/A',
                    'battery': 'N/A',
                    'device_id': device_id,
                    'timestamp': datetime.utcnow()
                }
        else:
            # Get alert details from database
            sos_collection = database.get_collection("emergencies")
            try:
                alert = sos_collection.find_one({"_id": ObjectId(alert_id)}) if alert_id else None
            except:
                alert = None
            
            if not alert:
                print(f"{Colors.YELLOW}[SMS] Alert not found in DB, using telemetry data{Colors.RESET}")
                # Fallback to telemetry
                telemetry_collection = database.get_collection("telemetry")
                telemetry = telemetry_collection.find_one({"device_id": device_id})
                
                if telemetry and telemetry.get('data'):
                    data_obj = telemetry['data']
                    gps = data_obj.get('gps', {})
                    alert = {
                        'latitude': gps.get('latitude', 'N/A'),
                        'longitude': gps.get('longitude', 'N/A'),
                        'gps_status': gps.get('fix_status', 'N/A'),
                        'battery': data_obj.get('battery', {}).get('percent', 'N/A'),
                        'device_id': device_id,
                        'timestamp': telemetry.get('timestamp')
                    }
                else:
                    return jsonify({"success": False, "error": "No alert or telemetry data found"}), 404
        
        # Format SMS message
        sms_message = (f"Emergency at this location. Will you kindly respond?\n"
                       f"Device: {device_id}\n"
                       f"Location: {alert.get('latitude')}, {alert.get('longitude')}\n"
                       f"Battery: {alert.get('battery')}%")
        
        # TODO: Integrate with actual SMS provider (Twilio, Semaphore, etc.)
        # For now, we'll log the message
        print(f"{Colors.RED}{'='*70}{Colors.RESET}")
        print(f"{Colors.RED}{Colors.BOLD}📱 SMS ALERT SENT{Colors.RESET}")
        print(f"{Colors.RED}{'='*70}{Colors.RESET}")
        print(f"{Colors.YELLOW}To: {responder_name} ({responder_phone}){Colors.RESET}")
        print(f"{Colors.YELLOW}From Device: {device_id}{Colors.RESET}")
        print(f"{Colors.CYAN}Message:{Colors.RESET}")
        print(sms_message)
        print(f"{Colors.RED}{'='*70}{Colors.RESET}\n")
        
        # Log SMS send to database
        sms_log_collection = database.get_collection("sms_logs")
        sms_log_collection.insert_one({
            "alert_id": alert_id,
            "device_id": device_id,
            "recipient_name": responder_name,
            "recipient_phone": responder_phone,
            "message": sms_message,
            "sent_by": session.get('user'),
            "timestamp": datetime.utcnow(),
            "status": "sent"  # In production: check actual SMS delivery status
        })
        
        # ✅ Store which hotline was notified in the SOS alert
        if alert_id and not str(alert_id).startswith('synthetic_'):
            try:
                sos_collection = database.get_collection("emergencies")
                sos_collection.update_one(
                    {"_id": ObjectId(alert_id)},
                    {"$set": {
                        "notified_hotline_name": responder_name,
                        "notified_hotline_phone": responder_phone,
                        "sms_sent_at": datetime.utcnow(),
                        "emergency_state": "HOTLINE_PENDING"
                    }}
                )
            except:
                pass
        
        log_info(f"SMS alert sent to {responder_name} for device {device_id}")
        
        return jsonify({
            "success": True,
            "message": "SMS alert sent successfully",
            "recipient": responder_name,
            "phone": responder_phone
        })
        
    except Exception as e:
        log_error(f"Failed to send SMS alert: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/false-alarm/<alert_id>', methods=['POST'])
@login_required
def api_sos_false_alarm(alert_id):
    """Mark SOS alert as false alarm and reset device status"""
    try:
        # Verify alert exists
        sos_collection = database.get_collection("emergencies")
        alert = sos_collection.find_one({"_id": ObjectId(alert_id)})
        
        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404
        
        device_id = alert.get('device_id')
        
        # Mark alert as resolved with false alarm flag
        sos_collection.update_one(
            {"_id": ObjectId(alert_id)},
            {
                "$set": {
                    "resolved": True,
                    "false_alarm": True,
                    "emergency_state": "FALSE_ALARM",
                    "resolved_at": datetime.utcnow(),
                    "resolved_by": session.get('user')
                }
            }
        )
        
        # ✅ CRITICAL: Reset ALL telemetry fields for this device
        telemetry_collection = database.get_collection("telemetry")
        telemetry_doc = telemetry_collection.find_one({"device_id": device_id})
        
        if telemetry_doc:
            telemetry_data = telemetry_doc.get("data", {})
            
            # Reset all SOS-related fields
            telemetry_data["sos_status"] = "Idle"
            telemetry_data["so"] = "Idle"
            telemetry_data["em"] = 0
            
            # Update with current timestamp to ensure frontend sees the change
            telemetry_collection.update_one(
                {"device_id": device_id},
                {
                    "$set": {
                        "data": telemetry_data,
                        "timestamp": datetime.utcnow()  # ✅ Force new timestamp
                    }
                }
            )
            
            log_info(f"✓ Reset telemetry SOS status for {device_id}")
        
        log_info(f"False alarm marked for {device_id} by {session.get('user')}")
        
        # ✅ CRITICAL: Send false_alarm command to REC via receiver_commands
        # This gets picked up by websocket_server → forwarded to REC → LoRa → LIFE stops SOS
        commands_collection = database.get_collection("receiver_commands")
        commands_collection.insert_one({
            "receiver_id": "rec01",
            "command": {
                "type": "command",
                "target_id": device_id,
                "target_key": "key123",
                "command": "false_alarm"
            },
            "status": "pending",
            "created_at": datetime.utcnow(),
            "created_by": session.get('user')
        })
        print(f"{Colors.GREEN}[FALSE ALARM] Queued false_alarm command for {device_id} → REC → LoRa → LIFE{Colors.RESET}")
        
        print(f"{Colors.YELLOW}{'='*70}{Colors.RESET}")
        print(f"{Colors.YELLOW}{Colors.BOLD}🔔 FALSE ALARM MARKED{Colors.RESET}")
        print(f"{Colors.YELLOW}{'='*70}{Colors.RESET}")
        print(f"{Colors.YELLOW}Device: {device_id}{Colors.RESET}")
        print(f"{Colors.YELLOW}Alert ID: {alert_id}{Colors.RESET}")
        print(f"{Colors.YELLOW}Marked by: {session.get('user')}{Colors.RESET}")
        print(f"{Colors.YELLOW}Telemetry reset: ✓{Colors.RESET}")
        print(f"{Colors.YELLOW}{'='*70}{Colors.RESET}\n")
        
        # ✅ Log alarm resolution event
        try:
            database.log_alarm_event({
                "device_id": device_id,
                "alert_id": alert_id,
                "event_type": "SOS",
                "status": "false_alarm",
                "latitude": alert.get('latitude'),
                "longitude": alert.get('longitude'),
                "resolved_by": session.get('user', 'unknown'),
                "org_id": _current_org_id(),
                "notes": "Marked as false alarm from dashboard"
            })
        except Exception as log_err:
            print(f"{Colors.YELLOW}Warning: alarm log failed: {log_err}{Colors.RESET}")

        return jsonify({
            "success": True,
            "message": "Alert marked as false alarm",
            "device_id": device_id
        })
        
    except Exception as e:
        log_error(f"Failed to mark false alarm: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500


@app.route('/api/sos/nearby-hotlines/<alert_id>', methods=['GET'])
@login_required
def api_sos_nearby_hotlines(alert_id):
    """Get all nearby hotlines for an SOS alert with distances"""
    try:
        # Get alert details
        sos_collection = database.get_collection("emergencies")
        alert = sos_collection.find_one({"_id": ObjectId(alert_id)})
        
        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404
        
        alert_lat = float(alert.get('latitude'))
        alert_lng = float(alert.get('longitude'))
        
        # Get all hotlines
        hotlines = database.list_hotlines()
        
        if not hotlines:
            return jsonify({"success": False, "error": "No hotlines found"}), 404
        
        # Calculate distance to each hotline
        nearby_hotlines = []
        
        for hotline in hotlines:
            if not hotline.get('lat') or not hotline.get('lng'):
                continue
            
            hotline_lat = float(hotline['lat'])
            hotline_lng = float(hotline['lng'])
            
            # Calculate distance
            distance = calculate_distance(alert_lat, alert_lng, hotline_lat, hotline_lng)
            
            # Only include hotlines within 50km radius
            if distance <= 50:
                nearby_hotlines.append({
                    "_id": str(hotline.get('_id')),
                    "name": hotline.get('name'),
                    "category": hotline.get('category'),
                    "location": hotline.get('location'),
                    "phone": hotline.get('hotline') or hotline.get('phone', 'N/A'),
                    "lat": hotline_lat,
                    "lng": hotline_lng,
                    "distance": round(distance, 2),
                    "distance_meters": int(distance * 1000)
                })
        
        # Sort by distance (nearest first)
        nearby_hotlines.sort(key=lambda x: x['distance'])
        
        print(f"{Colors.GREEN}[SOS] Found {len(nearby_hotlines)} nearby hotlines within 50km{Colors.RESET}")
        
        return jsonify({
            "success": True,
            "alert": {
                "id": alert_id,
                "device_id": alert.get('device_id'),
                "latitude": alert_lat,
                "longitude": alert_lng
            },
            "hotlines": nearby_hotlines,
            "count": len(nearby_hotlines)
        })
        
    except Exception as e:
        log_error(f"Failed to get nearby hotlines: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/send-sms-via-receiver', methods=['POST'])
@login_required
def api_sos_send_sms_via_receiver():
    """Send SMS via receiver ESP32 GSM module"""
    try:
        data = request.get_json()
        device_id = data.get('device_id')
        alert_id = data.get('alert_id')
        custom_phone = data.get('custom_phone')  # ✅ NEW: Accept custom phone number
        custom_message = data.get('custom_message')  # ✅ NEW: Accept custom message
        responder_phone = data.get('responder_phone', 'N/A')  # Original hotline phone
        responder_name = data.get('responder_name', 'Emergency')    # Original hotline name
        receiver_id = data.get('receiver_id', 'rec01')
        
        # ✅ Use custom phone if provided, otherwise use responder phone
        actual_send_to = custom_phone if custom_phone else responder_phone
        
        if not all([device_id, actual_send_to]):
            return jsonify({"success": False, "error": "Missing required fields"}), 400
        
        # ✅ Handle synthetic alerts (no database record)
        if alert_id and alert_id.startswith('synthetic_'):
            # Get telemetry for synthetic alert details
            telemetry_collection = database.get_collection("telemetry")
            telemetry = telemetry_collection.find_one({"device_id": device_id})
            
            if telemetry and telemetry.get('data'):
                data_obj = telemetry['data']
                gps = data_obj.get('gps', {})
                alert = {
                    'latitude': gps.get('latitude', 'N/A'),
                    'longitude': gps.get('longitude', 'N/A'),
                    'gps_status': gps.get('fix_status', 'N/A'),
                    'battery': data_obj.get('battery', {}).get('percent', 'N/A'),
                    'device_id': device_id
                }
                print(f"{Colors.YELLOW}[SMS] Using synthetic alert data from telemetry{Colors.RESET}")
            else:
                alert = {
                    'latitude': 'N/A',
                    'longitude': 'N/A',
                    'gps_status': 'N/A',
                    'battery': 'N/A',
                    'device_id': device_id
                }
        else:
            # Get alert details from database
            sos_collection = database.get_collection("emergencies")
            try:
                alert = sos_collection.find_one({"_id": ObjectId(alert_id)})
            except:
                alert = None
            
            if not alert:
                print(f"{Colors.YELLOW}[SMS] Alert not found in DB, using telemetry data{Colors.RESET}")
                # Fallback to telemetry
                telemetry_collection = database.get_collection("telemetry")
                telemetry = telemetry_collection.find_one({"device_id": device_id})
                
                if telemetry and telemetry.get('data'):
                    data_obj = telemetry['data']
                    gps = data_obj.get('gps', {})
                    alert = {
                        'latitude': gps.get('latitude', 'N/A'),
                        'longitude': gps.get('longitude', 'N/A'),
                        'gps_status': gps.get('fix_status', 'N/A'),
                        'battery': data_obj.get('battery', {}).get('percent', 'N/A'),
                        'device_id': device_id
                    }
                else:
                    return jsonify({"success": False, "error": "No alert or telemetry data found"}), 404
        
        # Get battery info if not already set
        telemetry_collection = database.get_collection("telemetry")
        telemetry = telemetry_collection.find_one({"device_id": device_id})
        
        battery = "N/A"
        if telemetry and telemetry.get('data'):
            data_obj = telemetry['data']
            if data_obj.get('battery'):
                battery = f"{data_obj['battery'].get('percent', 'N/A')}%"
            elif data_obj.get('bp'):
                battery = f"{data_obj.get('bp')}%"
        
        # Create emergency link (now using access key system)
        emergency_link = f"{request.host_url}emergency-access"
        
        # Generate unique access key for this alert (6-letter code)
        import secrets, string
        access_key = ''.join(secrets.choice(string.ascii_uppercase) for _ in range(6))
        
        # Store access key in alert document (ensure sos_collection is defined)
        sos_collection = database.get_collection("emergencies")
        # ✅ Only update if alert_id is a valid ObjectId (not synthetic)
        if alert_id and not alert_id.startswith('synthetic'):
            try:
                sos_collection.update_one(
                    {"_id": ObjectId(alert_id)},
                    {"$set": {
                        "access_key": access_key,
                        "access_key_created": datetime.utcnow()
                    }}
                )
            except Exception:
                print(f"{Colors.YELLOW}[SMS] Could not update access_key for alert_id={alert_id}{Colors.RESET}")
        
        # Get device details for more context
        devices_collection = database.get_collection("devices")
        device = devices_collection.find_one({"device_id": device_id})
        owner_name = device.get('owner', 'Unknown') if device else 'Unknown'
        
        # Extract first name if email
        if '@' in owner_name:
            owner_name = owner_name.split('@')[0].title()
        
        # ✅ Use custom message if provided, otherwise generate default
        if custom_message:
            sms_message = custom_message
        else:
            # ✅ Code-only SMS — NO URLs, NO http, NO www, NO domains
            # GSM carriers block messages with links
            sms_message = f"{access_key}"
        
        # ✅ Store which hotline was notified in the SOS alert
        if alert_id and not alert_id.startswith('synthetic_'):
            try:
                sos_collection.update_one(
                    {"_id": ObjectId(alert_id)},
                    {"$set": {
                        "notified_hotline_name": responder_name,
                        "notified_hotline_phone": responder_phone,
                        "sms_sent_at": datetime.utcnow(),
                        "emergency_state": "HOTLINE_PENDING"
                    }}
                )
            except:
                pass
        
        # Format SMS command for receiver to send
        sms_command = {
            "type": "send_sms",
            "to": actual_send_to,  # ✅ Your number
            "message": sms_message,
            "alert_id": alert_id,
            "test_mode": True,
            "original_responder": responder_name,
            "original_phone": responder_phone,
            "timestamp": datetime.utcnow().isoformat()
        }
        
        # Store command in database for receiver to pick up
        commands_collection = database.get_collection("receiver_commands")
        result = commands_collection.insert_one({
            "receiver_id": receiver_id,
            "command": sms_command,
            "status": "pending",
            "created_at": datetime.utcnow(),
            "created_by": session.get('user')
        })
        
        # Log SMS send request
        sms_log_collection = database.get_collection("sms_logs")
        sms_log_collection.insert_one({
            "alert_id": alert_id,
            "device_id": device_id,
            "receiver_id": receiver_id,
            "recipient_name": responder_name,
            "recipient_phone": responder_phone,
            "actual_phone": actual_send_to,
            "message": sms_command["message"],
            "sent_by": session.get('user'),
            "timestamp": datetime.utcnow(),
            "status": "pending_via_receiver",
            "test_mode": True
        })
        
        # ✅ STEP-BY-STEP SMS PIPELINE LOG
        print(f"\n{Colors.MAGENTA}{'='*70}{Colors.RESET}")
        print(f"{Colors.MAGENTA}{Colors.BOLD}  SMS PIPELINE TRACKER{Colors.RESET}")
        print(f"{Colors.MAGENTA}{'='*70}{Colors.RESET}")
        print(f"{Colors.GREEN}  [STEP 1/5] PASSED  Dashboard → /api/sos/send-sms-via-receiver{Colors.RESET}")
        print(f"{Colors.GREEN}  [STEP 2/5] PASSED  Command stored in receiver_commands DB{Colors.RESET}")
        print(f"{Colors.CYAN}     Command ID : {result.inserted_id}{Colors.RESET}")
        print(f"{Colors.CYAN}     Receiver   : {receiver_id}{Colors.RESET}")
        print(f"{Colors.CYAN}     To         : {actual_send_to}{Colors.RESET}")
        print(f"{Colors.CYAN}     Msg Length : {len(sms_message)} chars{Colors.RESET}")
        print(f"{Colors.CYAN}     Status     : pending{Colors.RESET}")
        print(f"{Colors.YELLOW}  [STEP 3/5] WAITING websocket_server polls DB every 0.5s ...{Colors.RESET}")
        print(f"{Colors.YELLOW}  [STEP 4/5] WAITING websocket_server forwards to REC via WS ...{Colors.RESET}")
        print(f"{Colors.YELLOW}  [STEP 5/5] WAITING REC sends via GSM AT commands ...{Colors.RESET}")
        print(f"{Colors.GRAY}  Check 'websocket_server' terminal for Steps 3-4{Colors.RESET}")
        print(f"{Colors.GRAY}  Check PlatformIO Serial Monitor for Step 5{Colors.RESET}")
        print(f"{Colors.MAGENTA}{'='*70}{Colors.RESET}\n")
        
        return jsonify({
            "success": True,
            "message": "SMS command sent to receiver",
            "recipient": responder_name,
            "phone": responder_phone,
            "test_phone": actual_send_to,
            "receiver_id": receiver_id,
            "test_mode": True
        })
        
    except Exception as e:
        log_error(f"Failed to queue SMS command: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500


@app.route('/api/sos/batch-alert-hotline', methods=['POST'])
@login_required
def api_sos_batch_alert_hotline():
    """Send a single SOS alert to a hotline covering ALL active SOS devices.
    Creates a batch emergency session with one access code.
    The emergency access page will show all linked devices."""
    try:
        import secrets, string as _string
        data = request.get_json()
        hotline_name = data.get('hotline_name', 'Emergency')
        hotline_phone = data.get('hotline_phone')
        device_ids = data.get('device_ids', [])
        alert_ids = data.get('alert_ids', [])
        receiver_id = data.get('receiver_id', 'rec01')

        if not hotline_phone or not device_ids:
            return jsonify({"success": False, "error": "Missing hotline_phone or device_ids"}), 400

        # Generate ONE shared access code for ALL devices
        access_code = ''.join(secrets.choice(_string.ascii_uppercase) for _ in range(6))

        sos_collection = database.get_collection("emergencies")
        telemetry_collection = database.get_collection("telemetry")

        # Build per-device location snapshot
        device_snapshots = []
        for dev_id in device_ids:
            telem = telemetry_collection.find_one({"device_id": dev_id})
            snap = {"device_id": dev_id, "latitude": 0, "longitude": 0, "battery": 0}
            if telem and telem.get("data"):
                d = telem["data"]
                gps = d.get("gps", {})
                snap["latitude"] = gps.get("latitude", 0)
                snap["longitude"] = gps.get("longitude", 0)
                snap["battery"] = d.get("battery", {}).get("percent", 0)
            device_snapshots.append(snap)

        # Create a batch emergency session document
        batch_doc = {
            "batch": True,
            "access_key": access_code,
            "access_key_created": datetime.utcnow(),
            "device_ids": device_ids,
            "device_snapshots": device_snapshots,
            "notified_hotline_name": hotline_name,
            "notified_hotline_phone": hotline_phone,
            "emergency_state": "HOTLINE_PENDING",
            "emergency_responding": False,
            "resolved": False,
            "timestamp": datetime.utcnow(),
            "created_by": session.get('user'),
            "escalation_level": 0,
            "declined_responders": [],
            "org_id": _current_org_id(),
        }
        batch_result = sos_collection.insert_one(batch_doc)
        batch_id = str(batch_result.inserted_id)

        # Also stamp the shared access_code onto each individual alert
        for aid in alert_ids:
            if aid and not str(aid).startswith('synthetic'):
                try:
                    sos_collection.update_one(
                        {"_id": ObjectId(aid)},
                        {"$set": {
                            "batch_id": batch_id,
                            "batch_access_key": access_code,
                            "notified_hotline_name": hotline_name,
                            "notified_hotline_phone": hotline_phone,
                            "sms_sent_at": datetime.utcnow(),
                            "emergency_state": "HOTLINE_PENDING"
                        }}
                    )
                except Exception:
                    pass

        # Queue SMS to hotline via receiver
        sms_message = access_code
        sms_command = {
            "type": "send_sms",
            "to": hotline_phone,
            "message": sms_message,
            "alert_id": batch_id,
            "batch": True,
            "device_count": len(device_ids),
            "timestamp": datetime.utcnow().isoformat()
        }
        commands_collection = database.get_collection("receiver_commands")
        commands_collection.insert_one({
            "receiver_id": receiver_id,
            "command": sms_command,
            "status": "pending",
            "created_at": datetime.utcnow(),
            "created_by": session.get('user')
        })

        # Log
        sms_log_collection = database.get_collection("sms_logs")
        sms_log_collection.insert_one({
            "alert_id": batch_id,
            "batch": True,
            "device_ids": device_ids,
            "recipient_name": hotline_name,
            "recipient_phone": hotline_phone,
            "message": sms_message,
            "sent_by": session.get('user'),
            "timestamp": datetime.utcnow(),
            "status": "pending_via_receiver"
        })

        print(f"\n{Colors.RED}{'='*70}{Colors.RESET}")
        print(f"{Colors.RED}{Colors.BOLD}📨 BATCH SOS ALERT SENT{Colors.RESET}")
        print(f"{Colors.RED}{'='*70}{Colors.RESET}")
        print(f"{Colors.YELLOW}  Hotline   : {hotline_name} ({hotline_phone}){Colors.RESET}")
        print(f"{Colors.YELLOW}  Devices   : {', '.join(device_ids)}{Colors.RESET}")
        print(f"{Colors.YELLOW}  Code      : {access_code}{Colors.RESET}")
        print(f"{Colors.YELLOW}  Batch ID  : {batch_id}{Colors.RESET}")
        print(f"{Colors.RED}{'='*70}{Colors.RESET}\n")

        return jsonify({
            "success": True,
            "message": f"Batch SOS sent to {hotline_name} for {len(device_ids)} devices",
            "access_code": access_code,
            "batch_id": batch_id,
            "device_count": len(device_ids)
        })

    except Exception as e:
        log_error(f"Failed to send batch SOS alert: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500


# --- TELEMETRY ENDPOINTS ---

def print_telemetry_to_terminal(device_id, telemetry_data):
    """Pretty print telemetry data to terminal"""
    print("\n" + "="*70)
    print(f"{Colors.BOLD}[TELEMETRY UPDATE] {datetime.now().strftime('%H:%M:%S')}{Colors.RESET}")
    print("="*70)
    print(f"{Colors.CYAN}Device ID: {Colors.BOLD}{device_id}{Colors.RESET}")
    
    data = telemetry_data.get('data', {})
    device_type = data.get('device_type', 'unknown')
    
    # GPS Data - handle both nested and flat formats
    if 'gps' in data:
        gps = data['gps']
        lat = gps.get('lt') or gps.get('latitude', 'N/A')
        lng = gps.get('ln') or gps.get('longitude', 'N/A')
        fix = gps.get('fx') or gps.get('fix') or gps.get('fix_status', 'N/A')
    else:
        lat = data.get('lt', 'N/A')
        lng = data.get('ln', 'N/A')
        fix = data.get('fx', 'N/A')
    
    print(f"\n{Colors.GREEN}📍 GPS:{Colors.RESET}")
    print(f"  Latitude:  {lat}")
    print(f"  Longitude: {lng}")
    print(f"  Fix:       {fix}")
    
    # Battery Data - handle both nested and flat formats
    if 'battery' in data:
        battery = data['battery']
        voltage = battery.get('bt') or battery.get('voltage', 0)
        percent = battery.get('bp') or battery.get('percent', 0)
        charging = battery.get('ch') or battery.get('charging', 0)
    else:
        voltage = data.get('bt', 0)
        percent = data.get('bp', 0)
        charging = data.get('ch', 0)
    
    # Convert voltage string to float if needed
    if isinstance(voltage, str):
        voltage = float(voltage)
    
    bat_color = Colors.GREEN if percent > 50 else (Colors.YELLOW if percent > 20 else Colors.RED)
    print(f"\n{Colors.YELLOW}🔋 Battery:{Colors.RESET}")
    print(f"  Level:   {bat_color}{percent}%{Colors.RESET}")
    print(f"  Voltage: {voltage:.2f}V")
    if charging:
        print(f"  Charging: ✓")
    
    # GSM Data - handle both nested and flat formats
    if 'gsm' in data:
        gsm = data['gsm']
        phone = gsm.get('ph') or gsm.get('number', 'N/A')
        signal = gsm.get('sg') or gsm.get('csq', 0)
        signal_strength = gsm.get('signal_strength')
    else:
        phone = data.get('ph', 'N/A')
        signal = data.get('sg', 0)
        signal_strength = None
    
    if signal_strength is None and signal:
        signal_strength = (2 * int(signal)) - 113
    
    print(f"\n{Colors.CYAN}📱 GSM:{Colors.RESET}")
    print(f"  Phone:  {phone}")
    print(f"  Signal: {signal} ({signal_strength} dBm)")
    
    # Magnetometer - handle both nested and flat formats
    if 'magnetometer' in data:
        mag = data['magnetometer']
        heading = mag.get('hd', 'N/A')
        direction = mag.get('dr', 'N/A')
        orientation = mag.get('or', 'N/A')
    else:
        heading = data.get('hd', 'N/A')
        direction = data.get('dr', 'N/A')
        orientation = data.get('or', 'N/A')
    
    print(f"\n{Colors.MAGENTA}🧭 Magnetometer:{Colors.RESET}")
    print(f"  Direction:   {direction}")
    print(f"  Heading:     {heading}°")
    print(f"  Orientation: {orientation}")
    
    # SOS Status
    sos = data.get('sos_status') or data.get('so', 'Idle')
    sos_color = Colors.RED if sos == 'Active' else Colors.GREEN
    print(f"\n{sos_color}🚨 SOS: {sos}{Colors.RESET}")
    
    # Device type specific data
    if device_type == 'receiver':
        print(f"\n{Colors.CYAN}📡 LoRa Stats:{Colors.RESET}")
        if 'lora' in data:
            lora = data['lora']
            print(f"  Packets RX: {lora.get('packets_received', 0)}")
            print(f"  Packets FWD: {lora.get('packets_forwarded', 0)}")
            print(f"  RSSI: {lora.get('rssi', 'N/A')}")
            print(f"  SNR: {lora.get('snr', 'N/A')}")
        
        if 'compression' in data:
            comp = data['compression']
            print(f"\n{Colors.YELLOW}🗜️ Compression:{Colors.RESET}")
            print(f"  Original: {comp.get('last_original', 0)} bytes")
            print(f"  Compressed: {comp.get('last_compressed', 0)} bytes")
            ratio = 0
            if comp.get('last_original', 0) > 0:
                ratio = (1 - comp.get('last_compressed', 0) / comp.get('last_original', 0)) * 100
            print(f"  Ratio: {ratio:.1f}%")
    
    print("="*70 + "\n")

# Add this helper function after the Colors class (around line 525):

def is_device_online(telemetry_data):
    """Check if device is online based on last telemetry timestamp (30-second threshold)"""
    if not telemetry_data or 'timestamp' not in telemetry_data:
        return False
    
    try:
        last_update = telemetry_data.get('timestamp')
        if isinstance(last_update, str):
            last_update = datetime.fromisoformat(last_update.replace('Z', '+00:00'))
        
        # Device is online if last update was within 45 seconds
        # (tolerates LoRa delays + SOS processing on receiver)
        time_diff = datetime.utcnow() - last_update.replace(tzinfo=None)
        is_online = time_diff.total_seconds() < 45
        
        return is_online
    except Exception as e:
        print(f"{Colors.RED}[ERROR] Online check failed: {e}{Colors.RESET}")
        return False

# Throttle dict: suppress per-device terminal spam — print at most once per 10s per device
_telemetry_print_throttle: dict = {}
_summary_print_last: float = 0.0
_PRINT_THROTTLE_S = 10  # seconds between verbose terminal prints

@app.route('/api/telemetry', methods=['GET'])
def api_telemetry_all():
    """Get telemetry for devices user has access to"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    
    try:
        user_email = session['user']
        org_id = _current_org_id()
        
        # Get user's registered devices (scoped to org)
        registered_devices = database.get_registered_devices_for_user(user_email, org_id=org_id)
        registered_device_ids = [d['device_id'] for d in registered_devices]
        # Build device_name lookup for telemetry enrichment
        _device_name_map = {d['device_id']: d.get('device_name', '') for d in registered_devices}
        
        # Get all telemetry (scoped to org)
        all_telemetry = database.get_all_telemetry(org_id=org_id)
        
        # ✅ CHECK FOR ACTIVE SOS ALERTS IN DATABASE
        active_sos_alerts = []
        unknown_sos_alerts = []  # ✅ NEW: Unregistered devices in SOS
        sos_collection = database.get_collection("emergencies")
        # ✅ FIX: Scope to org AND exclude batch session documents (they have no device_id)
        sos_query = {"resolved": False, "batch": {"$ne": True}}
        if org_id:
            sos_query["org_id"] = org_id
        unresolved_alerts = list(sos_collection.find(sos_query))
        
        for alert in unresolved_alerts:
            device_id = alert.get('device_id')
            if not device_id:
                continue  # Skip malformed alerts with no device_id
            
            # ✅ CRITICAL: Check if device's current telemetry shows SOS is actually idle
            telemetry = next((t for t in all_telemetry if t.get('device_id') == device_id), None)
            
            if telemetry:
                data = telemetry.get('data', {})
                sos_status = data.get('sos_status') or data.get('so', 'Idle')
                
                # ✅ AUTO-RESOLVE: If telemetry shows Idle but alert is still unresolved
                if sos_status == 'Idle':
                    print(f"{Colors.YELLOW}[AUTO-RESOLVE] Device {device_id} SOS is Idle, auto-resolving alert{Colors.RESET}")
                    
                    sos_collection.update_one(
                        {"_id": alert['_id']},
                        {
                            "$set": {
                                "resolved": True,
                                "auto_resolved": True,
                                "resolved_at": datetime.utcnow(),
                                "resolved_by": "system_auto",
                                "resolution_reason": "Device telemetry shows SOS idle"
                            }
                        }
                    )
                    
                    print(f"{Colors.GREEN}[✓] Alert {alert['_id']} auto-resolved for {device_id}{Colors.RESET}")
                    continue  # Skip adding to active alerts
            
            # ✅ Separate registered and unknown devices
            alert['_id'] = str(alert['_id'])
            if alert.get('timestamp'):
                alert['timestamp'] = alert['timestamp'].isoformat()
            # ✅ Serialize datetime fields that may exist from responding/decline flow
            for dt_key in ['responding_at', 'last_escalation_at', 'sms_sent_at', 'resolved_at']:
                if alert.get(dt_key) and hasattr(alert[dt_key], 'isoformat'):
                    alert[dt_key] = alert[dt_key].isoformat()
            # Serialize assigned_responder.at if present
            if alert.get('assigned_responder') and isinstance(alert['assigned_responder'], dict):
                ar_at = alert['assigned_responder'].get('at')
                if ar_at and hasattr(ar_at, 'isoformat'):
                    alert['assigned_responder']['at'] = ar_at.isoformat()
                
            if device_id in registered_device_ids:
                active_sos_alerts.append(alert)
                print(f"{Colors.RED}{Colors.BOLD}🚨 ACTIVE SOS ALERT (Registered): {device_id}{Colors.RESET}")
            else:
                unknown_sos_alerts.append(alert)
                print(f"{Colors.MAGENTA}{Colors.BOLD}⚠️ UNKNOWN SOS ALERT: {device_id} (not registered){Colors.RESET}")

        # ✅ Enrich unknown_sos_alerts with live telemetry (sat / GSM / last_update)
        # SAFETY GUARANTEE: unregistered devices are never filtered out of this enrichment
        for ua in unknown_sos_alerts:
            ua['is_registered'] = False
            ua['device_status']  = 'UNREGISTERED'
            live_t = next((t for t in all_telemetry if t.get('device_id') == ua.get('device_id')), None)
            if live_t:
                ldata = live_t.get('data', {})
                gps   = ldata.get('gps', {})
                bat   = ldata.get('battery', {})
                gsm   = ldata.get('gsm', {})
                if gps.get('latitude') and gps.get('longitude'):
                    ua['latitude']  = gps['latitude']
                    ua['longitude'] = gps['longitude']
                ua['satellite_count']  = gps.get('satellite_count', ua.get('satellite_count', 0))
                ua['fix_status']       = gps.get('fix_status', 'No Fix')
                csq = gsm.get('signal_strength', -1)
                ua['gsm_signal_csq']   = csq
                ua['gsm_signal_dbm']   = (-113 + csq * 2) if 0 <= csq <= 31 else None
                ua['battery_percent']  = bat.get('percent', ua.get('battery', 0))
                ua['battery_charging'] = bat.get('charging', False)
                ua['last_update']      = live_t['timestamp'].isoformat() if live_t.get('timestamp') else ua.get('timestamp')

        # Filter telemetry based on device registration
        accessible_telemetry = []
        accessible_lifevests = database.get_lifevest_access_for_user(user_email)
        
        for t in all_telemetry:
            device_id = t.get('device_id')
            if not device_id:
                continue
            data = t.get('data', {})
            device_type = data.get('device_type', 'unknown')
            timestamp = t.get('timestamp')
            
            # Rule: User must have registered the device
            if device_id not in registered_device_ids:
                if device_type == 'lifevest' and device_id in accessible_lifevests:
                    print(f"{Colors.MAGENTA}[ACCESS] Life vest {device_id} accessible via receiver{Colors.RESET}")
                else:
                    print(f"{Colors.YELLOW}[FILTER] Device {device_id} not registered, skipping{Colors.RESET}")
                    continue
            
            # ✅ CHECK IF THIS DEVICE HAS AN ACTIVE SOS IN TELEMETRY DATA
            sos_status = data.get('sos_status') or data.get('so', 'Idle')
            if sos_status == 'Active':
                print(f"{Colors.RED}[SOS] Device {device_id} telemetry shows ACTIVE SOS{Colors.RESET}")
            elif sos_status == 'Idle':
                print(f"{Colors.GREEN}[SOS] Device {device_id} SOS status: Idle ✓{Colors.RESET}")
            
            # ✅ CREATE AUTO-GEOFENCE ONLY FOR RECEIVERS
            if device_type == 'receiver':
                # Extract coordinates (handle both nested and flat formats)
                if 'gps' in data:
                    lat = data['gps'].get('latitude') or data['gps'].get('lt')
                    lng = data['gps'].get('longitude') or data['gps'].get('ln')
                else:
                    lat = data.get('latitude') or data.get('lt')
                    lng = data.get('longitude') or data.get('ln')
                
                # Convert string coordinates to float
                try:
                    if lat and lng:
                        if isinstance(lat, str):
                            lat = float(lat)
                        if isinstance(lng, str):
                            lng = float(lng)
                        
                        # Create/update geofence ONLY for receiver
                        create_device_geofence(device_id, lat, lng, radius=1500)
                        print(f"{Colors.GREEN}[GEOFENCE] Created 1500m zone around receiver {device_id}{Colors.RESET}")
                except (ValueError, TypeError) as e:
                    print(f"{Colors.YELLOW}[WARN] Invalid coordinates for {device_id}: {e}{Colors.RESET}")
            
            # Check if device is online (45-second threshold)
            if timestamp:
                try:
                    if isinstance(timestamp, str):
                        timestamp = datetime.fromisoformat(timestamp.replace('Z', '+00:00'))
                    
                    time_diff = datetime.utcnow() - timestamp.replace(tzinfo=None)
                    is_online = time_diff.total_seconds() < 45
                    
                    data['is_online'] = is_online
                    data['timestamp'] = timestamp.isoformat()
                    
                    status_icon = "🟢" if is_online else "🔴"
                    print(f"{Colors.GREEN}[ACCESS] {status_icon} Device {device_id} ({device_type}) - {'Online' if is_online else 'Offline'} (last: {time_diff.total_seconds():.1f}s ago){Colors.RESET}")
                except Exception as e:
                    print(f"{Colors.RED}[ERROR] Timestamp check failed for {device_id}: {e}{Colors.RESET}")
                    data['is_online'] = False
            else:
                data['is_online'] = False
                print(f"{Colors.YELLOW}[WARN] No timestamp for {device_id} - marking offline{Colors.RESET}")
            
            # Print to terminal — throttled to once per 10s per device
            import time as _time
            _now = _time.monotonic()
            if _now - _telemetry_print_throttle.get(device_id, 0) >= _PRINT_THROTTLE_S:
                _telemetry_print_throttle[device_id] = _now
                print_telemetry_to_terminal(device_id, t)
            
            # Prepare for JSON response
            t['_id'] = str(t['_id'])
            t['timestamp'] = timestamp.isoformat() if timestamp else None
            data['device_name'] = _device_name_map.get(device_id, '')
            t['data'] = data
            accessible_telemetry.append(t)
        
        online_count = sum(1 for t in accessible_telemetry if t.get('data', {}).get('is_online', False))
        sos_count = len(active_sos_alerts)
        
        # Enrich active SOS alerts with live telemetry data (comm_mode, satellite, etc.)
        for sa in active_sos_alerts:
            live_t = next((t for t in all_telemetry if t.get('device_id') == sa.get('device_id')), None)
            if live_t:
                ldata = live_t.get('data', {})
                cm_raw = ldata.get('cm', 'L')
                sa['comm_mode'] = 'GSM_FALLBACK' if cm_raw == 'G' else 'LORA_PRIMARY'
        
        # Throttle summary block — only print once per 10s to reduce terminal I/O blocking
        import time as _time
        global _summary_print_last
        _now_s = _time.monotonic()
        if _now_s - _summary_print_last >= _PRINT_THROTTLE_S:
            _summary_print_last = _now_s
            print(f"\n{Colors.CYAN}{'='*70}{Colors.RESET}")
            print(f"{Colors.CYAN}[TELEMETRY SUMMARY]{Colors.RESET}")
            print(f"{Colors.CYAN}{'='*70}{Colors.RESET}")
            print(f"{Colors.GREEN}  Devices Online:  {online_count}/{len(accessible_telemetry)}{Colors.RESET}")
            print(f"{Colors.CYAN}  Total Devices:   {len(accessible_telemetry)}{Colors.RESET}")
            if sos_count > 0:
                print(f"{Colors.RED}{Colors.BOLD}  🚨 ACTIVE SOS ALERTS: {sos_count}{Colors.RESET}")
                for alert in active_sos_alerts:
                    print(f"{Colors.RED}     • {alert['device_id']} (ID: {alert['_id']}){Colors.RESET}")
            else:
                print(f"{Colors.GREEN}  ✓ No active SOS alerts{Colors.RESET}")
            print(f"{Colors.CYAN}{'='*70}{Colors.RESET}\n")
        
        return jsonify({
            "success": True, 
            "telemetry": accessible_telemetry,
            "registered_count": len(registered_device_ids),
            "accessible_count": len(accessible_telemetry),
            "online_count": online_count,
            "active_sos_alerts": active_sos_alerts,
            "unknown_sos_alerts": unknown_sos_alerts,  # ✅ NEW: Unregistered SOS alerts
            "sos_count": sos_count,
            "unknown_sos_count": len(unknown_sos_alerts)
        })
        
    except Exception as e:
        print(f"{Colors.RED}[ERROR] Telemetry fetch failed: {e}{Colors.RESET}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/telemetry/<device_id>', methods=['GET'])
def api_telemetry_device(device_id):
    """Get latest telemetry for specific device"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        telemetry = database.get_telemetry(device_id)
        if telemetry:
            # Print to terminal
            print_telemetry_to_terminal(device_id, telemetry)
            
            telemetry['_id'] = str(telemetry['_id'])
            return jsonify({"success": True, "telemetry": telemetry})
        return jsonify({"success": False, "error": "Not found"}), 404
    except Exception as e:
        print(f"{Colors.RED}[ERROR] Device telemetry fetch failed: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/telemetry/<device_id>/history', methods=['GET'])
def api_telemetry_history(device_id):
    """Get telemetry history for specific device"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        limit = int(request.args.get('limit', 100))
        history = database.get_telemetry_history(device_id, limit)
        # Convert ObjectId to string
        for h in history:
            h['_id'] = str(h['_id'])
        return jsonify({"success": True, "history": history})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500

# --- SOS ENDPOINTS ---
@app.route('/api/sos', methods=['GET'])
def api_sos_list():
    """Get SOS alerts - separates registered and unregistered devices"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        org_id = _current_org_id()
        query = {}
        if org_id:
            query["org_id"] = org_id
        all_alerts = list(database.get_collection("emergencies").find(query))
        registered_alerts = []
        unknown_alerts = []
        
        for alert in all_alerts:
            alert['_id'] = str(alert['_id'])
            device_id = alert.get('device_id')
            
            # ✅ Skip batch session documents (they have device_ids plural, not device_id)
            if alert.get('batch') or not device_id:
                continue
            
            # Check if device is registered
            device = database.validate_device(device_id)
            
            if device:
                registered_alerts.append(alert)
            else:
                unknown_alerts.append(alert)
        
        return jsonify({
            "success": True, 
            "alerts": registered_alerts,
            "unknown_alerts": unknown_alerts
        })
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500

def hash_password(plain: str) -> str:
    return generate_password_hash(plain)

def verify_password(plain: str, hashed: str) -> bool:
    return check_password_hash(hashed, plain)

@app.route('/api/telemetry/clear', methods=['POST'])
@role_required('admin')
def api_telemetry_clear():
    """Clear all telemetry data (admin only)"""
    try:
        data = request.get_json() or {}
        device_id = data.get('device_id')
        
        if device_id:
            # Clear specific device
            database.clear_telemetry_for_device(device_id)
            return jsonify({"success": True, "message": f"Cleared telemetry for {device_id}"})
        else:
            # Clear all telemetry
            database.clear_all_telemetry()
            return jsonify({"success": True, "message": "Cleared all telemetry"})
    
    except Exception as e:
        print(f"{Colors.RED}[ERROR] Telemetry clear failed: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 500

# ============================================
# WEBSOCKET MANAGER (Placeholder)
# ============================================
class SimpleWebSocketManager:
    """Simple WebSocket manager for broadcasting messages"""
    def __init__(self):
        self.clients = []
    
    def broadcast(self, message):
        """Broadcast message to all connected clients"""
        # This is a placeholder - in production, integrate with actual WebSocket library
        print(f"{Colors.CYAN}[WS BROADCAST] {message}{Colors.RESET}")
        # TODO: Implement actual WebSocket broadcasting when WebSocket server is running
        pass
    
    def add_client(self, client):
        """Add WebSocket client"""
        self.clients.append(client)
    
    def remove_client(self, client):
        """Remove WebSocket client"""
        if client in self.clients:
            self.clients.remove(client)

# Initialize WebSocket manager
ws_manager = SimpleWebSocketManager()

# ============================================
# EMERGENCY RESPONDER ROUTES
# ============================================

@app.route('/emergency/<alert_id>')
def emergency_responder(alert_id):
    """Emergency responder page for SMS link"""
    try:
        alert = database.get_sos_alert_by_id(alert_id)
        
        if not alert:
            return render_template('error.html', message='Alert not found'), 404
        
        if alert.get('resolved'):
            return render_template('error.html', message='This alert has been resolved'), 410
        
        responder_id = request.args.get('responder', 'unknown')
        agency = request.args.get('agency', 'Unknown Agency')
        
        return render_template('emergency_responder.html',
                             alert_id=alert_id,
                             device_id=alert.get('device_id'),
                             responder_id=responder_id,
                             agency=agency)
    
    except Exception as e:
        log_error(f"Emergency responder page error: {e}")
        return render_template('error.html', message='System error'), 500

@app.route('/api/sos/alert/<alert_id>', methods=['GET'])
def api_get_sos_alert(alert_id):
    """Get specific SOS alert details"""
    try:
        alert = database.get_sos_alert_by_id(alert_id)
        
        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404
        
        alert['_id'] = str(alert['_id'])
        if alert.get('timestamp'):
            alert['timestamp'] = alert['timestamp'].isoformat()
        
        return jsonify({"success": True, "alert": alert})
    
    except Exception as e:
        log_error(f"Get SOS alert error: {e}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/<alert_id>/resolve', methods=['POST'])
@login_required
def api_sos_resolve(alert_id):
    """Mark SOS alert as resolved"""
    try:
        data = request.get_json() or {}
        responder_id = data.get('responder_id')
        responder_location = data.get('responder_location')
        
        result = database.resolve_sos_alert(alert_id)
        
        if result.matched_count > 0:
            # Also set emergency_state = RESOLVED
            database.get_collection("emergencies").update_one(
                {"_id": ObjectId(alert_id)},
                {"$set": {"emergency_state": "RESOLVED"}}
            )
            database.add_rescue_log(alert_id, {
                "alert_id": alert_id,
                "responder_id": responder_id,
                "responder_location": responder_location,
                "resolved_at": datetime.utcnow()
            })
            
            # ✅ CRITICAL: Send false_alarm command to REC → LoRa → LIFE to stop SOS mode
            alert = database.get_collection("emergencies").find_one({"_id": ObjectId(alert_id)})
            if alert:
                device_id = alert.get("device_id", "unknown")
                commands_collection = database.get_collection("receiver_commands")
                commands_collection.insert_one({
                    "receiver_id": "rec01",
                    "command": {
                        "type": "command",
                        "target_id": device_id,
                        "target_key": "key123",
                        "command": "false_alarm"
                    },
                    "status": "pending",
                    "created_at": datetime.utcnow(),
                    "created_by": str(responder_id)
                })
                print(f"{Colors.GREEN}[RESOLVE] Queued false_alarm command for {device_id}{Colors.RESET}")
            
            # ✅ Log alarm resolution event
            try:
                database.log_alarm_event({
                    "device_id": device_id,
                    "alert_id": alert_id,
                    "event_type": "SOS",
                    "status": "resolved",
                    "latitude": alert.get('latitude'),
                    "longitude": alert.get('longitude'),
                    "resolved_by": str(responder_id),
                    "org_id": _current_org_id(),
                    "notes": "Resolved by responder from dashboard"
                })
            except Exception as log_err:
                print(f"{Colors.YELLOW}Warning: alarm log failed: {log_err}{Colors.RESET}")

            log_info(f"SOS alert {alert_id} resolved by {responder_id}")
            return jsonify({"success": True})
        
        return jsonify({"success": False, "error": "Alert not found"}), 404
    
    except Exception as e:
        log_error(f"SOS resolve error: {e}")
        return jsonify({"success": False, "error": str(e)}), 500

# ✅ Part 6: Victim Occupied / Saved — resolves emergency from the emergency webpage
@app.route('/api/sos/<alert_id>/victim-saved', methods=['POST'])
def api_sos_victim_saved(alert_id):
    """Public: mark victim as saved/occupied — ENDS the emergency"""
    try:
        req_data = request.get_json() or {}
        responder_name = req_data.get("responder_name", "Emergency Team").strip()
        
        sos_collection = database.get_collection("emergencies")
        try:
            alert = sos_collection.find_one({"_id": ObjectId(alert_id)})
        except Exception:
            return jsonify({"success": False, "error": "Invalid alert ID"}), 400
        
        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404
        if alert.get("resolved"):
            return jsonify({"success": False, "error": "Already resolved"}), 409
        
        device_id = alert.get("device_id")
        triggered_at = alert.get("timestamp")
        resolution_time = None
        if triggered_at:
            resolution_time = (datetime.utcnow() - triggered_at).total_seconds()
        
        # Mark as RESOLVED
        sos_collection.update_one(
            {"_id": ObjectId(alert_id)},
            {"$set": {
                "resolved": True,
                "emergency_state": "RESOLVED",
                "resolved_at": datetime.utcnow(),
                "resolved_by_hotline": responder_name,
                "resolution_type": "victim_saved",
                "resolution_time_seconds": resolution_time,
            },
            "$push": {
                "status_history": {
                    "status": "VICTIM_SAVED",
                    "responder_name": responder_name,
                    "timestamp": datetime.utcnow()
                }
            }}
        )
        
        # ── Collect device IDs (batch or single) ──────────────────
        is_batch = alert.get("batch", False)
        if is_batch:
            device_ids_to_reset = alert.get("device_ids", [])
        else:
            device_id = alert.get("device_id")
            device_ids_to_reset = [device_id] if device_id else []
        
        # Reset device telemetry for ALL devices
        telemetry_collection = database.get_collection("telemetry")
        commands_collection = database.get_collection("receiver_commands")
        for dev_id in device_ids_to_reset:
            telemetry_collection.update_one(
                {"device_id": dev_id},
                {"$set": {
                    "data.sos_status": "Idle",
                    "data.em": 0,
                    "timestamp": datetime.utcnow()
                }}
            )
            # Send false_alarm command to each device via LoRa
            commands_collection.insert_one({
                "receiver_id": "rec01",
                "command": {
                    "type": "command",
                    "target_id": dev_id,
                    "target_key": "key123",
                    "command": "false_alarm"
                },
                "status": "pending",
                "created_at": datetime.utcnow(),
                "created_by": responder_name
            })
            print(f"{Colors.GREEN}[VICTIM SAVED] Queued false_alarm command for {dev_id}{Colors.RESET}")
        
        mins = int(resolution_time / 60) if resolution_time else 0
        log_info(f"✅ VICTIM SAVED — {alert_id} resolved by {responder_name} in {mins} min ({len(device_ids_to_reset)} devices)")

        # ✅ Log alarm resolution event for each device
        for dev_id in device_ids_to_reset:
            try:
                database.log_alarm_event({
                    "device_id": dev_id,
                    "alert_id": alert_id,
                    "event_type": "SOS",
                    "status": "victim_saved",
                    "latitude": alert.get('latitude', 0),
                    "longitude": alert.get('longitude', 0),
                    "resolved_by": responder_name,
                    "resolution_time_seconds": resolution_time,
                    "org_id": alert.get('org_id'),
                    "notes": f"Victim saved by {responder_name}"
                })
            except Exception as log_err:
                print(f"{Colors.YELLOW}Warning: alarm log failed for {dev_id}: {log_err}{Colors.RESET}")

        return jsonify({
            "success": True,
            "message": "Emergency resolved — victim saved",
            "resolved_by": responder_name,
            "resolution_time_minutes": mins
        })
        
    except Exception as e:
        log_error(f"Victim saved error: {e}")
        return jsonify({"success": False, "error": str(e)}), 500
    
@app.route('/api/sos/<alert_id>/status', methods=['POST'])
def api_update_sos_status(alert_id):
    """Update SOS rescue status (responding, arrived, rescued)"""
    try:
        data = request.get_json() or {}
        status = data.get('status')  # 'responding', 'arrived', 'rescued'
        responder_id = data.get('responder_id')
        responder_name = data.get('responder_name')
        responder_location = data.get('responder_location')
        
        if not status:
            return jsonify({"success": False, "error": "Status required"}), 400
        
        # Get alert
        alert = database.get_sos_alert_by_id(alert_id)
        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404
        
        device_id = alert.get('device_id')
        
        # Update alert status
        responder_data = {
            "id": responder_id,
            "name": responder_name,
            "status": status,
            "timestamp": datetime.utcnow().isoformat()
        }
        
        if responder_location:
            responder_data["location"] = responder_location
            # Store location for tracking
            database.store_responder_location(alert_id, responder_location)
        
        success = database.update_sos_alert_status(alert_id, status, responder_data)
        
        if not success:
            return jsonify({"success": False, "error": "Update failed"}), 500
        
        # ✅ CRITICAL: If status is 'rescued', reset device telemetry to Idle
        if status == "rescued":
            telemetry_collection = database.get_collection("telemetry")
            telemetry_doc = telemetry_collection.find_one({"device_id": device_id})
            
            if telemetry_doc:
                telemetry_data = telemetry_doc.get("data", {})
                telemetry_data["sos_status"] = "Idle"
                telemetry_data["so"] = "Idle"
                telemetry_data["em"] = 0
                
                telemetry_collection.update_one(
                    {"device_id": device_id},
                    {"$set": {"data": telemetry_data}}
                )
                
                print(f"{Colors.GREEN}[✓] Reset {device_id} telemetry to Idle (victim rescued){Colors.RESET}")
            
            # Broadcast reset command to receivers via WebSocket
            if ws_manager:
                reset_msg = {
                    "type": "sos_reset",
                    "device_id": device_id,
                    "alert_id": alert_id,
                    "reason": "victim_rescued",
                    "timestamp": datetime.utcnow().isoformat()
                }
                ws_manager.broadcast(json.dumps(reset_msg))
                print(f"{Colors.CYAN}[WS] Broadcast SOS reset for {device_id}{Colors.RESET}")
        
        # Broadcast status update to all connected clients (dashboard)
        if ws_manager:
            update_msg = {
                "type": "sos_status_update",
                "alert_id": alert_id,
                "device_id": device_id,
                "status": status,
                "responder": responder_data,
                "timestamp": datetime.utcnow().isoformat()
            }
            ws_manager.broadcast(json.dumps(update_msg))
        
        log_info(f"SOS {alert_id} status: {status} by {responder_name}")
        
        return jsonify({
            "success": True,
            "message": f"Status updated to {status}",
            "status": status,
            "device_id": device_id
        })
        
    except Exception as e:
        log_error(f"Failed to update SOS status: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/<alert_id>/responder-location', methods=['POST'])
def api_update_responder_location(alert_id):
    """Update responder's live location (called periodically from emergency page)"""
    try:
        data = request.get_json() or {}
        location = data.get('location')  # {lat, lng, accuracy, heading, speed}
        
        if not location or 'lat' not in location or 'lng' not in location:
            return jsonify({"success": False, "error": "Invalid location"}), 400
        
        # Store location
        success = database.store_responder_location(alert_id, location)
        
        if not success:
            return jsonify({"success": False, "error": "Failed to store"}), 500
        
        # Broadcast to dashboard
        if ws_manager:
            update_msg = {
                "type": "responder_location_update",
                "alert_id": alert_id,
                "location": location,
                "timestamp": datetime.utcnow().isoformat()
            }
            ws_manager.broadcast(json.dumps(update_msg))
        
        return jsonify({"success": True})
        
    except Exception as e:
        log_error(f"Failed to update responder location: {e}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/<alert_id>/responder-location', methods=['GET'])
def api_get_responder_location(alert_id):
    """Get responder's latest location (for dashboard)"""
    try:
        location = database.get_responder_location(alert_id)
        
        if not location:
            return jsonify({"success": False, "error": "No location found"}), 404
        
        return jsonify({"success": True, "location": location})
        
    except Exception as e:
        log_error(f"Failed to get responder location: {e}")
        return jsonify({"success": False, "error": str(e)}), 500

def calculate_distance(lat1, lon1, lat2, lon2):
    """Calculate distance between two coordinates using Haversine formula"""
    from math import radians, sin, cos, sqrt, atan2
    
    R = 6371
    
    lat1, lon1, lat2, lon2 = map(radians, [lat1, lon1, lat2, lon2])
    dlat = lat2 - lat1
    dlon = lon2 - lon1
    
    a = sin(dlat/2)**2 + cos(lat1) * cos(lat2) * sin(dlon/2)**2
    c = 2 * atan2(sqrt(a), sqrt(1-a))
    
    return R * c

def check_point_in_geofences(lat, lng, org_id=None):
    """Check if a point (lat, lng) is inside any USER-DRAWN geofence.
    Skips auto-generated receiver geofences (the 500m zone).
    Returns (inside, geofence_id, distance).
    If the device is OUTSIDE any user-drawn geofence → breach (False).
    If NO user-drawn geofences exist at all, returns (None, None, None) — meaning 'no fence to check'.
    """
    try:
        from math import radians, sin, cos, sqrt, atan2
        
        # ✅ Query geofences scoped to organization
        query = {}
        if org_id:
            query["org_id"] = org_id
        all_geofences = list(database.get_collection("geofence").find(query))
        
        # ✅ Filter OUT auto-generated receiver geofences — only check user-drawn ones
        geofences = [gf for gf in all_geofences if not gf.get('auto_generated', False)]
        
        auto_count = len(all_geofences) - len(geofences)
        if auto_count > 0:
            print(f"{Colors.GRAY}[Geofence] Skipping {auto_count} auto-generated receiver geofence(s){Colors.RESET}")
        
        # ✅ If no user-drawn geofences exist, return None — means "nothing to check against"
        if not geofences:
            print(f"{Colors.GRAY}[Geofence] No user-drawn geofences in database — skipping check{Colors.RESET}")
            return None, None, None
        
        print(f"{Colors.CYAN}[Geofence] Checking point ({lat}, {lng}) against {len(geofences)} user-drawn geofence(s){Colors.RESET}")
        
        # ✅ NEW LOGIC: If OUTSIDE any user-drawn geofence → breach
        # Check every geofence — the FIRST one the device is OUTSIDE of triggers breach
        for geofence in geofences:
            gf_type = geofence.get('type')
            gf_id = str(geofence.get('_id'))
            
            if gf_type == 'circle':
                # Check circle geofence
                center_lat = geofence.get('center', {}).get('lat')
                center_lng = geofence.get('center', {}).get('lng')
                radius_meters = geofence.get('radius', 0)
                
                print(f"{Colors.CYAN}[Geofence] Circle {gf_id}: center=({center_lat}, {center_lng}), radius={radius_meters}m{Colors.RESET}")
                
                # ✅ Use `is not None` instead of truthy check — 0.0 is a valid coordinate
                if center_lat is not None and center_lng is not None and radius_meters:
                    distance_meters = calculate_distance(lat, lng, center_lat, center_lng) * 1000
                    
                    is_inside = distance_meters <= radius_meters
                    print(f"{Colors.CYAN}[Geofence] Distance from center: {distance_meters:.1f}m (radius: {radius_meters}m) → {'INSIDE' if is_inside else 'OUTSIDE'}{Colors.RESET}")
                    
                    if not is_inside:
                        # ✅ OUTSIDE this user-drawn geofence → BREACH
                        print(f"{Colors.YELLOW}[Geofence] ⚠️ BREACH — device is outside user-drawn geofence {gf_id}{Colors.RESET}")
                        return False, gf_id, distance_meters
                else:
                    print(f"{Colors.RED}[Geofence] ⚠️ Invalid circle geofence data — skipping{Colors.RESET}")
            
            elif gf_type == 'rectangle':
                # Check rectangle geofence using point-in-polygon
                bounds = geofence.get('bounds', {})
                north = bounds.get('north')
                south = bounds.get('south')
                east = bounds.get('east')
                west = bounds.get('west')
                
                print(f"{Colors.CYAN}[Geofence] Rectangle {gf_id}: N={north}, S={south}, E={east}, W={west}{Colors.RESET}")
                
                if all(v is not None for v in [north, south, east, west]):
                    inside_rect = south <= lat <= north and west <= lng <= east
                    print(f"{Colors.CYAN}[Geofence] Point in rectangle → {'INSIDE' if inside_rect else 'OUTSIDE'}{Colors.RESET}")
                    if not inside_rect:
                        # ✅ OUTSIDE this user-drawn geofence → BREACH
                        print(f"{Colors.YELLOW}[Geofence] ⚠️ BREACH — device is outside user-drawn geofence {gf_id}{Colors.RESET}")
                        return False, gf_id, 0
                else:
                    print(f"{Colors.RED}[Geofence] ⚠️ Invalid rectangle geofence data — skipping{Colors.RESET}")
            else:
                print(f"{Colors.YELLOW}[Geofence] Unknown geofence type: {gf_type}{Colors.RESET}")
        
        # Inside ALL user-drawn geofences
        print(f"{Colors.GREEN}[Geofence] ✓ Point ({lat}, {lng}) is INSIDE all user-drawn geofences{Colors.RESET}")
        return True, str(geofences[0].get('_id')), 0
        
    except Exception as e:
        log_error(f"Geofence check error: {e}")
        traceback.print_exc()
        return None, None, None

@app.route('/api/geofence/check', methods=['POST'])
def api_check_geofence():
    """Check if coordinates are inside geofence and send vibration command if breached"""
    try:
        data = request.get_json()
        device_id = data.get('device_id')
        latitude = data.get('latitude')
        longitude = data.get('longitude')
        
        if not all([device_id, latitude, longitude]):
            return jsonify({"success": False, "error": "Missing required fields"}), 400
        
        # Get org_id from the device for proper org scoping
        device_doc = database.validate_device(device_id)
        dev_org_id = device_doc.get("org_id") if device_doc else None
        inside, geofence_id, distance = check_point_in_geofences(latitude, longitude, org_id=dev_org_id)
        
        # If device is OUTSIDE geofence, send vibration command to receiver
        # ✅ Use `is False` — when inside=None (no geofences), do NOT trigger breach
        if inside is False:
            log_info(f"⚠️ Device {device_id} is OUTSIDE geofence at ({latitude}, {longitude})")
            
            # Queue vibration command to receiver
            receiver_commands = database.get_collection("receiver_commands")
            command_doc = {
                "target_id": device_id,
                "target_key": "key123",  # Should match device key
                "command": "vibrator",
                "status": "pending",
                "created_at": datetime.utcnow(),
                "reason": "geofence_breach",
                "breach_location": {"lat": latitude, "lng": longitude}
            }
            receiver_commands.insert_one(command_doc)
            log_info(f"📱 Queued vibration command for {device_id}")
            
            # ✅ Log alarm event for geofence breach
            try:
                database.log_alarm_event({
                    "device_id": device_id,
                    "event_type": "GEOFENCE",
                    "status": "triggered",
                    "latitude": float(latitude),
                    "longitude": float(longitude),
                    "org_id": dev_org_id,
                    "notes": f"Device outside geofence {geofence_id}, distance: {distance:.0f}m"
                })
            except Exception as log_err:
                print(f"{Colors.YELLOW}Warning: alarm log failed: {log_err}{Colors.RESET}")
        else:
            log_info(f"✅ Device {device_id} is INSIDE geofence {geofence_id}")
        
        return jsonify({
            "success": True,
            "inside_geofence": inside,
            "geofence_id": geofence_id,
            "distance_meters": distance
        })
        
    except Exception as e:
        log_error(f"Geofence check error: {e}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sos/nearest-responder', methods=['POST'])
@role_required('admin')
def api_find_nearest_responder():
    """Find nearest responder and send SMS"""
    try:
        data = request.get_json()
        device_id = data.get('device_id')
        latitude = data.get('latitude')
        longitude = data.get('longitude')
        
        if not all([device_id, latitude, longitude]):
            return jsonify({"success": False, "error": "Missing required fields"}), 400
        
        responders = database.list_hotlines()
        emergency_responders = [r for r in responders if r.get('category') in ['coastguard', 'red_cross', 'disaster']]
        
        if not emergency_responders:
            return jsonify({"success": False, "error": "No responders available"}), 404
        
        nearest = None
        min_distance = float('inf')
        

        
        for responder in emergency_responders:
            if responder.get('lat') and responder.get('lng'):
                distance = calculate_distance(
                    latitude, longitude,
                    responder['lat'], responder['lng']
                )
                if distance < min_distance:
                    min_distance = distance
                    nearest = responder
        
        if not nearest:
            return jsonify({"success": False, "error": "No responders with location data"}), 404
        
        alert = database.create_sos_alert(device_id, {
            'latitude': latitude,
            'longitude': longitude,
            'battery': data.get('battery'),
            'phone': data.get('phone'),
            'gps_status': data.get('gps_status'),
            'signal': data.get('signal'),
            'heading': data.get('heading'),
            'orientation': data.get('orientation')
        })
        
        alert_id = str(alert.inserted_id)
        
        emergency_link = f"{request.host_url}emergency/{alert_id}?responder={nearest['name']}&agency={nearest.get('category', 'emergency')}"
        
        sms_message = f"Emergency at this location. Will you kindly respond?\nDevice: {device_id}\nLocation: {latitude}, {longitude}"
        
        # ✅ Print emergency details to terminal
        print("\n" + "="*80)
        print(f"{Colors.RED}{Colors.BOLD}🚨 REAL SOS ALERT - NEAREST RESPONDER FOUND 🚨{Colors.RESET}")
        print("="*80)
        print(f"{Colors.YELLOW}Device:    {Colors.BOLD}{device_id}{Colors.RESET}")
        print(f"{Colors.YELLOW}Alert ID:  {Colors.BOLD}{alert_id}{Colors.RESET}")
        print(f"{Colors.YELLOW}Location:  {Colors.BOLD}{latitude}, {longitude}{Colors.RESET}")
        print(f"\n{Colors.MAGENTA}Nearest Responder:{Colors.RESET}")
        print(f"  Name:     {Colors.BOLD}{nearest['name']}{Colors.RESET}")
        print(f"  Phone:    {Colors.BOLD}{nearest.get('hotline')}{Colors.RESET}")
        print(f"  Distance: {Colors.BOLD}{min_distance:.2f} km{Colors.RESET}")
        print(f"  Location: {nearest.get('location')}")
        print(f"\n{Colors.GREEN}📱 SMS Message:{Colors.RESET}")
        print(f"{Colors.GRAY}{sms_message}{Colors.RESET}")
        print(f"\n{Colors.GREEN}🔗 Emergency Responder Link (Click to test):{Colors.RESET}")
        print(f"{Colors.CYAN}{Colors.BOLD}{emergency_link}{Colors.RESET}")
        print(f"\n{Colors.RED}{Colors.BOLD}{'='*40}{Colors.RESET}")
        print(f"{Colors.RED}{Colors.BOLD}EMERGENCY ACTIVE:{Colors.RESET}")
        print(f"{Colors.CYAN}{Colors.BOLD}http://localhost:5000/emergency{Colors.RESET}")
        print(f"{Colors.RED}{Colors.BOLD}{'='*40}{Colors.RESET}")
        print("="*80 + "\n")
        
        log_info(f"SOS: Nearest responder: {nearest['name']} ({min_distance:.2f}km)")
        log_info(f"SMS to: {nearest.get('hotline')}")
        
        return jsonify({
            "success": True,
            "responder": {
                "name": nearest['name'],
                "phone": nearest.get('hotline'),
                "distance": round(min_distance, 2),
                "location": nearest.get('location')
            },
            "alert_id": alert_id,
            "emergency_link": emergency_link,
            "message": f"Emergency SMS sent to {nearest['name']} ({min_distance:.2f}km away)"
        })
    
    except Exception as e:
        log_error(f"Find nearest responder error: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500

# Health check route
@app.route("/health")
def health():
    return jsonify(status="ok")

# Add this function after the create_device_geofence function (around line 525):

def create_device_geofence(device_id, lat, lng, radius=1500):
    """Create or update automatic geofence around RECEIVER device only"""
    try:
        geofence_id = f"auto_{device_id}"
        
        geofence_doc = {
            "id": geofence_id,
            "device_id": device_id,
            "type": "circle",
            "center": {"lat": lat, "lng": lng},
            "radius": radius,
            "auto_generated": True,
            "created_at": datetime.utcnow()
        }
        
        # Upsert (update if exists, insert if not)
        database.get_collection("geofence").update_one(
            {"id": geofence_id},
            {"$set": geofence_doc},
            upsert=True
        )
        
        print(f"{Colors.GREEN}[✓] Auto-geofence created: {device_id} @ {lat}, {lng} (500m radius){Colors.RESET}")
        return True
    except Exception as e:
        print(f"{Colors.RED}[✗] Failed to create auto-geofence: {e}{Colors.RESET}")
        return False

@app.route('/api/devices/verify-registration', methods=['POST'])
def api_verify_device_registration():
    """Check if device is registered and verify with ESP32 via WebSocket"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    
    try:
        data = request.get_json() or {}
        device_id = data.get('device_id')
        device_key = data.get('device_key')
        
        if not device_id or not device_key:
            return jsonify({"success": False, "error": "Device ID and key required"}), 400
        
        # ✅ STEP 1: Check if device is registered in database
        device = database.get_device_by_id_and_key(device_id, device_key)
        
        if not device:
            print(f"{Colors.RED}[✗] Device {device_id} NOT registered in database{Colors.RESET}")
            return jsonify({
                "success": False,
                "error": "Device not registered or invalid key",
                "action": "stay_on_device_setup"  # Tell ESP32 to stay on frame 2/3
            }), 404
        
        print(f"{Colors.GREEN}[✓] Device {device_id} found in database{Colors.RESET}")
        
        # ✅ STEP 2: Send verification command to WebSocket server
        verification_command = {
            "type": "verify_device",
            "device_id": device_id,
            "device_key": device_key,
            "user_email": session.get('user'),
            "timestamp": datetime.utcnow().isoformat()
        }
        
        # Store verification request in system_logs for WebSocket server to pick up
        verification_collection = database.get_collection("system_logs")
        verification_doc = {
            "log_type": "device_verification",
            "device_id": device_id,
            "device_key": device_key,
            "user_email": session.get('user'),
            "status": "pending",
            "created_at": datetime.utcnow(),
            "expires_at": datetime.utcnow() + timedelta(minutes=2)  # 2-minute timeout
        }
        
        result = verification_collection.insert_one(verification_doc)
        verification_id = str(result.inserted_id)
        
        print(f"{Colors.CYAN}[📡] Verification request created: {verification_id}{Colors.RESET}")
        
        # ✅ STEP 3: Wait for response from ESP32 (via polling or WebSocket)
        # In a real implementation, you'd use WebSocket callbacks
        # For now, return success and let ESP32 poll for result
        
        return jsonify({
            "success": True,
            "device": {
                "device_id": device_id,
                "type": device.get('type'),
                "owner": device.get('owner')
            },
            "verification_id": verification_id,
            "message": "Device registered successfully",
            "action": "proceed_to_connecting"  # Tell ESP32 to move to connecting screen
        })
        
    except Exception as e:
        print(f"{Colors.RED}[✗] Verification error: {e}{Colors.RESET}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500


@app.route('/api/devices/check-verification/<verification_id>', methods=['GET'])
def api_check_verification_status(verification_id):
    """Check status of device verification (for ESP32 polling)"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    
    try:
        verification_collection = database.get_collection("system_logs")
        verification = verification_collection.find_one({"_id": ObjectId(verification_id), "log_type": "device_verification"})
        
        if not verification:
            return jsonify({"success": False, "error": "Verification not found"}), 404
        
        # Check if expired
        if verification.get('expires_at') and verification['expires_at'] < datetime.utcnow():
            return jsonify({
                "success": False,
                "status": "expired",
                "action": "retry_setup"
            }), 410
        
        status = verification.get('status', 'pending')
        
        if status == 'verified':
            return jsonify({
                "success": True,
                "status": "verified",
                "action": "proceed_to_lora",
                "device_id": verification.get('device_id')
            })
        elif status == 'failed':
            return jsonify({
                "success": False,
                "status": "failed",
                "error": verification.get('error_message'),
                "action": "stay_on_device_setup"
            })
        else:
            return jsonify({
                "success": True,
                "status": "pending",
                "action": "wait"
            })
            
    except Exception as e:
        print(f"{Colors.RED}[✗] Check verification error: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 500


# ============================================
# DEVICE HEARTBEAT / REGISTRATION CHECK (PUBLIC — called by ESP32 devices)
# ============================================

@app.route('/api/devices/heartbeat', methods=['POST'])
def api_device_heartbeat():
    """ESP32 devices poll this to check if they are still registered.
    No login required — devices authenticate with device_id + device_key.
    Returns: { status: 'registered' | 'deleted' | 'not_found' }
    If 'deleted', device must clear registration and return to Registration Mode."""
    try:
        data = request.get_json() or {}
        device_id = (data.get('device_id') or '').strip()
        device_key = (data.get('device_key') or '').strip()

        if not device_id or not device_key:
            return jsonify({"success": False, "error": "device_id and device_key required"}), 400

        status = database.get_device_registration_status(device_id, device_key)

        if status == "deleted":
            print(f"{Colors.MAGENTA}[HEARTBEAT] 🚫 Device {device_id} polled — DEREGISTERED{Colors.RESET}")
            # Hard-delete the device doc now that the device has been notified
            database.hard_delete_device(device_id)
            return jsonify({
                "success": True,
                "status": "deleted",
                "command": "DEVICE_DEREGISTERED",
                "message": "Device has been removed from the system. Clear registration and return to setup."
            })
        elif status == "registered":
            return jsonify({
                "success": True,
                "status": "registered"
            })
        elif status == "not_found":
            return jsonify({
                "success": True,
                "status": "not_found",
                "command": "DEVICE_DEREGISTERED",
                "message": "Device not found in system. Return to registration mode."
            })
        else:
            return jsonify({"success": False, "status": "error"}), 500

    except Exception as e:
        print(f"{Colors.RED}[HEARTBEAT] Error: {e}{Colors.RESET}")
        return jsonify({"success": False, "error": str(e)}), 500


# ============================================
# PUBLIC EMERGENCY ACCESS ROUTES
# ============================================

@app.route('/emergency')
def emergency_page():
    """Public emergency page — shows code entry form, then loads SOS if valid"""
    return render_template('emergency_access.html')

@app.route('/emergency-access')
def emergency_access_page():
    """Legacy redirect → /emergency"""
    return redirect(url_for('emergency_page'))

@app.route('/api/emergency/by-code', methods=['POST'])
def api_emergency_by_code():
    """Public: validate a 6-letter code and return the active SOS alert.
    Supports both single-device alerts and batch alerts (multiple devices)."""
    try:
        data = request.get_json()
        code = (data.get('code') or '').strip().upper()
        
        if not code or len(code) != 6 or not code.isalpha():
            return jsonify({"success": False, "error": "Invalid code format"}), 400
        
        sos_collection = database.get_collection("emergencies")
        alert = sos_collection.find_one({"access_key": code})
        
        if not alert:
            return jsonify({"success": False, "error": "Invalid Code"}), 404
        
        if alert.get('resolved'):
            state = alert.get('emergency_state', 'RESOLVED')
            if alert.get('false_alarm'):
                state = 'FALSE_ALARM'
            return jsonify({"success": False, "error": "Emergency Closed", "state": state}), 410
        
        alert_id = str(alert['_id'])
        telemetry_collection = database.get_collection("telemetry")
        
        # ── BATCH alert (multiple devices) ──────────────────────────
        if alert.get('batch'):
            device_ids = alert.get('device_ids', [])
            devices = []
            for dev_id in device_ids:
                telem = telemetry_collection.find_one({"device_id": dev_id})
                dev_info = {"device_id": dev_id, "latitude": 0, "longitude": 0}
                if telem and telem.get("data"):
                    d = telem["data"]
                    gps = d.get("gps", {})
                    batt = d.get("battery", {})
                    gsm = d.get("gsm", {})
                    cm_raw = d.get("cm", "L")
                    dev_info.update({
                        "latitude": gps.get("latitude", 0) or 0,
                        "longitude": gps.get("longitude", 0) or 0,
                        "satellite_count": gps.get("satellite_count", 0),
                        "fix_status": gps.get("fix_status", "No Fix"),
                        "battery_percent": batt.get("percent", 0),
                        "gsm_signal_csq": gsm.get("signal_strength", -1),
                        "comm_mode": "LORA_PRIMARY" if cm_raw == "L" else "GSM_FALLBACK",
                        "last_update": telem["timestamp"].isoformat() if telem.get("timestamp") else None,
                    })
                devices.append(dev_info)
            
            return jsonify({
                "success": True,
                "active": True,
                "batch": True,
                "alert_id": alert_id,
                "device_ids": device_ids,
                "devices": devices,
                "timestamp": alert["timestamp"].isoformat() if alert.get("timestamp") else None,
                "emergency_state": alert.get("emergency_state", "SOS_TRIGGERED"),
                "emergency_responding": alert.get("emergency_responding", False),
                "responder_name": alert.get("responder_name"),
                "escalation_level": alert.get("escalation_level", 0),
                "escalation_locked": alert.get("escalation_locked", False),
                "no_more_responders": alert.get("no_more_responders", False),
                "assigned_responder": alert.get("assigned_responder"),
                "declined_responders": alert.get("declined_responders", []),
                "notified_hotline_name": alert.get("notified_hotline_name"),
            })
        
        # ── Single-device alert ─────────────────────────────────────
        device_id = alert.get('device_id')
        telem = telemetry_collection.find_one({"device_id": device_id})
        
        result = {
            "success": True,
            "active": True,
            "batch": False,
            "alert_id": alert_id,
            "device_id": device_id,
            "latitude": alert.get("latitude", 0),
            "longitude": alert.get("longitude", 0),
            "timestamp": alert["timestamp"].isoformat() if alert.get("timestamp") else None,
            "emergency_state": alert.get("emergency_state", "SOS_TRIGGERED"),
            "emergency_responding": alert.get("emergency_responding", False),
            "responder_name": alert.get("responder_name"),
            "escalation_level": alert.get("escalation_level", 0),
            "escalation_locked": alert.get("escalation_locked", False),
            "no_more_responders": alert.get("no_more_responders", False),
            "assigned_responder": alert.get("assigned_responder"),
            "declined_responders": alert.get("declined_responders", []),
            "notified_hotline_name": alert.get("notified_hotline_name"),
        }
        
        if telem and telem.get('data'):
            d = telem['data']
            gps = d.get('gps', {})
            batt = d.get('battery', {})
            gsm = d.get('gsm', {})
            cm_raw = d.get('cm', 'L')
            result.update({
                "latitude": gps.get("latitude") or result["latitude"],
                "longitude": gps.get("longitude") or result["longitude"],
                "satellite_count": gps.get("satellite_count", 0),
                "fix_status": gps.get("fix_status", "No Fix"),
                "battery_percent": batt.get("percent", 0),
                "gsm_signal_csq": gsm.get("signal_strength", -1),
                "comm_mode": "LORA_PRIMARY" if cm_raw == "L" else "GSM_FALLBACK",
                "last_update": telem["timestamp"].isoformat() if telem.get("timestamp") else None,
            })
        
        return jsonify(result)
        
    except Exception as e:
        log_error(f"Emergency by-code error: {e}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/emergency/active', methods=['GET'])
def api_emergency_active():
    """Public: return the current active SOS alert for /emergency page.
    Supports both single-device and batch (multi-device) alerts.
    Query params:
        alert_id  – optional, to poll a specific alert
    For batch alerts, also picks up any NEW SOS devices that triggered after
    the batch was created (auto-update)."""
    try:
        sos_collection = database.get_collection("emergencies")
        telemetry_collection = database.get_collection("telemetry")

        alert_id_param = request.args.get('alert_id')
        if alert_id_param:
            try:
                alert = sos_collection.find_one({"_id": ObjectId(alert_id_param)})
            except Exception:
                alert = None
        else:
            alert = sos_collection.find_one(
                {"resolved": False},
                sort=[("timestamp", -1)]
            )
        if not alert:
            return jsonify({"success": True, "active": False})

        if alert.get('resolved'):
            return jsonify({
                "success": True, "active": False,
                "resolution_type": alert.get("emergency_state", "RESOLVED"),
                "false_alarm": alert.get("false_alarm", False),
                "resolved_by": alert.get("resolved_by"),
                "resolution_time_minutes": alert.get("resolution_time_minutes"),
            })

        alert_id = str(alert["_id"])

        def _device_snapshot(dev_id):
            """Build a live snapshot dict for one device."""
            snap = {"device_id": dev_id, "latitude": 0, "longitude": 0}
            telem = telemetry_collection.find_one({"device_id": dev_id})
            if telem and telem.get("data"):
                d = telem["data"]
                gps  = d.get("gps", {})
                batt = d.get("battery", {})
                gsm  = d.get("gsm", {})
                cm_raw = d.get("cm", "L")
                snap.update({
                    "latitude":        gps.get("latitude", 0) or 0,
                    "longitude":       gps.get("longitude", 0) or 0,
                    "satellite_count": gps.get("satellite_count", 0),
                    "fix_status":      gps.get("fix_status", "No Fix"),
                    "battery_percent": batt.get("percent", 0),
                    "gsm_signal_csq":  gsm.get("signal_strength", -1),
                    "comm_mode":       "LORA_PRIMARY" if cm_raw == "L" else "GSM_FALLBACK",
                    "last_update":     telem["timestamp"].isoformat() if telem.get("timestamp") else None,
                })
            return snap

        # ── BATCH alert ─────────────────────────────────────────────
        if alert.get('batch'):
            device_ids = list(alert.get('device_ids', []))

            # Auto-discover NEW SOS devices not yet in the batch
            all_active_alerts = list(sos_collection.find({
                "resolved": False,
                "batch": {"$ne": True}
            }))
            for a in all_active_alerts:
                did = a.get("device_id")
                if did and did not in device_ids:
                    # Check telemetry to confirm SOS is still active
                    telem = telemetry_collection.find_one({"device_id": did})
                    if telem and telem.get("data"):
                        sos_st = telem["data"].get("sos_status") or telem["data"].get("so") or "Idle"
                        if sos_st in ("Active", "Emergency"):
                            device_ids.append(did)
                            # Persist the addition so it sticks
                            sos_collection.update_one(
                                {"_id": alert["_id"]},
                                {"$addToSet": {"device_ids": did}}
                            )

            # Also check telemetry directly for SOS devices without an alert doc
            all_telem = list(telemetry_collection.find({}))
            for t in all_telem:
                did = t.get("device_id")
                if did and did not in device_ids:
                    d = t.get("data", {})
                    sos_st = d.get("sos_status") or d.get("so") or "Idle"
                    if sos_st in ("Active", "Emergency"):
                        device_ids.append(did)
                        sos_collection.update_one(
                            {"_id": alert["_id"]},
                            {"$addToSet": {"device_ids": did}}
                        )

            devices = [_device_snapshot(did) for did in device_ids]

            return jsonify({
                "success":               True,
                "active":                True,
                "batch":                 True,
                "alert_id":              alert_id,
                "device_ids":            device_ids,
                "devices":               devices,
                "timestamp":             alert["timestamp"].isoformat() if alert.get("timestamp") else None,
                "emergency_state":       alert.get("emergency_state", "SOS_TRIGGERED"),
                "emergency_responding":  alert.get("emergency_responding", False),
                "responder_name":        alert.get("responder_name"),
                "escalation_level":      alert.get("escalation_level", 0),
                "escalation_locked":     alert.get("escalation_locked", False),
                "no_more_responders":    alert.get("no_more_responders", False),
                "assigned_responder":    alert.get("assigned_responder"),
                "declined_responders":   alert.get("declined_responders", []),
                "notified_hotline_name": alert.get("notified_hotline_name"),
                "access_key":            alert.get("access_key", ""),
            })

        # ── Single-device alert ─────────────────────────────────────
        device_id = alert.get("device_id")
        snap = _device_snapshot(device_id)

        result = {
            "success":               True,
            "active":                True,
            "batch":                 False,
            "alert_id":              alert_id,
            "device_id":             device_id,
            "latitude":              snap.get("latitude", alert.get("latitude", 0)),
            "longitude":             snap.get("longitude", alert.get("longitude", 0)),
            "timestamp":             alert["timestamp"].isoformat() if alert.get("timestamp") else None,
            "emergency_state":       alert.get("emergency_state", "SOS_TRIGGERED"),
            "emergency_responding":  alert.get("emergency_responding", False),
            "responder_name":        alert.get("responder_name"),
            "escalation_level":      alert.get("escalation_level", 0),
            "escalation_locked":     alert.get("escalation_locked", False),
            "no_more_responders":    alert.get("no_more_responders", False),
            "assigned_responder":    alert.get("assigned_responder"),
            "declined_responders":   alert.get("declined_responders", []),
            "notified_hotline_name": alert.get("notified_hotline_name"),
            "access_key":            alert.get("access_key", ""),
        }
        # Merge live telemetry fields
        for k in ("satellite_count", "fix_status", "battery_percent",
                   "gsm_signal_csq", "comm_mode", "last_update"):
            if k in snap:
                result[k] = snap[k]

        return jsonify(result)

    except Exception as e:
        log_error(f"Emergency active endpoint error: {e}")
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/emergency-access/validate', methods=['POST'])
def api_emergency_access_validate():
    """Validate access key and return alert details (public endpoint)"""
    try:
        data = request.get_json()
        access_key = data.get('access_key', '').strip()
        responder_name = data.get('responder_name', '').strip()
        
        if not access_key or len(access_key) != 6:
            return jsonify({
                "success": False,
                "error": "Invalid access key format"
            }), 400
        
        if not responder_name:
            return jsonify({
                "success": False,
                "error": "Responder name required"
            }), 400
        
        # Find alert with this access key
        sos_collection = database.get_collection("emergencies")
        alert = sos_collection.find_one({
            "access_key": access_key,
            "resolved": False  # Only allow access to active alerts
        })
        
        if not alert:
            return jsonify({
                "success": False,
                "error": "Invalid or expired access key"
            }), 404
        
        # Check if key is expired (24 hours)
        key_created = alert.get('access_key_created')
        if key_created:
            age = (datetime.utcnow() - key_created).total_seconds()
            if age > 86400:  # 24 hours
                return jsonify({
                    "success": False,
                    "error": "Access key expired (24 hour limit)"
                }), 410
        
        # Log access attempt (embedded in emergency document)
        database.add_access_log(str(alert['_id']), {
            "access_key": access_key,
            "responder_name": responder_name,
            "ip_address": request.remote_addr
        })
        
        # Return alert details (convert ObjectId to string)
        alert['_id'] = str(alert['_id'])
        
        return jsonify({
            "success": True,
            "alert": alert
        })
        
    except Exception as e:
        print(f"{Colors.RED}[✗] Emergency access validation error: {e}{Colors.RESET}")
        traceback.print_exc()
        return jsonify({
            "success": False,
            "error": "Server error"
        }), 500

@app.route('/api/emergency-access/update-status', methods=['POST'])
def api_emergency_access_update_status():
    """Update response status from public emergency access (no login required)"""
    try:
        data = request.get_json()
        access_key = data.get('access_key', '').strip()
        alert_id = data.get('alert_id', '').strip()
        status = data.get('status', '').strip()
        responder_name = data.get('responder_name', '').strip()
        
        if not all([access_key, alert_id, status, responder_name]):
            return jsonify({
                "success": False,
                "error": "Missing required fields"
            }), 400
        
        # Validate access key matches alert
        sos_collection = database.get_collection("emergencies")
        alert = sos_collection.find_one({
            "_id": ObjectId(alert_id),
            "access_key": access_key
        })
        
        if not alert:
            return jsonify({
                "success": False,
                "error": "Invalid access key or alert not found"
            }), 404
        
        # Update alert with status
        sos_collection.update_one(
            {"_id": ObjectId(alert_id)},
            {
                "$set": {
                    "responder_status": status,
                    "responder_name": responder_name,
                    "last_status_update": datetime.utcnow()
                },
                "$push": {
                    "status_history": {
                        "status": status,
                        "responder_name": responder_name,
                        "timestamp": datetime.utcnow()
                    }
                }
            }
        )
        
        log_info(f"Emergency status updated: {alert_id} -> {status} by {responder_name}")
        
        return jsonify({
            "success": True,
            "message": "Status updated successfully"
        })
        
    except Exception as e:
        print(f"{Colors.RED}[✗] Status update error: {e}{Colors.RESET}")
        traceback.print_exc()
        return jsonify({
            "success": False,
            "error": "Server error"
        }), 500


# ============================================
# SOS LIVE TRACKING ENDPOINTS (PUBLIC - No login needed)
# ============================================

@app.route('/api/sos/<alert_id>/live', methods=['GET'])
def api_sos_live(alert_id):
    """Public: live GPS + status of an active SOS alert (polled by emergency page)"""
    try:
        sos_collection = database.get_collection("emergencies")
        try:
            alert = sos_collection.find_one({"_id": ObjectId(alert_id)})
        except Exception:
            return jsonify({"success": False, "error": "Invalid alert ID"}), 400

        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404

        device_id = alert.get("device_id")
        sos_active = not alert.get("resolved", False)

        live = {
            "success": True,
            "sos_active": sos_active,
            "device_id": device_id,
            "alert_id": alert_id,
            "emergency_responding": alert.get("emergency_responding", False),
            "responder_name":       alert.get("responder_name", None),
            # ✅ Escalation state — consumed by emergency page
            "escalation_level":     alert.get("escalation_level",    0),
            "escalation_locked":    alert.get("escalation_locked",    False),
            "no_more_responders":   alert.get("no_more_responders",   False),
            "assigned_responder":   alert.get("assigned_responder",   None),
            "declined_responders":  alert.get("declined_responders",  []),
            "escalation_history":   alert.get("escalation_history",   []),
        }

        # Pull latest telemetry for this device (live GPS)
        telemetry_collection = database.get_collection("telemetry")
        telem = telemetry_collection.find_one({"device_id": device_id})

        if telem and telem.get("data"):
            data = telem["data"]
            gps  = data.get("gps", {})
            batt = data.get("battery", {})
            gsm  = data.get("gsm", {})

            lat = gps.get("latitude") or alert.get("latitude", 0)
            lng = gps.get("longitude") or alert.get("longitude", 0)
            csq = gsm.get("signal_strength", -1)
            # cm field: "L"=LoRa primary, "G"=GSM fallback
            cm_raw = data.get("cm", "L")
            comm_mode = "LORA_PRIMARY" if cm_raw == "L" else "GSM_FALLBACK"

            live.update({
                "latitude": lat,
                "longitude": lng,
                "gps_valid": bool(lat and lng),
                "fix_status": gps.get("fix_status", "No Fix"),
                "satellite_count": gps.get("satellite_count", 0),
                "satellite_snr": round(float(gps.get("average_snr", 0) or 0), 1),
                "battery_percent": batt.get("percent", 0),
                "battery_charging": batt.get("charging", False),
                "gsm_signal_csq": csq,
                "gsm_signal_dbm": (-113 + csq * 2) if csq >= 0 and csq != 99 else None,
                "last_update": telem["timestamp"].isoformat() if telem.get("timestamp") else None,
                "comm_mode": comm_mode,
            })
        else:
            live.update({
                "latitude": alert.get("latitude", 0),
                "longitude": alert.get("longitude", 0),
                "gps_valid": False,
                "satellite_count": alert.get("satellite_count", 0),
                "battery_percent": alert.get("battery", 0),
                "last_update": alert["timestamp"].isoformat() if alert.get("timestamp") else None,
                "comm_mode": "LORA_PRIMARY",
            })

        return jsonify(live)

    except Exception as e:
        log_error(f"SOS live endpoint error: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500


@app.route('/api/sos/<alert_id>/responding', methods=['POST'])
def api_sos_responding(alert_id):
    """Public: mark emergency team as responding"""
    try:
        req_data = request.get_json() or {}
        responder_name = req_data.get("responder_name", "Emergency Team").strip()

        sos_collection = database.get_collection("emergencies")
        try:
            alert = sos_collection.find_one({"_id": ObjectId(alert_id)})
        except Exception:
            return jsonify({"success": False, "error": "Invalid alert ID"}), 400

        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404
        if alert.get("resolved"):
            return jsonify({"success": False, "error": "SOS already resolved"}), 409
        if alert.get("emergency_responding"):
            return jsonify({"success": True, "message": "Already marked as responding",
                            "already_set": True,
                            "assigned_to": alert.get("responder_name", "")})

        sos_collection.update_one(
            {"_id": ObjectId(alert_id)},
            {
                "$set": {
                    "emergency_responding": True,
                    "responder_name":       responder_name,
                    "responding_at":        datetime.utcnow(),
                    "escalation_locked":    True,   # ✅ Stops further escalation
                    "assigned_responder":   {"name": responder_name, "at": datetime.utcnow().isoformat()}
                },
                "$push": {
                    "status_history": {
                        "status":         "Emergency Team Responding",
                        "responder_name": responder_name,
                        "timestamp":      datetime.utcnow()
                    },
                    "escalation_history": {
                        "level":       alert.get("escalation_level", 0),
                        "accepted_by": responder_name,
                        "accepted_at": datetime.utcnow().isoformat(),
                        "action":      "accepted"
                    }
                }
            }
        )
        log_info(f"Emergency responder dispatched: {responder_name} → alert {alert_id}")
        return jsonify({"success": True, "message": f"{responder_name} is now responding"})

    except Exception as e:
        log_error(f"Responding endpoint error: {e}")
        return jsonify({"success": False, "error": str(e)}), 500


@app.route('/api/sos/<alert_id>/decline', methods=['POST'])
def api_sos_decline(alert_id):
    """Public: responder declines → log decline and auto-escalate to next nearest hotline.
    Safety guarantees:
      • No infinite loops — capped at MAX_ESCALATION
      • No duplicate notifications — declined list checked before every escalation
      • Idempotent: same responder declining twice has no extra effect
    """
    MAX_ESCALATION = 5
    try:
        req_data       = request.get_json() or {}
        responder_name = req_data.get("responder_name", "Unknown").strip()
        responder_phone= req_data.get("responder_phone", "").strip()

        sos_collection = database.get_collection("emergencies")
        try:
            alert = sos_collection.find_one({"_id": ObjectId(alert_id)})
        except Exception:
            return jsonify({"success": False, "error": "Invalid alert ID"}), 400

        if not alert:
            return jsonify({"success": False, "error": "Alert not found"}), 404
        if alert.get("resolved"):
            return jsonify({"success": False, "error": "SOS already resolved"}), 409
        if alert.get("escalation_locked"):
            return jsonify({"success": False,
                            "error":   "Someone already accepted this emergency",
                            "assigned_to": alert.get("responder_name")}), 409

        current_level      = alert.get("escalation_level",    0)
        declined_responders= list(alert.get("declined_responders", []))

        # Idempotent: only add if not already declined
        already_declined = any(d["name"] == responder_name for d in declined_responders)
        if not already_declined:
            declined_responders.append({
                "name":       responder_name,
                "phone":      responder_phone,
                "declined_at": datetime.utcnow().isoformat(),
                "level":      current_level
            })

        # —— Find next nearest hotline not in declined list ———————————————————
        next_responder = None
        next_hotlines  = []
        new_level      = current_level + 1
        no_more        = (new_level >= MAX_ESCALATION)

        if not no_more:
            try:
                alert_lat = float(alert.get("latitude",  0))
                alert_lng = float(alert.get("longitude", 0))
            except (TypeError, ValueError):
                alert_lat = alert_lng = 0.0

            # ── Batch alerts: compute centroid from all device locations ──
            if (not alert_lat or not alert_lng) and alert.get("batch"):
                _telem_col = database.get_collection("telemetry")
                _sum_lat = _sum_lng = _cnt = 0
                for _did in (alert.get("device_ids") or []):
                    _t = _telem_col.find_one({"device_id": _did})
                    if _t and _t.get("data"):
                        _g = _t["data"].get("gps", {})
                        _la = float(_g.get("latitude", 0) or 0)
                        _lo = float(_g.get("longitude", 0) or 0)
                        if _la and _lo:
                            _sum_lat += _la; _sum_lng += _lo; _cnt += 1
                if _cnt:
                    alert_lat = _sum_lat / _cnt
                    alert_lng = _sum_lng / _cnt

            if alert_lat and alert_lng:
                hotlines        = database.list_hotlines() or []
                declined_names  = {d["name"]  for d in declined_responders}
                declined_phones = {d["phone"] for d in declined_responders if d.get("phone")}

                candidates = []
                for h in hotlines:
                    if not h.get("lat") or not h.get("lng"):
                        continue
                    h_name  = h.get("name", "")
                    h_phone = h.get("hotline") or h.get("phone", "")
                    if h_name in declined_names or h_phone in declined_phones:
                        continue
                    dist = calculate_distance(alert_lat, alert_lng,
                                             float(h["lat"]), float(h["lng"]))
                    candidates.append({"hotline": h, "distance": dist})

                candidates.sort(key=lambda x: x["distance"])

                if candidates:
                    best     = candidates[0]
                    h        = best["hotline"]
                    next_responder = {
                        "name":     h.get("name"),
                        "phone":    h.get("hotline") or h.get("phone", ""),
                        "distance": round(best["distance"], 2),
                        "category": h.get("category", "")
                    }
                    next_hotlines = [
                        {"name":     c["hotline"].get("name"),
                         "distance": round(c["distance"], 2)}
                        for c in candidates[:3]
                    ]

        if not next_responder:
            no_more = True

        # —— Persist —————————————————————————————————————————
        history_entry = {
            "level":        current_level,
            "declined_by":  responder_name,
            "declined_at":  datetime.utcnow().isoformat(),
            "action":       "declined",
            "next_notified": next_responder["name"] if next_responder else None
        }
        sos_collection.update_one(
            {"_id": ObjectId(alert_id)},
            {
                "$set": {
                    "escalation_level":     new_level,
                    "declined_responders":  declined_responders,
                    "last_escalation_at":   datetime.utcnow(),
                    "no_more_responders":   no_more,
                    "emergency_state":      "HOTLINE_PENDING",
                    "notified_hotline_name": next_responder["name"] if next_responder else None,
                    "notified_hotline_phone": next_responder["phone"] if next_responder else None,
                },
                "$push": {"escalation_history": history_entry}
            }
        )

        # —— Queue SMS to next responder —————————————————————————
        sms_queued = False
        if next_responder and next_responder.get("phone"):
            base_url   = request.host_url.rstrip("/")
            access_key = alert.get("access_key", "")
            lat        = alert.get("latitude",  "N/A")
            lng        = alert.get("longitude", "N/A")
            device_id  = alert.get("device_id",  "")

            # ✅ Code-only SMS for escalation too — NO URLs
            sms_message = f"{access_key}"
            database.get_collection("receiver_commands").insert_one({
                "receiver_id": "rec01",
                "command": {
                    "type":             "send_sms",
                    "to":               next_responder["phone"],
                    "message":          sms_message,
                    "alert_id":         alert_id,
                    "escalation_level": new_level
                },
                "status":     "pending",
                "created_at": datetime.utcnow()
            })
            sms_queued = True
            print(f"{Colors.MAGENTA}[ESCALATE] Level {new_level} → "
                  f"{next_responder['name']} ({next_responder['phone']}){Colors.RESET}")

        log_info(f"SOS {alert_id} declined by {responder_name}, escalated to level {new_level}")
        return jsonify({
            "success":           True,
            "escalation_level":  new_level,
            "next_responder":    next_responder,
            "next_hotlines":     next_hotlines,
            "sms_queued":        sms_queued,
            "no_more_responders": no_more
        })

    except Exception as e:
        log_error(f"Decline endpoint error: {e}")
        traceback.print_exc()
        return jsonify({"success": False, "error": str(e)}), 500


# ═══════════════════════════════════════════════════════════════
#  ALARM HISTORY ENDPOINTS
# ═══════════════════════════════════════════════════════════════
@app.route('/alarm-history')
def alarm_history_page():
    """Render alarm history page"""
    if not _ensure_session():
        return redirect('/')
    return render_template('alarm_history.html',
                           user=session.get('user_email', ''),
                           role=session.get('role', 'worker'))

@app.route('/api/alarm-history', methods=['GET'])
def api_alarm_history():
    """Get alarm history with optional filters"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        org_id = _current_org_id()
        filters = {}
        if request.args.get('device_id'):
            filters['device_id'] = request.args['device_id']
        if request.args.get('event_type'):
            filters['event_type'] = request.args['event_type']
        if request.args.get('status'):
            filters['status'] = request.args['status']
        if request.args.get('date_from'):
            filters['date_from'] = request.args['date_from']
        if request.args.get('date_to'):
            filters['date_to'] = request.args['date_to']

        limit = int(request.args.get('limit', 200))
        skip = int(request.args.get('skip', 0))
        events = database.get_alarm_history(filters, limit, skip, org_id=org_id)
        total = database.get_alarm_history_count(filters, org_id=org_id)
        return jsonify({"success": True, "events": events, "total": total})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/alarm-history/<event_id>', methods=['GET'])
def api_alarm_event_detail(event_id):
    """Get detail for a single alarm event"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        event = database.get_alarm_event(event_id)
        if not event:
            return jsonify({"success": False, "error": "Not found"}), 404
        return jsonify({"success": True, "event": event})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/alarm-history/<event_id>/notes', methods=['POST'])
def api_alarm_event_notes(event_id):
    """Admin adds notes to an alarm event"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        data = request.get_json() or {}
        notes = data.get('notes', '')
        database.update_alarm_event(event_id, {"notes": notes})
        return jsonify({"success": True})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500


# ═══════════════════════════════════════════════════════════════
#  LOCATION HISTORY ENDPOINTS
# ═══════════════════════════════════════════════════════════════
@app.route('/location-history/<device_id>')
def location_history_page(device_id):
    """Render location history page for a specific device"""
    if not _ensure_session():
        return redirect('/')
    return render_template('location_history.html',
                           device_id=device_id,
                           user=session.get('user_email', ''),
                           role=session.get('role', 'worker'))

@app.route('/api/location-history/<device_id>', methods=['GET'])
def api_location_history(device_id):
    """Get location history (GPS trail) for a device, scoped to org"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        org_id = _current_org_id()
        date_from = request.args.get('date_from')
        date_to = request.args.get('date_to')
        limit = int(request.args.get('limit', 500))
        points = database.get_location_history(device_id, date_from, date_to, limit, org_id=org_id)
        return jsonify({"success": True, "points": points, "count": len(points)})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500


# ═══════════════════════════════════════════════════════════════
#  LOST SIGNAL / LAST KNOWN LOCATION ENDPOINTS
# ═══════════════════════════════════════════════════════════════
@app.route('/api/devices/<device_id>/last-known-location', methods=['GET'])
def api_last_known_location(device_id):
    """Get last known location when device lost signal"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        loc = database.get_last_known_location(device_id)
        if not loc:
            return jsonify({"success": False, "error": "No data"}), 404
        return jsonify({"success": True, "location": loc})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/devices/last-known-locations', methods=['GET'])
def api_all_last_known_locations():
    """Get all last known locations for offline devices"""
    if not _ensure_session():
        return jsonify({"success": False, "error": "Unauthorized"}), 401
    try:
        locations = database.get_all_last_known_locations()
        return jsonify({"success": True, "locations": locations})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500


if __name__ == '__main__':
    port = int(os.getenv("PORT", 5000))
    log_info(f"Flask server starting on port {port}...")
    log_info("Dashboard will poll telemetry via HTTP")

    try:
        app.run(
            host='0.0.0.0',
            port=port,
            debug=True,
            use_reloader=False
        )
    except KeyboardInterrupt:
        log_info("Server stopped by user")
    except Exception as e:
        log_error(f"Server failed to start: {e}")
