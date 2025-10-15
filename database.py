from pymongo import MongoClient
from bson import ObjectId
from bson.objectid import ObjectId
from datetime import datetime
import os

mongo_uri = os.getenv("MONGODB_URI", "mongodb://localhost:27017")
mongo_client = MongoClient(mongo_uri)
mongo_db = mongo_client["gps_tracking_db"]

def get_collection(name):
    return mongo_db[name]

# --- USERS ---
def create_user(user_data):
    return get_collection("users").insert_one(user_data)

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

def create_user(email, password_hash, role=None):
    doc = {
        "email": email,
        "password": password_hash,
        "role": role or "worker",
        "created_at": datetime.utcnow()
    }
    return get_collection("users").insert_one(doc)

def ensure_initial_admin(email):
    if get_collection("users").count_documents({}) == 0:
        from werkzeug.security import generate_password_hash
        create_user(email, generate_password_hash("admin123"), role="admin")

# --- COMPANIES ---
def create_company(company_data):
    return get_collection("companies").insert_one(company_data)

def get_company_by_id(company_id):
    return get_collection("companies").find_one({"_id": company_id})

def update_company(company_id, update_data):
    return get_collection("companies").update_one({"_id": company_id}, {"$set": update_data})

def delete_company(company_id):
    return get_collection("companies").delete_one({"_id": company_id})

# --- DEVICES ---
def create_device(device_data):
    return get_collection("devices").insert_one(device_data)

def get_device_by_id(device_id_str):
    return get_collection("devices").find_one({"device_id": device_id_str})

def get_devices_by_owner(owner_email):
    return list(get_collection("devices").find({"owner": owner_email}))

def get_all_devices():
    return list(get_collection("devices").find({}))

def update_device(device_id_str, update_data):
    return get_collection("devices").update_one({"device_id": device_id_str}, {"$set": update_data})

def delete_device(device_id_str):
    return get_collection("devices").delete_one({"device_id": device_id_str})

def validate_device(device_id):
    """Validate device exists in MongoDB"""
    return get_collection("devices").find_one({"device_id": device_id})

def update_device_status(device_id, status):
    """Update device online/offline status"""
    return get_collection("devices").update_one(
        {"device_id": device_id},
        {
            "$set": {
                "status": status,
                "last_seen": datetime.utcnow()
            }
        }
    )

# --- TELEMETRY ---
def save_telemetry(device_id, data):
    """Save/update device telemetry data"""
    telemetry_data = {
        "device_id": device_id,
        "timestamp": datetime.utcnow(),
        "data": data
    }
    
    # Upsert: update if exists, insert if not
    return get_collection("telemetry").update_one(
        {"device_id": device_id},
        {"$set": telemetry_data},
        upsert=True
    )

def get_telemetry(device_id):
    """Get latest telemetry for a device"""
    return get_collection("telemetry").find_one({"device_id": device_id})

def get_all_telemetry():
    """Get latest telemetry for all devices"""
    return list(get_collection("telemetry").find({}))

def get_telemetry_history(device_id, limit=100):
    """Get telemetry history for a device"""
    return list(get_collection("telemetry_history").find(
        {"device_id": device_id}
    ).sort("timestamp", -1).limit(limit))

def save_telemetry_history(device_id, data):
    """Save telemetry to history (for time-series data)"""
    doc = {
        "device_id": device_id,
        "timestamp": datetime.utcnow(),
        "data": data
    }
    return get_collection("telemetry_history").insert_one(doc)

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
    return get_collection("sos_alerts").insert_one(doc)

def get_sos_alerts(resolved=None, limit=100):
    """Get SOS alerts (optionally filter by resolved status)"""
    query = {}
    if resolved is not None:
        query["resolved"] = resolved
    return list(get_collection("sos_alerts").find(query).sort("timestamp", -1).limit(limit))

def get_sos_alert_by_id(alert_id):
    """Get specific SOS alert"""
    return get_collection("sos_alerts").find_one({"_id": ObjectId(alert_id)})

def resolve_sos_alert(alert_id):
    """Mark SOS alert as resolved"""
    return get_collection("sos_alerts").update_one(
        {"_id": ObjectId(alert_id)},
        {
            "$set": {
                "resolved": True,
                "resolved_at": datetime.utcnow()
            }
        }
    )

def get_device_sos_alerts(device_id, resolved=None):
    """Get SOS alerts for specific device"""
    query = {"device_id": device_id}
    if resolved is not None:
        query["resolved"] = resolved
    return list(get_collection("sos_alerts").find(query).sort("timestamp", -1))

# --- GEOFENCES ---
def create_geofence(geofence_data):
    return get_collection("geofences").insert_one(geofence_data)

def get_geofence_by_id(geofence_id):
    return get_collection("geofences").find_one({"_id": geofence_id})

def update_geofence(geofence_id, update_data):
    return get_collection("geofences").update_one({"_id": geofence_id}, {"$set": update_data})

def delete_geofence(geofence_id):
    return get_collection("geofences").delete_one({"_id": geofence_id})

# --- ALERTS ---
def create_alert(alert_data):
    return get_collection("alerts").insert_one(alert_data)

def get_alert_by_id(alert_id):
    return get_collection("alerts").find_one({"_id": alert_id})

def update_alert(alert_id, update_data):
    return get_collection("alerts").update_one({"_id": alert_id}, {"$set": update_data})

def delete_alert(alert_id):
    return get_collection("alerts").delete_one({"_id": alert_id})

# --- WORKERS ---
def create_worker(worker_data):
    return get_collection("workers").insert_one(worker_data)

def get_worker_by_email(email):
    """Get worker by email from workers collection"""
    return get_collection("workers").find_one({"email": email})

def list_workers():
    out=[]
    for d in get_collection("workers").find({}):
        out.append({
            "_id": str(d["_id"]),
            "name": d.get("name",""),
            "email": d.get("email",""),
            "phone": d.get("phone",""),
            "role": d.get("role","worker"),
            "identifier": d.get("identifier","")
        })
    return out

def update_worker(email, update_dict):
    return get_collection("workers").update_one({"email": email}, {"$set": update_dict})

def delete_worker_by_email(email):
    return get_collection("workers").delete_one({"email": email})

# --- HOTLINES ---
def get_all_hotlines():
    return list(get_collection("hotlines").find({}))

def create_hotline(hotline_data):
    return get_collection("hotlines").insert_one(hotline_data)

def update_hotline(hotline_id, update_data):
    return get_collection("hotlines").update_one({"_id": ObjectId(hotline_id)}, {"$set": update_data})

def delete_hotline(hotline_id):
    return get_collection("hotlines").delete_one({"_id": ObjectId(hotline_id)})