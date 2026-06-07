from pymongo import MongoClient, DESCENDING
from bson import ObjectId
from datetime import datetime, timedelta
import os
import hashlib
import traceback
import uuid
from werkzeug.security import generate_password_hash, check_password_hash

mongo_uri = os.getenv("MONGODB_URI", "mongodb://localhost:27017")
mongo_client = MongoClient(mongo_uri)
mongo_db = mongo_client["emergency_system"]

def get_collection(name):
    return mongo_db[name]


# ═══════════════════════════════════════════════════════════════
#  ORGANIZATIONS — multi-tenant isolation layer
# ═══════════════════════════════════════════════════════════════
def create_organization(name, owner_email):
    """Create a new organization and return its unique org_id."""
    org_id = str(uuid.uuid4())[:12]  # short unique ID
    doc = {
        "org_id": org_id,
        "name": name,
        "owner_email": owner_email,
        "created_at": datetime.utcnow(),
    }
    get_collection("organizations").insert_one(doc)
    print(f"[DB] ✓ Organization created: {org_id} ({name})")
    return org_id


def get_organization(org_id):
    """Get organization document by org_id."""
    return get_collection("organizations").find_one({"org_id": org_id})


def get_org_by_owner(owner_email):
    """Get organization by owner email."""
    return get_collection("organizations").find_one({"owner_email": owner_email})


def update_organization(org_id, update_data):
    """Update organization fields."""
    return get_collection("organizations").update_one(
        {"org_id": org_id}, {"$set": update_data}
    )


def get_user_org_id(email):
    """Get the org_id for a user (from users collection)."""
    user = get_collection("users").find_one({"email": email})
    if user:
        return user.get("org_id")
    return None

# Centralized helper for DB operations to reduce repeated try/except boilerplate
def _db_op(collection_name, op_func, *args, **kwargs):
    """Fetch collection and execute op_func(collection, *args, **kwargs).
       Returns op_func result or raises the exception (logged here)."""
    col = get_collection(collection_name)
    try:
        return op_func(col, *args, **kwargs)
    except Exception as e:
        print(f"[DB] ✗ Error in operation on '{collection_name}': {e}")
        traceback.print_exc()
        return None

# --- USERS ---
def create_user(email, password_hash=None, role=None, user_data=None, org_id=None):
    """Create a user. Accepts either individual params or a full dict via user_data."""
    if user_data and isinstance(user_data, dict):
        if org_id and 'org_id' not in user_data:
            user_data['org_id'] = org_id
        return get_collection("users").insert_one(user_data)
    doc = {
        "email": email,
        "password": password_hash,
        "role": role or "worker",
        "org_id": org_id,
        "created_at": datetime.utcnow()
    }
    return get_collection("users").insert_one(doc)

def get_user_by_id(user_id):
    return get_collection("users").find_one({"_id": user_id})

def get_user_by_email(email):
    return get_collection("users").find_one({"email": email})

def update_user(user_id, update_data):
    return get_collection("users").update_one({"_id": user_id}, {"$set": update_data})

def update_user_profile(email, update_dict):
    return get_collection("users").update_one({"email": email}, {"$set": update_dict})

def delete_user(user_id):
    return get_collection("users").delete_one({"_id": user_id})

def users_collection():
    return get_collection("users")

def users_count():
    return users_collection().estimated_document_count()

def admin_count():
    return users_collection().count_documents({"role": "admin"})

def ensure_initial_admin(email):
    if get_collection("users").count_documents({}) == 0:
        from werkzeug.security import generate_password_hash
        create_user(email, generate_password_hash("admin123"), role="admin")

# --- DEVICES ---
def create_device(device_data):
    return get_collection("devices").insert_one(device_data)

def get_device_by_id_str(device_id_str):
    return get_collection("devices").find_one({"device_id": device_id_str})

def get_devices_by_owner(owner_email):
    return list(get_collection("devices").find({"owner": owner_email}))

def get_all_devices(org_id=None):
    query = {}
    if org_id:
        query["org_id"] = org_id
    return list(get_collection("devices").find(query))

def update_device(device_id_str, update_data):
    return get_collection("devices").update_one({"device_id": device_id_str}, {"$set": update_data})

def delete_device(device_id_str):
    return get_collection("devices").delete_one({"device_id": device_id_str})

def validate_device(device_id):
    """Validate device exists in MongoDB"""
    return get_collection("devices").find_one({"device_id": device_id})

def get_device_by_id(device_id):
    """Get device by device_id (keeps compatibility)"""
    try:
        device = get_collection("devices").find_one({"device_id": device_id})
        if device:
            device['_id'] = str(device['_id'])
        return device
    except Exception as e:
        print(f"[DB] ✗ Error getting device: {e}")
        return None

def get_device_by_id_and_key(device_id, device_key):
    """Get device by device_id and validate key"""
    try:
        device = get_collection("devices").find_one({
            "device_id": device_id,
            "device_key": device_key
        })
        if device:
            device['_id'] = str(device['_id'])
        return device
    except Exception as e:
        print(f"[DB] ✗ Error getting device: {e}")
        return None

def update_device_status(device_id, status):
    """Update device online/offline status"""
    try:
        collection = get_collection("devices")
        collection.update_one(
            {"device_id": device_id},
            {
                "$set": {
                    "status": status,
                    "last_seen": datetime.utcnow()
                }
            }
        )
        return True
    except Exception as e:
        print(f"[DB] ✗ Error updating device status: {e}")
        return False

def mark_device_deleted(device_id):
    """Mark a device as deleted (soft-delete for deregistration notification)"""
    try:
        return get_collection("devices").update_one(
            {"device_id": device_id},
            {"$set": {
                "status": "deleted",
                "deleted_at": datetime.utcnow()
            }}
        )
    except Exception as e:
        print(f"[DB] ✗ Error marking device deleted: {e}")
        return None

def get_device_registration_status(device_id, device_key):
    """Check device registration status for IoT heartbeat polling.
    Returns: 'registered', 'deleted', or 'not_found'"""
    try:
        device = get_collection("devices").find_one({
            "device_id": device_id,
            "device_key": device_key
        })
        if not device:
            return "not_found"
        if device.get("status") == "deleted":
            return "deleted"
        return "registered"
    except Exception as e:
        print(f"[DB] ✗ Error checking registration status: {e}")
        return "error"

def hard_delete_device(device_id):
    """Permanently remove a device document from the database"""
    try:
        return get_collection("devices").delete_one({"device_id": device_id})
    except Exception as e:
        print(f"[DB] ✗ Error hard-deleting device: {e}")
        return None

# --- TELEMETRY ---
def save_telemetry(device_id, data):
    """Save/update device telemetry data (keeps old API)"""
    telemetry_data = {
        "device_id": device_id,
        "timestamp": datetime.utcnow(),
        "data": data
    }

    return get_collection("telemetry").update_one(
        {"device_id": device_id},
        {"$set": telemetry_data},
        upsert=True
    )

def get_telemetry(device_id):
    """Get latest telemetry for a specific device"""
    def op(col, did):
        result = col.find_one({"device_id": did})
        if result:
            result['_id'] = str(result['_id'])
        return result
    return _db_op("telemetry", op, device_id)

def get_all_telemetry(org_id=None):
    """Get latest telemetry for all devices (optionally filtered by org)."""
    def op(col, oid):
        query = {}
        if oid:
            query["org_id"] = oid
        results = list(col.find(query))
        for r in results:
            r['_id'] = str(r['_id'])
        return results
    res = _db_op("telemetry", op, org_id)
    return res or []

def store_telemetry(device_id, telemetry_data):
    """Store or update telemetry data for a device (preferred modern method)"""
    try:
        collection = get_collection("telemetry")

        # Ensure timestamp is datetime object
        if 'timestamp' in telemetry_data and isinstance(telemetry_data['timestamp'], str):
            telemetry_data['timestamp'] = datetime.fromisoformat(telemetry_data['timestamp'].replace('Z', '+00:00'))
        elif 'timestamp' not in telemetry_data:
            telemetry_data['timestamp'] = datetime.utcnow()

        set_doc = {
                    "device_id": device_id,
                    "data": telemetry_data,
                    "timestamp": telemetry_data['timestamp']
                }
        # Preserve org_id from telemetry data if present
        if telemetry_data.get("org_id"):
            set_doc["org_id"] = telemetry_data["org_id"]

        result = collection.update_one(
            {"device_id": device_id},
            {
                "$set": set_doc
            },
            upsert=True
        )
        return result.acknowledged
    except Exception as e:
        print(f"[DB] ✗ Error storing telemetry for {device_id}: {e}")
        traceback.print_exc()
        return False

# --- SOS ALERTS ---
def create_sos_alert(device_id, alert_data):
    """Create SOS alert"""
    doc = {
        "device_id": device_id,
        "timestamp": datetime.utcnow(),
        "latitude": alert_data.get("latitude"),
        "longitude": alert_data.get("longitude"),
        "battery": alert_data.get("battery"),
        "phone": alert_data.get("phone"),
        "resolved": False
    }
    return get_collection("emergencies").insert_one(doc)

def store_sos_alert(device_id, sos_data):
    """Store SOS alert"""
    try:
        collection = get_collection("emergencies")
        collection.insert_one({
            "device_id": device_id,
            "data": sos_data,
            "timestamp": datetime.utcnow(),
            "resolved": False
        })
        print(f"[DB] ✓ Stored SOS alert for {device_id}")
        return True
    except Exception as e:
        print(f"[DB] ✗ Error storing SOS: {e}")
        return False

def get_sos_alerts(resolved=None, limit=100, org_id=None):
    """Get SOS alerts, optionally scoped to org."""
    collection = get_collection("emergencies")
    query = {}
    if resolved is not None:
        query["resolved"] = resolved
    if org_id:
        query["org_id"] = org_id
    return list(collection.find(query).sort("timestamp", -1).limit(limit))

def get_device_sos_alerts(device_id, resolved=None):
    """Get SOS alerts for specific device"""
    collection = get_collection("emergencies")
    query = {"device_id": device_id}
    if resolved is not None:
        query["resolved"] = resolved
    return list(collection.find(query).sort("timestamp", -1))

def resolve_sos_alert(alert_id):
    """Mark SOS alert as resolved"""
    collection = get_collection("emergencies")
    return collection.update_one(
        {"_id": ObjectId(alert_id)},
        {"$set": {"resolved": True, "resolved_at": datetime.utcnow()}}
    )

def get_sos_alert_by_id(alert_id):
    """Get SOS alert by ID"""
    try:
        return get_collection("emergencies").find_one({"_id": ObjectId(alert_id)})
    except Exception as e:
        print(f"[DB] ✗ Error getting SOS alert: {e}")
        return None

# --- GEOFENCES ---
def list_geofences(owner_email, org_id=None):
    """Get all geofences for an organization (or by owner if no org_id)."""
    try:
        collection = get_collection("geofence")
        if org_id:
            geofences = list(collection.find({"org_id": org_id}))
        else:
            geofences = list(collection.find({"owner": owner_email}))
        print(f"[DB] Found {len(geofences)} geofences (org={org_id})")
        return geofences
    except Exception as e:
        print(f"[DB] ✗ Error listing geofences: {e}")
        return []

def create_geofence(doc):
    """Insert a new geofence"""
    try:
        collection = get_collection("geofence")
        result = collection.insert_one(doc)
        print(f"[DB] ✓ Created geofence: {result.inserted_id}")
        return str(result.inserted_id)
    except Exception as e:
        print(f"[DB] ✗ Error creating geofence: {e}")
        raise

def delete_geofences(geofence_ids, owner_email, org_id=None):
    """Delete multiple geofences by ID, scoped to org."""
    try:
        collection = get_collection("geofence")
        object_ids = [ObjectId(gid) for gid in geofence_ids]
        query = {"_id": {"$in": object_ids}}
        if org_id:
            query["org_id"] = org_id
        else:
            query["owner"] = owner_email
        result = collection.delete_many(query)
        print(f"[DB] ✓ Deleted {result.deleted_count} geofences")
        return result.deleted_count
    except Exception as e:
        print(f"[DB] ✗ Error deleting geofences: {e}")
        return 0

def update_geofence(geofence_id, update_dict):
    """Update geofence by ID"""
    try:
        collection = get_collection("geofence")
        result = collection.update_one(
            {"_id": ObjectId(geofence_id)},
            {"$set": update_dict}
        )
        return result.matched_count > 0
    except Exception as e:
        print(f"[DB] ✗ Error updating geofence: {e}")
        return False

# --- HOTLINES ---
def list_hotlines(org_id=None):
    """Get hotlines: system-wide (no org_id) + custom for the given org."""
    try:
        collection = get_collection("hotlines")
        if org_id:
            # Return system-wide hotlines (org_id is null) PLUS org-specific ones
            hotlines = list(collection.find({
                "$or": [
                    {"org_id": {"$exists": False}},
                    {"org_id": None},
                    {"org_id": org_id}
                ]
            }))
        else:
            hotlines = list(collection.find())
        for h in hotlines:
            h['_id'] = str(h['_id'])
        print(f"[DB] ✓ Listed {len(hotlines)} hotlines (org={org_id})")
        return hotlines
    except Exception as e:
        print(f"[DB] ✗ Error listing hotlines: {str(e)}")
        return []

def add_hotline(hotline_data):
    try:
        result = get_collection("hotlines").insert_one(hotline_data)
        print(f"[DB] ✓ Hotline added: {result.inserted_id}")
        return str(result.inserted_id)
    except Exception as e:
        print(f"[DB] ✗ Error adding hotline: {str(e)}")
        return None

def update_hotline(hotline_id, update_dict):
    try:

        result = get_collection("hotlines").update_one(
            {"_id": ObjectId(hotline_id)},
            {"$set": update_dict}
        )

        if result.matched_count > 0:
            print(f"[DB] ✓ Hotline updated: {hotline_id}")
            return True
        else:
            print(f"[DB] ✗ Hotline not found: {hotline_id}")
            return False
    except Exception as e:
        print(f"[DB] ✗ Error updating hotline: {str(e)}")
        return False

def delete_hotline(hotline_id):
    try:

        result = get_collection("hotlines").delete_one({"_id": ObjectId(hotline_id)})

        if result.deleted_count > 0:
            print(f"[DB] ✓ Hotline deleted: {hotline_id}")
            return True
        else:
            print(f"[DB] ✗ Hotline not found: {hotline_id}")
            return False
    except Exception as e:
        print(f"[DB] ✗ Error deleting hotline: {str(e)}")
        return False

def get_hotline(hotline_id):
    try:

        hotline = get_collection("hotlines").find_one({"_id": ObjectId(hotline_id)})

        if hotline:
            hotline['_id'] = str(hotline['_id'])
            print(f"[DB] ✓ Hotline found: {hotline_id}")
            return hotline
        else:
            print(f"[DB] ✗ Hotline not found: {hotline_id}")
            return None
    except Exception as e:
        print(f"[DB] ✗ Error getting hotline: {str(e)}")
        return None

def get_registered_devices_for_user(user_email, org_id=None):
    """Get all devices registered to an organization (or by owner if no org)."""
    def op(col, owner, oid):
        query = {}
        if oid:
            query["org_id"] = oid
        else:
            query["owner"] = owner
        devices = list(col.find(query))
        for d in devices:
            d['_id'] = str(d['_id'])
        return devices
    res = _db_op("devices", op, user_email, org_id)
    return res or []

def is_device_registered(device_id, user_email):
    device = get_collection("devices").find_one({
        "device_id": device_id,
        "owner": user_email
    })
    return device is not None

def validate_device_access(device_id, device_key, user_email):
    device = get_collection("devices").find_one({
        "device_id": device_id,
        "device_key": device_key,
        "owner": user_email
    })
    return device is not None

def get_user_receiver_devices(user_email):
    """Get all receiver devices for a user"""
    try:
        receivers = list(get_collection("devices").find({
            "owner": user_email,
            "type": "receiver"
        }))
        return [r['device_id'] for r in receivers]
    except Exception as e:
        print(f"[DB] ✗ Error getting receivers: {e}")
        return []

def get_lifevest_access_for_user(user_email):
    """Get life vest IDs that user can access (via their receivers)"""
    try:
        receivers = get_user_receiver_devices(user_email)
        if not receivers:
            return []

        accessible_lifevests = set()

        for receiver_id in receivers:
            telemetry = get_telemetry(receiver_id)
            if telemetry and 'data' in telemetry:
                data = telemetry['data']
                if 'lora' in data and 'last_received_from' in data['lora']:
                    lv_id = data['lora']['last_received_from']
                    if lv_id and lv_id != 'None' and lv_id != '':
                        accessible_lifevests.add(lv_id)

        registered_lifevests = list(get_collection("devices").find({
            "owner": user_email,
            "type": "lifevest"
        }))

        for lv in registered_lifevests:
            accessible_lifevests.add(lv['device_id'])

        return list(accessible_lifevests)

    except Exception as e:
        print(f"[DB] ✗ Error getting lifevest access: {e}")
        return []

# Add this cleanup function at the end:

def clear_telemetry_for_device(device_id):
    """Clear telemetry data for a specific device"""
    try:
        collection = get_collection("telemetry")
        result = collection.delete_many({"device_id": device_id})
        print(f"[DB] ✓ Cleared {result.deleted_count} telemetry entries for {device_id}")
        return True
    except Exception as e:
        print(f"[DB] ✗ Error clearing telemetry: {e}")
        return False

def clear_all_telemetry():
    """Clear all telemetry data"""
    try:
        collection = get_collection("telemetry")
        result = collection.delete_many({})
        print(f"[DB] ✓ Cleared {result.deleted_count} total telemetry entries")
        return True
    except Exception as e:
        print(f"[DB] ✗ Error clearing telemetry: {e}")
        return False

# --- SYSTEM LOGS (absorbs unknown_devices, device_verifications, etc.) ---
def log_unknown_device(device_id, packet_data=None, emergency_active=False):
    """Log an unknown/unregistered device to system_logs.
    NEVER inserts into the registered devices collection."""
    try:
        collection = get_collection("system_logs")
        update_fields = {
            "log_type": "unknown_device",
            "device_id": device_id,
            "last_seen": datetime.utcnow(),
            "packet_data": packet_data or {},
        }
        if emergency_active:
            update_fields["emergency_active"] = True
            update_fields["last_emergency_at"] = datetime.utcnow()
        collection.update_one(
            {"log_type": "unknown_device", "device_id": device_id},
            {
                "$set": update_fields,
                "$setOnInsert": {
                    "first_seen": datetime.utcnow(),
                }
            },
            upsert=True
        )
        return True
    except Exception as e:
        print(f"[DB] ✗ Error logging unknown device: {e}")
        return False

def get_unknown_devices():
    """Get all unknown devices from system_logs"""
    try:
        devices = list(get_collection("system_logs").find({"log_type": "unknown_device"}))
        for d in devices:
            d['_id'] = str(d['_id'])
        return devices
    except Exception as e:
        print(f"[DB] ✗ Error getting unknown devices: {e}")
        return []

# --- WORKERS (now stored in users collection) ---
def get_worker_by_email(email):
    """Get worker/user by email from users collection (unified)"""
    try:
        user = get_collection("users").find_one({"email": email})
        if user:
            user['_id'] = str(user['_id'])
        return user
    except Exception as e:
        print(f"[DB] ✗ Error getting worker: {e}")
        return None

def create_worker(doc):
    """Create a new worker in the users collection.
    Hashes plain-text password for consistency."""
    try:
        collection = get_collection("users")
        # Hash password if provided as plain text (not already hashed)
        if 'password' in doc and doc['password'] and not _is_hashed(doc['password']):
            doc['password'] = hash_password(doc['password'])
        result = collection.insert_one(doc)
        print(f"[DB] ✓ Created worker: {result.inserted_id}")
        return result
    except Exception as e:
        print(f"[DB] ✗ Error creating worker: {e}")
        raise

def list_workers(org_id=None):
    """Get all users in an organization (management view)."""
    try:
        query = {}
        if org_id:
            query["org_id"] = org_id
        workers = list(get_collection("users").find(query))
        for w in workers:
            w['_id'] = str(w['_id'])
        return workers
    except Exception as e:
        print(f"[DB] ✗ Error listing workers: {e}")
        return []

def update_worker(worker_id, update_dict):
    """Update user/worker by ID in users collection"""
    try:
        # Hash password if being updated with plain text
        if 'password' in update_dict and update_dict['password'] and not _is_hashed(update_dict['password']):
            update_dict['password'] = hash_password(update_dict['password'])
        collection = get_collection("users")
        result = collection.update_one(
            {"_id": ObjectId(worker_id)},
            {"$set": update_dict}
        )
        return result.matched_count > 0
    except Exception as e:
        print(f"[DB] ✗ Error updating worker: {e}")
        return False

def delete_worker(worker_id):
    """Delete user/worker by ID from users collection"""
    try:
        collection = get_collection("users")
        result = collection.delete_one({"_id": ObjectId(worker_id)})
        return result.deleted_count > 0
    except Exception as e:
        print(f"[DB] ✗ Error deleting worker: {e}")
        return False

def _is_hashed(password_str):
    """Check if a password string looks like it's already hashed"""
    if not password_str:
        return False
    # Werkzeug hash (pbkdf2:sha256:..., scrypt:...)
    if password_str.startswith(('pbkdf2:', 'scrypt:')):
        return True
    # SHA256 hex digest is exactly 64 hex characters
    if len(password_str) == 64 and all(c in '0123456789abcdef' for c in password_str):
        return True
    # bcrypt hash starts with $2b$
    if password_str.startswith('$2b$'):
        return True
    return False
def update_sos_alert_status(alert_id, status, responder_data=None):
    """
    Update SOS alert with rescue response status
    Status: 'pending', 'responding', 'arrived', 'rescued', 'false_alarm'
    """
    try:
        collection = get_collection("emergencies")
        
        update_doc = {
            "rescue_status": status,
            "last_status_update": datetime.utcnow()
        }
        
        if responder_data:
            update_doc["responder"] = responder_data
        
        if status == "rescued":
            update_doc["resolved"] = True
            update_doc["resolved_at"] = datetime.utcnow()
        
        result = collection.update_one(
            {"_id": ObjectId(alert_id)},
            {"$set": update_doc}
        )
        
        print(f"[DB] ✓ Updated SOS {alert_id} status to: {status}")
        return result.matched_count > 0
        
    except Exception as e:
        print(f"[DB] ✗ Error updating SOS status: {e}")
        return False

def store_responder_location(alert_id, location_data):
    """Store responder's live location embedded in the emergency document"""
    try:
        collection = get_collection("emergencies")
        
        result = collection.update_one(
            {"_id": ObjectId(alert_id)},
            {"$set": {
                "responder_location": {
                    "location": location_data,
                    "timestamp": datetime.utcnow()
                }
            }}
        )
        
        return result.acknowledged
        
    except Exception as e:
        print(f"[DB] ✗ Error storing responder location: {e}")
        return False

def get_responder_location(alert_id):
    """Get latest responder location from the emergency document"""
    try:
        collection = get_collection("emergencies")
        emergency = collection.find_one({"_id": ObjectId(alert_id)})
        
        if emergency and 'responder_location' in emergency:
            location = emergency['responder_location']
            location['_id'] = str(emergency['_id'])
            location['alert_id'] = alert_id
            
            # Check if location is stale (>30 seconds old)
            if 'timestamp' in location:
                age = datetime.utcnow() - location['timestamp']
                location['is_stale'] = age.total_seconds() > 30
            
            return location
        
        return None
        
    except Exception as e:
        print(f"[DB] ✗ Error getting responder location: {e}")
        return None

# --- RESCUE LOGS (embedded in emergencies) ---
def add_rescue_log(alert_id, log_data):
    """Add rescue log entry to an emergency document"""
    try:
        collection = get_collection("emergencies")
        log_data['timestamp'] = datetime.utcnow()
        result = collection.update_one(
            {"_id": ObjectId(alert_id)},
            {"$set": {"rescue_log": log_data}}
        )
        return result.matched_count > 0
    except Exception as e:
        print(f"[DB] ✗ Error adding rescue log: {e}")
        return False

# --- ACCESS LOGS (embedded in emergencies) ---
def add_access_log(alert_id, access_data):
    """Add access log entry to an emergency document"""
    try:
        collection = get_collection("emergencies")
        access_data['timestamp'] = datetime.utcnow()
        result = collection.update_one(
            {"_id": ObjectId(alert_id)},
            {"$push": {"access_logs": access_data}}
        )
        return result.matched_count > 0
    except Exception as e:
        print(f"[DB] ✗ Error adding access log: {e}")
        return False

# --- TELEMETRY HISTORY ---
def get_telemetry_history(device_id, limit=50):
    """Get telemetry history for a device from the telemetry collection"""
    try:
        collection = get_collection("telemetry")
        results = list(collection.find(
            {"device_id": device_id}
        ).sort("timestamp", -1).limit(limit))
        for r in results:
            r['_id'] = str(r['_id'])
        return results
    except Exception as e:
        print(f"[DB] ✗ Error getting telemetry history: {e}")
        return []


# ═══════════════════════════════════════════════════════════════
#  ALARM HISTORY — incident audit trail
# ═══════════════════════════════════════════════════════════════
def log_alarm_event(event_data):
    """Log an alarm/incident event to alarm_history collection.
    event_data should include: device_id, device_name, event_type,
    latitude, longitude, triggered_by, hotline_contacted,
    rescue_unit, notes (all optional except device_id, event_type).
    """
    try:
        doc = {
            "device_id":          event_data.get("device_id", ""),
            "device_name":        event_data.get("device_name", ""),
            "event_type":         event_data.get("event_type", "unknown"),
            "status":             event_data.get("status", "active"),
            "latitude":           event_data.get("latitude"),
            "longitude":          event_data.get("longitude"),
            "triggered_by":       event_data.get("triggered_by", ""),
            "hotline_contacted":  event_data.get("hotline_contacted", ""),
            "rescue_unit":        event_data.get("rescue_unit", ""),
            "alert_id":           event_data.get("alert_id", ""),
            "notes":              event_data.get("notes", ""),
            "org_id":             event_data.get("org_id"),
            "timestamp":          event_data.get("timestamp", datetime.utcnow()),
            "created_at":         datetime.utcnow(),
        }
        result = get_collection("alarm_history").insert_one(doc)
        return str(result.inserted_id)
    except Exception as e:
        print(f"[DB] ✗ Error logging alarm event: {e}")
        traceback.print_exc()
        return None

def update_alarm_event(event_id, update_data):
    """Update an existing alarm event (e.g., mark resolved, add notes)."""
    try:
        update_data["updated_at"] = datetime.utcnow()
        get_collection("alarm_history").update_one(
            {"_id": ObjectId(event_id)},
            {"$set": update_data}
        )
        return True
    except Exception as e:
        print(f"[DB] ✗ Error updating alarm event: {e}")
        return False

def get_alarm_history(filters=None, limit=200, skip=0, org_id=None):
    """Get alarm history with optional filters, scoped to org.
    filters: dict with optional keys — device_id, event_type, status,
             date_from (ISO string), date_to (ISO string).
    """
    try:
        query = {}
        if org_id:
            query["org_id"] = org_id
        if filters:
            if filters.get("device_id"):
                query["device_id"] = filters["device_id"]
            if filters.get("event_type"):
                query["event_type"] = filters["event_type"]
            if filters.get("status"):
                query["status"] = filters["status"]
            if filters.get("date_from") or filters.get("date_to"):
                ts_q = {}
                if filters.get("date_from"):
                    ts_q["$gte"] = datetime.fromisoformat(filters["date_from"])
                if filters.get("date_to"):
                    ts_q["$lte"] = datetime.fromisoformat(filters["date_to"])
                query["timestamp"] = ts_q

        results = list(
            get_collection("alarm_history")
            .find(query)
            .sort("timestamp", DESCENDING)
            .skip(skip)
            .limit(limit)
        )
        for r in results:
            r["_id"] = str(r["_id"])
        return results
    except Exception as e:
        print(f"[DB] ✗ Error getting alarm history: {e}")
        traceback.print_exc()
        return []

def get_alarm_event(event_id):
    """Get a single alarm event by ID."""
    try:
        doc = get_collection("alarm_history").find_one({"_id": ObjectId(event_id)})
        if doc:
            doc["_id"] = str(doc["_id"])
        return doc
    except Exception as e:
        print(f"[DB] ✗ Error getting alarm event: {e}")
        return None

def get_alarm_history_count(filters=None, org_id=None):
    """Count alarm events matching filters, scoped to org."""
    try:
        query = {}
        if org_id:
            query["org_id"] = org_id
        if filters:
            if filters.get("device_id"):
                query["device_id"] = filters["device_id"]
            if filters.get("event_type"):
                query["event_type"] = filters["event_type"]
            if filters.get("status"):
                query["status"] = filters["status"]
        return get_collection("alarm_history").count_documents(query)
    except:
        return 0


# ═══════════════════════════════════════════════════════════════
#  LOCATION HISTORY — GPS point trail per device
# ═══════════════════════════════════════════════════════════════
def store_location_point(device_id, point_data, org_id=None):
    """Store a single GPS location point for history tracking.
    point_data: latitude, longitude, speed, status, satellite_count, etc.
    """
    try:
        doc = {
            "device_id":        device_id,
            "org_id":           org_id,
            "latitude":         point_data.get("latitude"),
            "longitude":        point_data.get("longitude"),
            "speed":            point_data.get("speed"),
            "satellite_count":  point_data.get("satellite_count", 0),
            "gsm_signal":       point_data.get("gsm_signal"),
            "battery_percent":  point_data.get("battery_percent"),
            "status":           point_data.get("status", "normal"),
            "timestamp":        point_data.get("timestamp", datetime.utcnow()),
        }
        get_collection("location_history").insert_one(doc)
        return True
    except Exception as e:
        print(f"[DB] ✗ Error storing location point: {e}")
        return False

def get_location_history(device_id, date_from=None, date_to=None, limit=500, org_id=None):
    """Get location history for a device within a date range, scoped to org."""
    try:
        query = {"device_id": device_id}
        if org_id:
            query["org_id"] = org_id
        if date_from or date_to:
            ts_q = {}
            if date_from:
                ts_q["$gte"] = datetime.fromisoformat(date_from) if isinstance(date_from, str) else date_from
            if date_to:
                ts_q["$lte"] = datetime.fromisoformat(date_to) if isinstance(date_to, str) else date_to
            query["timestamp"] = ts_q

        results = list(
            get_collection("location_history")
            .find(query)
            .sort("timestamp", DESCENDING)
            .limit(limit)
        )
        for r in results:
            r["_id"] = str(r["_id"])
        return results
    except Exception as e:
        print(f"[DB] ✗ Error getting location history: {e}")
        return []


# ═══════════════════════════════════════════════════════════════
#  LOST SIGNAL — last known location tracking
# ═══════════════════════════════════════════════════════════════
def save_last_known_location(device_id, location_data):
    """Save/update last known location when signal is lost.
    location_data: latitude, longitude, timestamp, signal_strength_at_loss
    """
    try:
        doc = {
            "device_id":                device_id,
            "latitude":                 location_data.get("latitude"),
            "longitude":                location_data.get("longitude"),
            "timestamp":                location_data.get("timestamp", datetime.utcnow()),
            "device_type":              location_data.get("device_type", "unknown"),
            "signal_strength_at_loss":  location_data.get("signal_strength_at_loss"),
            "satellite_count_at_loss":  location_data.get("satellite_count_at_loss"),
            "battery_at_loss":          location_data.get("battery_at_loss"),
            "battery_percent":          location_data.get("battery_percent"),
            "sos_status":               location_data.get("sos_status"),
            "reason":                   location_data.get("reason", "last_known"),
            "updated_at":               datetime.utcnow(),
        }
        get_collection("last_known_locations").update_one(
            {"device_id": device_id},
            {"$set": doc},
            upsert=True
        )
        return True
    except Exception as e:
        print(f"[DB] ✗ Error saving last known location: {e}")
        return False

def get_last_known_location(device_id):
    """Get last known location for a device."""
    try:
        doc = get_collection("last_known_locations").find_one({"device_id": device_id})
        if doc:
            doc["_id"] = str(doc["_id"])
        return doc
    except:
        return None

def get_all_last_known_locations():
    """Get last known locations for all devices."""
    try:
        results = list(get_collection("last_known_locations").find())
        for r in results:
            r["_id"] = str(r["_id"])
            # Normalize last_seen for frontend
            r["last_seen"] = r.get("updated_at") or r.get("timestamp")
            if r["last_seen"] and hasattr(r["last_seen"], "isoformat"):
                r["last_seen"] = r["last_seen"].isoformat()
            if r.get("updated_at") and hasattr(r["updated_at"], "isoformat"):
                r["updated_at"] = r["updated_at"].isoformat()
            if r.get("timestamp") and hasattr(r["timestamp"], "isoformat"):
                r["timestamp"] = r["timestamp"].isoformat()
        return results
    except:
        return []


# --- PASSWORD HASHING ---
try:
    import bcrypt
    HAS_BCRYPT = True
except:
    HAS_BCRYPT = False

def hash_password(password):
    """Hash password using werkzeug (matches app.py)"""
    return generate_password_hash(password)

def verify_password(password, hashed):
    """Verify password against hash - supports werkzeug, bcrypt, and legacy sha256"""
    if not hashed:
        return False
    # Werkzeug hashes (pbkdf2:sha256, scrypt, etc.)
    if hashed.startswith(('pbkdf2:', 'scrypt:')):
        return check_password_hash(hashed, password)
    # bcrypt
    if HAS_BCRYPT and hashed.startswith('$2b$'):
        try:
            return bcrypt.checkpw(password.encode('utf-8'), hashed.encode('utf-8'))
        except:
            pass
    # Legacy SHA256 fallback
    legacy_hash = hashlib.sha256(password.encode('utf-8')).hexdigest()
    return legacy_hash == hashed

# Test database connection
if __name__ == "__main__":
    try:
        import database
        print("✅ MongoDB connected:", database.mongo_client.server_info())
        
        # Test telemetry storage
        test_data = {
            "device_type": "lifevest",
            "gps": {"latitude": 13.7565, "longitude": 121.0583, "fix_status": "3D Fix"},
            "battery": {"voltage": 3.85, "percent": 75, "charging": False},
            "timestamp": datetime.utcnow()
        }
        
        result = database.store_telemetry("test_device", test_data)
        print("✅ Test telemetry stored:", result)
        
        # Verify retrieval
        retrieved = database.get_telemetry("test_device")
        print("✅ Retrieved telemetry:", retrieved)
        
    except Exception as e:
        print("❌ Database test failed:", e)
