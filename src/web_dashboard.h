#ifndef WEB_DASHBOARD_H
#define WEB_DASHBOARD_H

#include <Arduino.h>

const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Patient Monitor Dashboard</title>
    <style>
        :root {
            --bg-color: #0f172a;
            --surface: #1e293b;
            --text-main: #f8fafc;
            --text-muted: #94a3b8;
            --accent: #3b82f6;
            --danger: #ef4444;
            --success: #10b981;
            --border: #334155;
            --card-radius: 1rem;
        }
        
        * { box-sizing: border-box; margin: 0; padding: 0; }
        
        body {
            font-family: 'Inter', system-ui, -apple-system, sans-serif;
            background-color: var(--bg-color);
            color: var(--text-main);
            line-height: 1.5;
            padding: 2rem;
        }

        h1 {
            font-size: 2rem;
            font-weight: 700;
            margin-bottom: 2rem;
            text-align: center;
            color: var(--text-main);
            letter-spacing: -0.025em;
        }

        .dashboard {
            max-width: 1200px;
            margin: 0 auto;
            display: grid;
            grid-template-columns: repeat(auto-fit, minmax(300px, 1fr));
            gap: 1.5rem;
        }

        .card {
            background: var(--surface);
            border-radius: var(--card-radius);
            padding: 1.5rem;
            border: 1px solid var(--border);
            box-shadow: 0 4px 6px -1px rgb(0 0 0 / 0.1), 0 2px 4px -2px rgb(0 0 0 / 0.1);
            transition: transform 0.2s ease;
        }

        .card:hover {
            transform: translateY(-2px);
        }

        .card-header {
            font-size: 1.125rem;
            font-weight: 600;
            color: var(--text-muted);
            margin-bottom: 1rem;
            display: flex;
            justify-content: space-between;
            align-items: center;
        }

        .value-display {
            font-size: 3rem;
            font-weight: 700;
            display: flex;
            align-items: baseline;
            gap: 0.5rem;
        }

        .unit {
            font-size: 1.25rem;
            color: var(--text-muted);
            font-weight: 500;
        }

        .status-badge {
            padding: 0.25rem 0.75rem;
            border-radius: 9999px;
            font-size: 0.875rem;
            font-weight: 500;
            background: var(--success);
            color: white;
        }

        .status-badge.alert {
            background: var(--danger);
            animation: pulse 2s infinite;
        }

        @keyframes pulse {
            0% { opacity: 1; }
            50% { opacity: 0.7; }
            100% { opacity: 1; }
        }

        .config-section {
            grid-column: 1 / -1;
            margin-top: 1rem;
        }

        .form-group {
            margin-bottom: 1rem;
        }

        label {
            display: block;
            margin-bottom: 0.5rem;
            color: var(--text-muted);
            font-size: 0.875rem;
        }

        input[type="number"],
        input[type="text"] {
            width: 100%;
            padding: 0.75rem;
            border-radius: 0.5rem;
            border: 1px solid var(--border);
            background: var(--bg-color);
            color: var(--text-main);
            font-family: inherit;
        }

        .toggle-container {
            display: flex;
            align-items: center;
            gap: 1rem;
            margin-bottom: 1.5rem;
        }

        /* Toggle switch CSS */
        .switch {
            position: relative;
            display: inline-block;
            width: 50px;
            height: 24px;
        }
        
        .switch input { opacity: 0; width: 0; height: 0; }
        
        .slider {
            position: absolute;
            cursor: pointer;
            top: 0; left: 0; right: 0; bottom: 0;
            background-color: var(--border);
            transition: .4s;
            border-radius: 24px;
        }
        
        .slider:before {
            position: absolute;
            content: "";
            height: 16px;
            width: 16px;
            left: 4px;
            bottom: 4px;
            background-color: white;
            transition: .4s;
            border-radius: 50%;
        }
        
        input:checked + .slider { background-color: var(--accent); }
        input:checked + .slider:before { transform: translateX(26px); }

        button {
            background: var(--accent);
            color: white;
            border: none;
            padding: 0.75rem 1.5rem;
            border-radius: 0.5rem;
            font-weight: 600;
            cursor: pointer;
            transition: background 0.2s;
            width: 100%;
        }

        button:hover { background: #2563eb; }

        #alert-banner {
            display: none;
            background: rgba(239, 68, 68, 0.1);
            border: 1px solid var(--danger);
            color: #fca5a5;
            padding: 1rem;
            border-radius: var(--card-radius);
            margin-bottom: 2rem;
            text-align: center;
            font-weight: 600;
        }
    </style>
</head>
<body>
    <h1>Patient Variables Monitor</h1>
    
    <div id="alert-banner">CRITICAL CONDITION DETECTED</div>

    <div class="dashboard">
        <!-- Heart Rate Card -->
        <div class="card">
            <div class="card-header">
                <span>Heart Rate</span>
                <span id="hr-status" class="status-badge">Normal</span>
            </div>
            <div class="value-display">
                <span id="hr-val">--</span>
                <span class="unit">BPM</span>
            </div>
        </div>

        <!-- SpO2 Card -->
        <div class="card">
            <div class="card-header">
                <span>Blood Oxygen</span>
                <span id="spo2-status" class="status-badge">Normal</span>
            </div>
            <div class="value-display">
                <span id="spo2-val">--</span>
                <span class="unit">%</span>
            </div>
        </div>

        <!-- Temperature Card -->
        <div class="card">
            <div class="card-header">
                <span>Temperature</span>
                <span id="temp-status" class="status-badge">Normal</span>
            </div>
            <div class="value-display">
                <span id="temp-val">--</span>
                <span class="unit">°C</span>
            </div>
        </div>

        <!-- Configuration -->
        <div class="card config-section">
            <div class="card-header">
                <span>Alert Configuration</span>
            </div>
            
            <div class="toggle-container">
                <label class="switch">
                    <input type="checkbox" id="auto-threshold">
                    <span class="slider"></span>
                </label>
                <span>Auto-set thresholds based on trends</span>
            </div>

            <div id="manual-config">
                <div class="dashboard" style="margin-bottom: 1rem;">
                    <div class="form-group">
                        <label>Max Heart Rate (BPM)</label>
                        <input type="number" id="thr-hr-max" value="120">
                    </div>
                    <div class="form-group">
                        <label>Min Heart Rate (BPM)</label>
                        <input type="number" id="thr-hr-min" value="50">
                    </div>
                    <div class="form-group">
                        <label>Min SpO2 (%)</label>
                        <input type="number" id="thr-spo2" value="95">
                    </div>
                    <div class="form-group">
                        <label>Max Temperature (°C)</label>
                        <input type="number" id="thr-temp-max" value="38.0" step="0.1">
                    </div>
                    <div class="form-group">
                        <label>Min Temperature (°C)</label>
                        <input type="number" id="thr-temp-min" value="35.0" step="0.1">
                    </div>
                    <div class="form-group">
                        <label>Hub Update Interval (ms)</label>
                        <input type="number" id="hub-interval" value="5000" min="1000" step="500">
                    </div>
                </div>
            </div>

            <div class="form-group">
                <label>Hub Server URL</label>
                <input type="text" id="hub-url" value="http://192.168.1.100:5000" placeholder="http://192.168.1.100:5000">
            </div>

            <button onclick="saveConfig()">Save Configuration</button>
        </div>
    </div>

    <script>
        // Fetch data periodically
        setInterval(async () => {
            try {
                const res = await fetch('/api/vitals');
                const data = await res.json();
                
                document.getElementById('hr-val').innerText = data.hr_valid ? data.hr : '--';
                document.getElementById('spo2-val').innerText = data.spo2_valid ? data.spo2 : '--';
                document.getElementById('temp-val').innerText = data.temp.toFixed(1);

                updateStatus('hr-status', data.anomalies.hr);
                updateStatus('spo2-status', data.anomalies.spo2);
                updateStatus('temp-status', data.anomalies.temp);

                const hasAnomaly = data.anomalies.hr || data.anomalies.spo2 || data.anomalies.temp;
                document.getElementById('alert-banner').style.display = hasAnomaly ? 'block' : 'none';

                if(data.auto_thresh) {
                    document.getElementById('thr-hr-max').value = data.thresholds.max_hr;
                    document.getElementById('thr-hr-min').value = data.thresholds.min_hr;
                    document.getElementById('thr-spo2').value = data.thresholds.min_spo2;
                    document.getElementById('thr-temp-max').value = data.thresholds.max_temp;
                    document.getElementById('thr-temp-min').value = data.thresholds.min_temp;
                    document.getElementById('hub-interval').value = data.hub_update_interval_ms || 5000;
                }
            } catch(e) {
                console.error("Failed to fetch vitals", e);
            }
        }, 1000);

        function updateStatus(elId, isAnomaly) {
            const el = document.getElementById(elId);
            if (isAnomaly) {
                el.className = 'status-badge alert';
                el.innerText = 'Alert';
            } else {
                el.className = 'status-badge';
                el.innerText = 'Normal';
            }
        }

        // Fetch config on load
        window.addEventListener('DOMContentLoaded', async () => {
            try {
                const res = await fetch('/api/config');
                const data = await res.json();
                
                document.getElementById('auto-threshold').checked = data.auto_thresh;
                document.getElementById('thr-hr-max').value = data.thresholds.max_hr;
                document.getElementById('thr-hr-min').value = data.thresholds.min_hr;
                document.getElementById('thr-spo2').value = data.thresholds.min_spo2;
                document.getElementById('thr-temp-max').value = data.thresholds.max_temp;
                document.getElementById('thr-temp-min').value = data.thresholds.min_temp;
                document.getElementById('hub-url').value = data.hub_url || 'http://192.168.1.100:5000';
                document.getElementById('hub-interval').value = data.hub_update_interval_ms || 5000;
                toggleManualConfig();
            } catch(e) {
                console.error("Failed to fetch config", e);
            }
        });

        const autoToggle = document.getElementById('auto-threshold');
        autoToggle.addEventListener('change', toggleManualConfig);

        function toggleManualConfig() {
            const inputs = document.querySelectorAll('#manual-config input');
            inputs.forEach(input => input.disabled = autoToggle.checked);
        }

        async function saveConfig() {
            const data = {
                auto_thresh: document.getElementById('auto-threshold').checked,
                thresholds: {
                    max_hr: parseInt(document.getElementById('thr-hr-max').value),
                    min_hr: parseInt(document.getElementById('thr-hr-min').value),
                    min_spo2: parseInt(document.getElementById('thr-spo2').value),
                    max_temp: parseFloat(document.getElementById('thr-temp-max').value),
                    min_temp: parseFloat(document.getElementById('thr-temp-min').value)
                },
                hub_update_interval_ms: parseInt(document.getElementById('hub-interval').value),
                hub_url: document.getElementById('hub-url').value.trim()
            };

            try {
                await fetch('/api/config', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(data)
                });
                alert('Configuration saved!');
            } catch(e) {
                alert('Failed to save configuration');
            }
        }
    </script>
</body>
</html>
)rawliteral";

#endif
