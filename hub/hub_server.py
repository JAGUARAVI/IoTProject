#!/usr/bin/env python3
"""
ESP32-S3 Patient Monitor - Raspberry Pi Hub Server
Receives real-time vitals telemetry (HR, SpO2, temperature) with anomaly metadata.
Serves as the local cloud for patient monitoring.
"""

import logging
import os
import sqlite3
import threading
import socket
import requests
from datetime import datetime, timedelta
from flask import Flask, jsonify, request, g, send_from_directory

try:
    from zeroconf import ServiceInfo, Zeroconf
    ZEROCONF_AVAILABLE = True
except ImportError:
    ZEROCONF_AVAILABLE = False
    logging.warning("zeroconf library not found. mDNS discovery will be disabled. Run 'pip install zeroconf' to enable.")

# Configure logging
logging.basicConfig(level=logging.INFO, format='%(asctime)s [%(levelname)s] %(name)s: %(message)s')
logger = logging.getLogger(__name__)

# Flask app
STATIC_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "frontend", "dist")

# We initialize without a static_folder to prevent Flask's default static route 
# from shadowing our catch-all /<path:path> route.
app = Flask(__name__, static_folder=None)

# Database setup
# Default to local data directory if not specified — avoids permission issues in /var/lib
DEFAULT_DB_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", "events.db")
DB_PATH = os.environ.get("ELDER_MONITOR_DB", DEFAULT_DB_PATH)
os.makedirs(os.path.dirname(DB_PATH), exist_ok=True)

# System Start Time
SERVER_START_TIME = datetime.now()


# ─── CORS Middleware ──────────────────────────────────────────────────────────
@app.after_request
def add_cors_headers(response):
    response.headers["Access-Control-Allow-Origin"] = "*"
    response.headers["Access-Control-Allow-Methods"] = "GET, POST, PUT, DELETE, OPTIONS"
    response.headers["Access-Control-Allow-Headers"] = "Content-Type, Authorization"
    return response


@app.before_request
def handle_preflight():
    if request.method == "OPTIONS":
        return "", 204


# ─── Database Layer ───────────────────────────────────────────────────────────
def get_db():
    if "db" not in g:
        g.db = sqlite3.connect(DB_PATH)
        g.db.row_factory = sqlite3.Row
        g.db.execute("PRAGMA journal_mode=WAL")
        g.db.execute("PRAGMA foreign_keys=ON")
    return g.db


@app.teardown_appcontext
def close_db(exception):
    db = g.pop("db", None)
    if db is not None:
        db.close()


def init_db():
    """Initialize all database tables."""
    conn = sqlite3.connect(DB_PATH)
    c = conn.cursor()

    # Devices table
    c.execute("""
        CREATE TABLE IF NOT EXISTS devices (
            device_id TEXT PRIMARY KEY,
            name TEXT DEFAULT '',
            firmware_version TEXT DEFAULT '',
            ip_address TEXT,
            sensor_mode INTEGER DEFAULT 1,
            registered_at DATETIME DEFAULT CURRENT_TIMESTAMP,
            last_seen DATETIME
        )
    """)

    # Events table
    c.execute("""
        CREATE TABLE IF NOT EXISTS events (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            timestamp DATETIME DEFAULT CURRENT_TIMESTAMP,
            device_id TEXT NOT NULL,
            event_type TEXT NOT NULL,
            heart_rate INTEGER,
            spo2 INTEGER,
            temperature_c REAL,
            anomaly_flags INTEGER,
            anomaly_severity INTEGER,
            sensor_contact INTEGER,
            buzzer_active INTEGER,
            unmanned_time INTEGER,
            FOREIGN KEY (device_id) REFERENCES devices(device_id)
        )
    """)

    # Real-time telemetry snapshots (pushed by ESP32 every ~5s)
    c.execute("""
        CREATE TABLE IF NOT EXISTS telemetry (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            timestamp DATETIME DEFAULT CURRENT_TIMESTAMP,
            device_id TEXT NOT NULL,
            sample_timestamp INTEGER DEFAULT 0,
            sensor_contact INTEGER DEFAULT 0,
            presence INTEGER DEFAULT 0,
            heart_rate INTEGER DEFAULT 0,
            spo2 INTEGER DEFAULT 0,
            temperature_c REAL DEFAULT 0,
            anomaly_flags INTEGER DEFAULT 0,
            anomaly_severity INTEGER DEFAULT 0,
            buzzer_active INTEGER DEFAULT 0,
            FOREIGN KEY (device_id) REFERENCES devices(device_id)
        )
    """)

    # Indexes for fast queries
    c.execute("CREATE INDEX IF NOT EXISTS idx_telemetry_device_ts ON telemetry(device_id, timestamp DESC)")
    c.execute("CREATE INDEX IF NOT EXISTS idx_events_device_ts ON events(device_id, timestamp DESC)")
    try:
        c.execute("ALTER TABLE telemetry ADD COLUMN spo2 INTEGER DEFAULT 0")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE telemetry ADD COLUMN temperature_c REAL DEFAULT 0")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE telemetry ADD COLUMN sensor_contact INTEGER DEFAULT 0")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE telemetry ADD COLUMN anomaly_flags INTEGER DEFAULT 0")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE telemetry ADD COLUMN anomaly_severity INTEGER DEFAULT 0")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE telemetry ADD COLUMN buzzer_active INTEGER DEFAULT 0")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE telemetry ADD COLUMN sample_timestamp INTEGER DEFAULT 0")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE events ADD COLUMN spo2 INTEGER")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE events ADD COLUMN temperature_c REAL")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE events ADD COLUMN anomaly_flags INTEGER")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE events ADD COLUMN anomaly_severity INTEGER")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE events ADD COLUMN sensor_contact INTEGER")
    except Exception:
        pass
    try:
        c.execute("ALTER TABLE events ADD COLUMN buzzer_active INTEGER")
    except Exception:
        pass
    try:
        c.execute("DROP INDEX IF EXISTS idx_sleep_device_date")
    except Exception:
        pass

    conn.commit()
    conn.close()
    logger.info("Database initialized")


# ─── API: Device Registration ────────────────────────────────────────────────
@app.route("/api/devices", methods=["POST"])
def register_device():
    data = request.json or {}
    device_id = data.get("device_id")
    if not device_id:
        return jsonify({"error": "device_id required"}), 400

    db = get_db()
    db.execute("""
        INSERT INTO devices (device_id, name, firmware_version, ip_address)
        VALUES (?, ?, ?, ?)
        ON CONFLICT(device_id) DO UPDATE SET
            name=excluded.name,
            firmware_version=excluded.firmware_version,
            ip_address=excluded.ip_address,
            last_seen=CURRENT_TIMESTAMP
    """, (device_id, data.get("name", ""), data.get("firmware_version", ""), request.remote_addr))
    db.commit()
    return jsonify({"status": "ok", "device_id": device_id}), 200


@app.route("/api/devices", methods=["GET"])
def list_devices():
    db = get_db()
    rows = db.execute("SELECT *, strftime('%s', last_seen) as last_seen_epoch FROM devices ORDER BY last_seen DESC").fetchall()
    
    now = datetime.now().timestamp()
    devices = []
    for r in rows:
        d = dict(r)
        # Device is online if seen in the last 60 seconds
        last_seen = int(d["last_seen_epoch"]) if d["last_seen_epoch"] else 0
        d["online"] = (now - last_seen) < 60
        devices.append(d)
        
    return jsonify(devices), 200


# ─── API: Real-Time Telemetry ────────────────────────────────────────────────
@app.route("/api/telemetry/<device_id>", methods=["POST"])
def receive_telemetry(device_id):
    """ESP32 pushes telemetry snapshot every ~5 seconds."""
    data = request.json or {}
    db = get_db()

    # Update device last_seen and IP address
    db.execute("UPDATE devices SET last_seen=CURRENT_TIMESTAMP, ip_address=? WHERE device_id=?", (request.remote_addr, device_id))

    heart_rate = int(data.get("heart_rate", 0) or 0)
    spo2 = int(data.get("spo2", 0) or 0)
    temperature_c = float(data.get("temperature_c", 0) or 0)
    sensor_contact = int(data.get("sensor_contact", data.get("presence", 0)) or 0)
    anomaly_flags = int(data.get("anomaly_flags", 0) or 0)
    anomaly_severity = int(data.get("anomaly_severity", 0) or 0)
    buzzer_active = int(data.get("buzzer_active", 0) or 0)
    sample_timestamp = int(data.get("timestamp", 0) or 0)

    db.execute("""
        INSERT INTO telemetry (
            device_id, sample_timestamp, sensor_contact,
            heart_rate, spo2, temperature_c, anomaly_flags, anomaly_severity,
            buzzer_active, presence
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
    """, (
        device_id,
        sample_timestamp,
        sensor_contact,
        heart_rate,
        spo2,
        temperature_c,
        anomaly_flags,
        anomaly_severity,
        buzzer_active,
        sensor_contact,
    ))
    db.commit()

    # Raise hub-side alert on critical anomalies.
    if anomaly_severity >= 2:
        logger.warning(f"CRITICAL ANOMALY from {device_id}: flags={anomaly_flags}")

    return jsonify({"status": "ok"}), 200


@app.route("/api/telemetry/<device_id>", methods=["GET"])
def get_latest_telemetry(device_id):
    """App polls latest telemetry for real-time monitoring."""
    db = get_db()
    row = db.execute(
        "SELECT *, strftime('%s', timestamp) as ts_epoch FROM telemetry WHERE device_id=? ORDER BY timestamp DESC LIMIT 1",
        (device_id,)
    ).fetchone()

    if row is None:
        return jsonify({"error": "no data"}), 404
    d = dict(row)
    d["timestamp"] = int(d.get("sample_timestamp") or d["ts_epoch"])

    return jsonify(d), 200


# ─── API: Mobile Compatibility Layer (v1) ───────────────────────────────────
@app.route("/api/v1/devices/<device_id>/vitals", methods=["GET"])
def get_vitals_v1(device_id):
    """Mobile app expects this specific path and camelCase keys."""
    db = get_db()
    row = db.execute(
        "SELECT *, strftime('%s', timestamp) as ts_epoch FROM telemetry WHERE device_id=? ORDER BY timestamp DESC LIMIT 1",
        (device_id,)
    ).fetchone()

    if row is None:
        return jsonify({"error": "no data"}), 404
    
    d = dict(row)
    hr = float(d.get("heart_rate", 0))
    rr = 0.0

    # Map to mobile app's expected camelCase keys
    return jsonify({
        "heartRate": hr,
        "breathingRate": rr,
        "confidence": float(100.0 if d.get("sensor_contact") else 0.0),
        "timestamp": datetime.fromtimestamp(int(d.get("sample_timestamp") or d["ts_epoch"])).isoformat()
    }), 200


@app.route("/api/v1/devices/<device_id>/config", methods=["POST"])
def update_config_v1(device_id):
    """Placeholder for mobile config updates."""
    # For now, just return success as the mobile app expects
    return jsonify({"status": "ok"}), 200


@app.route("/api/telemetry/<device_id>/history", methods=["GET"])
def get_telemetry_history(device_id):
    """Get telemetry history for charts and trends."""
    hours = request.args.get("hours", 24, type=int)
    limit = request.args.get("limit", 500, type=int)
    cutoff = datetime.now() - timedelta(hours=hours)
    db = get_db()
    rows = db.execute("""
        SELECT *, strftime('%s', timestamp) as ts_epoch FROM telemetry
        WHERE device_id=? AND timestamp >= ?
        ORDER BY timestamp DESC LIMIT ?
    """, (device_id, cutoff, limit)).fetchall()
    
    res = []
    for r in rows:
        d = dict(r)
        d["timestamp"] = int(d.get("sample_timestamp") or d["ts_epoch"])
        res.append(d)
    return jsonify(res), 200


# ─── API: Events (device events) ──────────────────────────────────────────────
@app.route("/api/events/<device_id>", methods=["POST"])
def receive_event(device_id):
    """Receive discrete event from ESP32 device."""
    data = request.json or {}
    db = get_db()
    db.execute("""
        INSERT INTO events (
            device_id, event_type, heart_rate, spo2, temperature_c,
            anomaly_flags, anomaly_severity, sensor_contact, buzzer_active, unmanned_time
        )
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
    """, (
        device_id,
        data.get("type", "unknown"),
        data.get("heart_rate", data.get("hr", 0)),
        data.get("spo2", 0),
        data.get("temperature_c", 0),
        data.get("anomaly_flags", 0),
        data.get("anomaly_severity", 0),
        data.get("sensor_contact", data.get("presence", 0)),
        data.get("buzzer_active", 0),
        data.get("unmanned_time"),
    ))
    db.commit()

    if int(data.get("anomaly_severity", 0) or 0) >= 2:
        logger.warning(f"CRITICAL EVENT from {device_id}!")

    return jsonify({"status": "ok"}), 200


@app.route("/api/events/<device_id>", methods=["GET"])
def get_events(device_id):
    """Get events for a device."""
    days = request.args.get("days", 7, type=int)
    cutoff = datetime.now() - timedelta(days=days)
    db = get_db()
    rows = db.execute("""
         SELECT timestamp, event_type as type,
             heart_rate as hr, spo2, temperature_c,
             anomaly_flags, anomaly_severity,
             sensor_contact as presence, buzzer_active, unmanned_time
        FROM events WHERE device_id=? AND timestamp >= ?
        ORDER BY timestamp DESC
    """, (device_id, cutoff)).fetchall()
    return jsonify([dict(r) for r in rows]), 200



# ─── API: Statistics ──────────────────────────────────────────────────────────
@app.route("/api/stats/<device_id>", methods=["GET"])
def get_stats(device_id):
    """Get aggregated statistics for a device."""
    days = request.args.get("days", 7, type=int)
    cutoff = datetime.now() - timedelta(days=days)
    db = get_db()

    telemetry = db.execute(
        "SELECT * FROM telemetry WHERE device_id=? AND timestamp >= ?",
        (device_id, cutoff)
    ).fetchall()
    events = db.execute(
        "SELECT * FROM events WHERE device_id=? AND timestamp >= ?",
        (device_id, cutoff)
    ).fetchall()

    stats = {
        "total_events": len(events),
        "critical_alerts": sum(1 for t in telemetry if int(t["anomaly_severity"] or 0) >= 2),
        "warning_alerts": sum(1 for t in telemetry if int(t["anomaly_severity"] or 0) == 1),
        "avg_heart_rate": 0,
        "avg_spo2": 0,
        "avg_temperature_c": 0,
        "presence_percentage": 0,
    }

    if telemetry:
        hrs = [t["heart_rate"] for t in telemetry if int(t["heart_rate"] or 0) > 0]
        spo2s = [t["spo2"] for t in telemetry if int(t["spo2"] or 0) > 0]
        temps = [t["temperature_c"] for t in telemetry if float(t["temperature_c"] or 0) > 0]
        contact = [t for t in telemetry if int(t["sensor_contact"] or 0) > 0]

        if hrs:
            stats["avg_heart_rate"] = sum(hrs) / len(hrs)
        if spo2s:
            stats["avg_spo2"] = sum(spo2s) / len(spo2s)
        if temps:
            stats["avg_temperature_c"] = sum(temps) / len(temps)

        stats["presence_percentage"] = (len(contact) / len(telemetry)) * 100

    return jsonify(stats), 200





# ─── API: Device Command Proxy ────────────────────────────────────────────────
@app.route("/api/proxy/<device_id>/<path:subpath>", methods=["GET", "POST"])
def proxy_to_device(device_id, subpath):
    """Proxy requests from dashboard to local ESP32 devices."""
    db = get_db()
    device = db.execute("SELECT ip_address FROM devices WHERE device_id=?", (device_id,)).fetchone()
    
    if not device or not device["ip_address"]:
        return jsonify({"error": f"Device {device_id} IP not known. Wait for it to check in."}), 404

    target_url = f"http://{device['ip_address']}/api/{subpath}"
    logger.info(f"Proxying {request.method} to {target_url}")

    try:
        if request.method == "POST":
            resp = requests.post(target_url, json=request.json, timeout=5)
        else:
            resp = requests.get(target_url, params=request.args, timeout=5)

        return (resp.content, resp.status_code, resp.headers.items())
    except Exception as e:
        logger.error(f"Proxy error: {e}")
        return jsonify({"error": f"proxy failure: {e}"}), 502
# ─── API: System Info ────────────────────────────────────────────────────────
@app.route("/api/system/info")
def get_system_info():
    """Return hub system status and statistics."""
    try:
        # Get local IP
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        local_ip = s.getsockname()[0]
        s.close()
    except Exception:
        local_ip = "127.0.0.1"

    uptime_delta = datetime.now() - SERVER_START_TIME
    days = uptime_delta.days
    hours, remainder = divmod(uptime_delta.seconds, 3600)
    minutes, _ = divmod(remainder, 60)
    uptime_str = f"{days}d {hours}h {minutes}m"

    db = get_db()
    device_count = db.execute("SELECT COUNT(*) FROM devices").fetchone()[0]
    total_telemetry = db.execute("SELECT COUNT(*) FROM telemetry").fetchone()[0]
    alerts_24h = db.execute(
        "SELECT COUNT(*) FROM events WHERE anomaly_severity >= 2 AND timestamp >= ?",
        (datetime.now() - timedelta(days=1),)
    ).fetchone()[0]

    return jsonify({
        "ip": local_ip,
        "uptime": uptime_str,
        "device_count": device_count,
        "total_data_points": total_telemetry,
        "alerts_24h": alerts_24h,
        "version": "2.0.1-PRO"
    })

@app.route("/api/system/restart", methods=["POST"])
def restart_hub():
    """Request a hub service restart."""
    logger.info("Hub restart requested via API")
    return jsonify({"status": "ok", "message": "Restarting soon..."}), 200


# ─── Telemetry Cleanup (keep last 7 days) ────────────────────────────────────
def cleanup_old_telemetry():
    """Remove telemetry older than 7 days to prevent DB bloat."""
    import time
    while True:
        time.sleep(3600)  # Run hourly
        try:
            conn = sqlite3.connect(DB_PATH)
            cutoff = datetime.now() - timedelta(days=7)
            conn.execute("DELETE FROM telemetry WHERE timestamp < ?", (cutoff,))
            conn.commit()
            conn.close()
            logger.info("Cleaned up old telemetry data")
        except Exception as e:
            logger.error(f"Cleanup error: {e}")


def register_mdns():
    if not ZEROCONF_AVAILABLE:
        logger.warning("Zeroconf not available, skipping mDNS registration.")
        return None

    try:
        # Get primary local IP
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        local_ip = s.getsockname()[0]
        s.close()

        info = ServiceInfo(
            "_http._tcp.local.",
            "Patient Hub._http._tcp.local.",
            addresses=[socket.inet_aton(local_ip)],
            port=5000,
            properties={},
            server="patient-hub.local."
        )
        zc = Zeroconf()
        zc.register_service(info)
        logger.info(f"mDNS Service registered: patient-hub.local -> {local_ip}:5000")
        return zc
    except Exception as e:
        logger.error(f"Failed to register mDNS: {e}")
        return None

# ─── React Frontend Serving ───────────────────────────────────────────────────
@app.route("/", defaults={"path": ""})
@app.route("/<path:path>")
def serve(path: str):
    """
    Serve React Single Page Application (SPA).
    - All API routes are protected and return proper 404.
    - Static assets (js, css, images, etc.) are served directly.
    - All other routes fall back to index.html for React Router.
    """
    # 1. BLOCK all API paths - never serve React for them
    if path.startswith("api/"):
        logger.debug(f"API route not matched: {path}")
        return jsonify({"error": f"API Endpoint Not Found: {path}"}), 404

    # 2. Serve static files if they physically exist in the dist folder
    if path and path != "":
        static_file_path = os.path.join(STATIC_DIR, path)
        if os.path.exists(static_file_path):
            logger.debug(f"Serving static file: {path}")
            return send_from_directory(STATIC_DIR, path)
        else:
            logger.debug(f"Static file not found: {path} -> falling back to index.html")

    # 3. For everything else (/, /live, /settings, /device/123, etc.) → serve index.html
    #    This lets React Router handle client-side routing
    try:
        if not path or path == "":
            logger.info("Serving main dashboard (index.html)")
        else:
            logger.info(f"Route '{path}' requested -> serving index.html (SPA Fallback)")
            
        return send_from_directory(STATIC_DIR, "index.html")
    except Exception as e:
        logger.error(f"Error serving index.html: {e}")
        return (
            "React build not found.<br>"
            "Please run <code>npm run build</code> in the <code>frontend</code> directory.",
            404,
        )


if __name__ == "__main__":
    init_db()

    # Start cleanup thread
    cleanup_thread = threading.Thread(target=cleanup_old_telemetry, daemon=True)
    cleanup_thread.start()

    zc = register_mdns()
    
    try:
        logger.info("Starting Patient Hub on 0.0.0.0:5000")
        app.run(host="0.0.0.0", port=5000, debug=False)
    finally:
        if zc:
            zc.unregister_all_services()
            zc.close()
            logger.info("mDNS services unregistered.")