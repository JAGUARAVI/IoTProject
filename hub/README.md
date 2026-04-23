# Patient Hub Server Setup Guide

## Installation

1. **Install Python Dependencies**
```bash
sudo apt-get update
sudo apt-get install python3 python3-pip python3-venv sqlite3
cd /home/pi/patient-hub
python3 -m venv venv
source venv/bin/activate
pip install -r requirements.txt
```

2. **Create Data Directory**
```bash
sudo mkdir -p /var/lib/patient-hub
sudo chown pi:pi /var/lib/patient-hub
chmod 755 /var/lib/patient-hub
```

3. **Run the Server**
```bash
python3 hub_server.py
```

The hub will be available at: `http://raspberrypi.local:5000`

## Features

- **Local Event Storage**: SQLite database for 30+ days of events
- **Real-time Dashboard**: Web-based monitoring interface
- **Statistics**: Heart rate, SpO2, temperature, and contact analytics
- **Critical Alerts**: Immediate warning on severe anomaly conditions
- **Cloud Relay**: Optional sync to cloud service (AWS/Azure/GCP)
- **Offline Mode**: Works completely offline, local storage only

## API Endpoints

- `POST /api/events/<device_id>` - Receive event from ESP32
- `GET /api/events/<device_id>` - Get historical events
- `GET /api/stats/<device_id>` - Get device statistics
- `GET /` - Web dashboard

## Configuration

Edit `hub_server.py` to customize:
- Database location
- Listen port
- Cloud integration settings
- Notification recipients

## Running as Service

Create `/etc/systemd/system/patient-hub.service`:

```ini
[Unit]
Description=Patient Hub
After=network.target

[Service]
ExecStart=/home/pi/patient-hub/venv/bin/python3 /home/pi/patient-hub/hub_server.py
WorkingDirectory=/home/pi/patient-hub
User=pi
Restart=always

[Install]
WantedBy=multi-user.target
```

Then enable:
```bash
sudo systemctl enable patient-hub
sudo systemctl start patient-hub
```