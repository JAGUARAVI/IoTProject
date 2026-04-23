import React, { useState, useEffect } from 'react';
import axios from 'axios';
import { useDevice } from '../contexts/DeviceContext';
import MetricCard from './MetricCard';
import { Heart, Thermometer, BellRing, AlertTriangle, Activity } from 'lucide-react';
import { Card, Skeleton, Separator } from '@heroui/react';

const LiveMonitor = () => {
  const { selectedDeviceId } = useDevice();
  const [telemetry, setTelemetry] = useState(null);
  const [loading, setLoading] = useState(true);

  const fetchTelemetry = async () => {
    if (!selectedDeviceId) return;
    try {
      const response = await axios.get(`/api/telemetry/${selectedDeviceId}`);
      setTelemetry(response.data);
      setLoading(false);
    } catch (error) {
      console.error("Error fetching telemetry:", error);
    }
  };

  useEffect(() => {
    fetchTelemetry();
    const interval = setInterval(fetchTelemetry, 3000);
    return () => clearInterval(interval);
  }, [selectedDeviceId]);

  if (loading || !telemetry) {
    return (
      <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-4 gap-4">
        {[...Array(4)].map((_, i) => (
          <Card key={i} className="h-32 border-none bg-default-50/50 shadow-sm overflow-hidden">
            <Card.Content className="p-4 flex flex-col gap-3 h-full">
              <Skeleton className="w-1/3 h-3 rounded-lg" />
              <Skeleton className="w-1/2 h-8 rounded-lg" />
              <Skeleton className="w-full h-1.5 rounded-lg mt-auto" />
            </Card.Content>
          </Card>
        ))}
      </div>
    );
  }

  const flags = Number(telemetry.anomaly_flags || 0);
  const severity = Number(telemetry.anomaly_severity || 0);
  const severityText = severity === 2 ? 'Critical' : severity === 1 ? 'Warning' : 'Normal';
  const severityColor = severity === 2 ? 'danger' : severity === 1 ? 'warning' : 'success';
  const flagNames = [];
  if (flags & 1) flagNames.push('Tachycardia');
  if (flags & 2) flagNames.push('Bradycardia');
  if (flags & 4) flagNames.push('Low SpO2');
  if (flags & 8) flagNames.push('Fever');
  if (flags & 16) flagNames.push('Hypothermia');
  const flagsLabel = flagNames.length ? flagNames.join(', ') : 'None';
  const contactPct = telemetry.sensor_contact ? 100 : 0;

  return (
    <div className="flex flex-col gap-6 animate-in fade-in duration-500">
      <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-6 gap-4">
        <MetricCard
          label="Sensor Contact"
          value={telemetry.sensor_contact ? 'Detected' : 'No Contact'}
          unit=""
          icon={<Activity size={20} />}
          color={telemetry.sensor_contact ? 'success' : 'warning'}
          progress={contactPct}
          statusText={telemetry.sensor_contact ? 'Signal locked' : 'Place finger on sensor'}
        />
        <MetricCard
          label="Heart Rate"
          value={telemetry.heart_rate}
          unit="BPM"
          icon={<Heart size={20} />}
          color="danger"
          progress={telemetry.heart_rate > 0 ? (telemetry.heart_rate / 150) * 100 : 0}
          statusText={telemetry.heart_rate > 0 ? 'Live reading' : 'No pulse sample'}
        />
        <MetricCard
          label="SpO2"
          value={telemetry.spo2 || 0}
          unit="%"
          icon={<Heart size={20} />}
          color="success"
          progress={telemetry.spo2 || 0}
          statusText={telemetry.spo2 > 92 ? 'Normal oxygenation' : 'Below threshold'}
        />
        <MetricCard
          label="Temperature"
          value={telemetry.temperature_c ? Number(telemetry.temperature_c).toFixed(1) : '--'}
          unit="C"
          icon={<Thermometer size={20} />}
          color="warning"
          progress={telemetry.temperature_c ? (Number(telemetry.temperature_c) / 45) * 100 : 0}
          statusText={telemetry.temperature_c ? 'Body temperature' : 'No sample'}
        />
        <MetricCard
          label="Anomaly Severity"
          value={severityText}
          unit=""
          icon={<AlertTriangle size={20} />}
          color={severityColor}
          progress={severity * 50}
          statusText={severity === 0 ? 'No anomaly' : 'Attention required'}
        />
        <MetricCard
          label="Buzzer"
          value={telemetry.buzzer_active ? 'ACTIVE' : 'Idle'}
          unit=""
          icon={<BellRing size={20} />}
          color={telemetry.buzzer_active ? 'danger' : 'success'}
          progress={telemetry.buzzer_active ? 100 : 0}
          statusText={telemetry.buzzer_active ? 'Audible alert on' : 'No audible alert'}
        />
      </div>

      <div className="grid grid-cols-1 gap-6">
        <Card className="border-none bg-default-50 shadow-sm overflow-hidden">
          <Card.Content className="p-6 flex flex-col gap-6 h-full">
            <div className="flex justify-between items-center text-secondary">
              <span className="text-xs font-bold uppercase tracking-widest">Anomaly Detail</span>
              <AlertTriangle size={20} />
            </div>

            <div className="flex justify-between items-center bg-default-100/50 p-3 rounded-xl border border-default-50">
              <span className="text-sm font-semibold text-default-500">Anomaly Flags</span>
              <span className="text-sm font-black text-secondary tracking-tight text-right">{flagsLabel}</span>
            </div>

            <div className="flex justify-between items-center bg-default-100/50 p-3 rounded-xl border border-default-50">
              <span className="text-sm font-semibold text-default-500">Sample Timestamp</span>
              <span className="text-sm font-black text-default-800 tabular-nums">
                {telemetry.timestamp ? new Date(telemetry.timestamp * 1000).toLocaleString() : '--'}
              </span>
            </div>

            <Separator className="mt-auto" />
            <div className="italic text-[10px] text-default-400 leading-relaxed font-medium">
              * Data refreshed every 3 seconds from MAX30102 + LM35 telemetry.
            </div>
          </Card.Content>
        </Card>
      </div>
    </div>
  );
};

export default LiveMonitor;
