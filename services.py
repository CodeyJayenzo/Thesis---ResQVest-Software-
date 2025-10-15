import database
from datetime import datetime

def create_worker_account(data):
    required = ["name","email","password","role","identifier"]
    if not all(data.get(f) for f in required):
        return {"success": False, "error": "All fields required"}
    if data["role"] not in ("admin","worker"):
        return {"success": False, "error": "Invalid role"}
    if database.get_worker_by_email(data["email"]):
        return {"success": False, "error": "Email already exists"}
    worker_doc = {
        "name": data["name"].strip(),
        "email": data["email"].strip().lower(),
        "phone": data.get("phone","").strip(),
        "password": data["password"],  # TODO: hash in production
        "role": data["role"],
        "identifier": data["identifier"].strip(),  # e.g. Worker ID / Position
        "created_at": datetime.utcnow()
    }
    database.create_worker(worker_doc)
    return {"success": True}

def fetch_workers():
    return database.list_workers()

def signup_user(data):
    # Validation
    required = ["name", "phone", "email", "password", "birthday"]
    if not all(data.get(field) for field in required):
        return {"success": False, "error": "All fields required"}
    if database.get_collection("users").find_one({"email": data["email"]}):
        return {"success": False, "error": "Email already registered"}
    # after validation & insert
    res = database.get_collection("users").insert_one(data)
    return {"success": True}  # do not return res.inserted_id (ObjectId)

def login_user(data):
    user = database.get_collection("users").find_one({"email": data.get("email")})
    if not user or user.get("password") != data.get("password"):
        return {"success": False, "error": "Invalid credentials"}
    return {"success": True, "redirect": "/"}