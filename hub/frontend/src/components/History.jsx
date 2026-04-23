import React, { useState, useEffect } from 'react';
import axios from 'axios';
import { useDevice } from '../contexts/DeviceContext';
import { Card, Button, Separator } from '@heroui/react';
import { Line } from 'react-chartjs-2';
import {
  Chart as ChartJS,
  CategoryScale,
  LinearScale,
  PointElement,
  LineElement,
  Title,
  Tooltip,
  Legend,
  Filler
} from 'chart.js';
import { Download, RefreshCw, Calendar } from 'lucide-react';

ChartJS.register(
  CategoryScale,
  LinearScale,
  PointElement,
  LineElement,
  Title,
  Tooltip,
  Legend,
  Filler
);

const History = () => {
  const { selectedDeviceId } = useDevice();
  const [data, setData] = useState([]);
  const [loading, setLoading] = useState(true);
  const [hours, setHours] = useState(24);

  const fetchData = async () => {
    if (!selectedDeviceId) return;
    setLoading(true);
    try {
      const response = await axios.get(`/api/telemetry/${selectedDeviceId}/history?hours=${hours}&limit=1000`);
      setData(response.data.reverse());
      setLoading(false);
    } catch (error) {
      console.error("Error fetching history:", error);
    }
  };

  useEffect(() => {
    fetchData();
  }, [selectedDeviceId, hours]);

  const chartData = {
    labels: data.map(d => new Date(d.timestamp * 1000).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })),
    datasets: [
      {
        label: 'Heart Rate (BPM)',
        data: data.map(d => d.heart_rate || null),
        borderColor: 'rgb(244, 63, 94)',
        backgroundColor: 'rgba(244, 63, 94, 0.1)',
        tension: 0.4,
        fill: true,
        pointRadius: 0,
      },
      {
        label: 'SpO2 (%)',
        data: data.map(d => d.spo2 || null),
        borderColor: 'rgb(34, 197, 94)',
        backgroundColor: 'rgba(34, 197, 94, 0.1)',
        tension: 0.4,
        fill: true,
        pointRadius: 0,
      },
      {
        label: 'Temperature (C)',
        data: data.map(d => d.temperature_c || null),
        borderColor: 'rgb(245, 158, 11)',
        backgroundColor: 'rgba(245, 158, 11, 0.1)',
        tension: 0.4,
        fill: true,
        pointRadius: 0,
      }
    ]
  };

  const options = {
    responsive: true,
    maintainAspectRatio: false,
    plugins: {
      legend: { position: 'top', labels: { color: '#8899AA', font: { weight: 'bold' } } },
      tooltip: {
        mode: 'index',
        intersect: false,
        backgroundColor: '#1A2332',
        titleColor: '#8899AA',
        bodyColor: '#E8ECF0',
        borderColor: '#2A3A4A',
        borderWidth: 1
      },
    },
    scales: {
      x: { grid: { display: false }, ticks: { color: '#556677', maxTicksLimit: 12 } },
      y: { grid: { color: 'rgba(255,255,255,0.05)' }, ticks: { color: '#556677' } },
    },
  };

  return (
    <div className="flex flex-col gap-6 animate-in fade-in duration-500 pb-12">
      <Card className="border-none bg-default-50 shadow-sm overflow-hidden">
        <Card.Content className="p-4 flex flex-wrap gap-4 items-center justify-between">
          <div className="flex gap-2 bg-default-100 p-1 rounded-xl">
            {[1, 6, 12, 24, 72].map(h => (
              <Button
                key={h}
                size="sm"
                variant={hours === h ? "primary" : "default"}
                onClick={() => setHours(h)}
                className={`font-black text-[10px] min-w-[40px] ${hours === h ? 'shadow-lg' : 'border-transparent'}`}
              >
                {h}H
              </Button>
            ))}
          </div>

          <div className="flex gap-2 items-center">
            <Button size="sm" isIconOnly variant="flat" onClick={fetchData} className="bg-default-100">
              <RefreshCw size={16} />
            </Button>
            <Button size="sm" color="primary" className="font-bold text-[10px] uppercase px-4 shadow-lg shadow-primary/20" startContent={<Download size={14} />}>
              Export Data
            </Button>
          </div>
        </Card.Content>
      </Card>

      <Card className="border-none bg-default-50 shadow-sm h-[500px] overflow-hidden">
        <Card.Content className="p-6 flex flex-col h-full">
          <div className="flex justify-between items-center mb-8">
            <div className="flex items-center gap-3">
              <Calendar size={18} className="text-primary" />
              <h3 className="text-xs font-black uppercase tracking-widest text-default-600">Vital Signs Analytical Trends</h3>
            </div>
            <div className="flex gap-6">
              <div className="flex items-center gap-2"><div className="w-2 h-2 rounded-full bg-danger shadow-[0_0_8px_rgba(244,63,94,0.5)]" /><span className="text-[10px] font-black text-default-500 uppercase">HEART RATE</span></div>
              <div className="flex items-center gap-2"><div className="w-2 h-2 rounded-full bg-success shadow-[0_0_8px_rgba(34,197,94,0.5)]" /><span className="text-[10px] font-black text-default-500 uppercase">SPO2</span></div>
              <div className="flex items-center gap-2"><div className="w-2 h-2 rounded-full bg-warning shadow-[0_0_8px_rgba(245,158,11,0.5)]" /><span className="text-[10px] font-black text-default-500 uppercase">TEMPERATURE</span></div>
            </div>
          </div>
          <div className="flex-1 h-full pb-10">
            {loading ? (
              <div className="w-full h-full flex items-center justify-center italic text-default-400 text-sm font-medium">Loading historical datasets...</div>
            ) : (
              <Line data={chartData} options={options} />
            )}
          </div>
        </Card.Content>
      </Card>

      <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-4 gap-4 pb-8">
        <Card className="border-none bg-primary/5 shadow-sm overflow-hidden">
          <Card.Content className="p-4">
            <span className="text-[10px] font-black text-primary uppercase tracking-widest italic">Peak Heart Rate</span>
            <div className="text-2xl font-black mt-1 tabular-nums">{Math.max(...data.map(d => d.heart_rate || 0), 0)} <small className="text-xs text-default-400 font-bold ml-1">BPM</small></div>
          </Card.Content>
        </Card>
        <Card className="border-none bg-danger/5 shadow-sm overflow-hidden">
          <Card.Content className="p-4">
            <span className="text-[10px] font-black text-danger uppercase tracking-widest italic">Average HR</span>
            <div className="text-2xl font-black mt-1 tabular-nums">
              {Math.round(data.reduce((acc, curr) => acc + (curr.heart_rate || 0), 0) / (data.length || 1))} <small className="text-xs text-default-400 font-bold ml-1">BPM</small>
            </div>
          </Card.Content>
        </Card>
        <Card className="border-none bg-success/5 shadow-sm overflow-hidden">
          <Card.Content className="p-4">
            <span className="text-[10px] font-black text-success uppercase tracking-widest italic">Contact Ratio</span>
            <div className="text-2xl font-black mt-1 tabular-nums">
              {Math.round((data.filter(d => d.sensor_contact).length / (data.length || 1)) * 100)}%
            </div>
          </Card.Content>
        </Card>
        <Card className="border-none bg-secondary/5 shadow-sm overflow-hidden">
          <Card.Content className="p-4">
            <span className="text-[10px] font-black text-secondary uppercase tracking-widest italic">Critical Alerts</span>
            <div className="text-2xl font-black mt-1 tabular-nums">{data.filter(d => Number(d.anomaly_severity || 0) >= 2).length} <small className="text-xs text-default-400 font-bold ml-1">COUNT</small></div>
          </Card.Content>
        </Card>
      </div>
    </div>
  );
};

export default History;
