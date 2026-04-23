import React, { useState, useEffect } from 'react';
import axios from 'axios';
import Sidebar from './components/Sidebar';
import LiveMonitor from './components/LiveMonitor';
import History from './components/History';
import Settings from './components/Settings';
import { Separator, Chip } from '@heroui/react';
import { useDevice } from './contexts/DeviceContext';
import { Routes, Route, Navigate } from 'react-router-dom';

function App() {
  const { selectedDevice, loading } = useDevice();
  const [sysInfo, setSysInfo] = useState(null);

  const fetchSysInfo = async () => {
    try {
      const res = await axios.get('/api/system/info');
      if (res.data && res.data.ip) {
        setSysInfo(res.data);
      }
    } catch (e) {
      // Silent retry
    }
  };

  useEffect(() => {
    fetchSysInfo();
    const interval = setInterval(fetchSysInfo, 10000);
    return () => clearInterval(interval);
  }, []);

  const renderContent = () => (
    <Routes>
      <Route path="/" element={<Navigate to="/live" replace />} />
      <Route path="/live" element={<LiveMonitor />} />
      <Route path="/history" element={<History />} />
      <Route path="/settings" element={<Settings sysInfo={sysInfo} />} />
      <Route path="*" element={<Navigate to="/live" replace />} />
    </Routes>
  );

  if (loading || !sysInfo) {
    return (
      <div className="flex flex-col items-center justify-center h-screen bg-[#0f1219] text-primary gap-6">
        <div className="w-16 h-16 rounded-full border-4 border-primary/20 border-t-primary animate-spin shadow-[0_0_20px_rgba(0,112,243,0.3)]" />
        <div className="flex flex-col items-center gap-1 animate-pulse">
          <p className="text-sm font-black uppercase tracking-[0.3em]">Patient Hub</p>
          <p className="text-[10px] font-black text-default-400 uppercase tracking-[0.2em] mt-2">
            {!sysInfo ? 'Establishing Edge Link...' : 'Synchronizing Vital Stream...'}
          </p>
        </div>
      </div>
    );
  }

  return (
    <div className="flex h-screen bg-[#0f1219] overflow-hidden">
      <Sidebar />

      <main className="flex-1 overflow-y-auto overflow-x-hidden p-8 scroll-smooth">
        <header className="flex justify-between items-center mb-10 pb-6 border-b border-default-100/10">
          <div className="flex items-center gap-6">
            <div className="flex flex-col">
              <span className="text-[10px] font-black text-default-400 uppercase tracking-[0.2em]">Hub Internal IP</span>
              <span className="text-sm font-black tabular-nums">{sysInfo?.ip || '0.0.0.0'}</span>
            </div>
            <Separator orientation="vertical" className="h-6 bg-white/10" />
            <div className="flex flex-col">
              <span className="text-[10px] font-black text-default-400 uppercase tracking-[0.2em]">System Uptime</span>
              <span className="text-sm font-black text-primary tabular-nums uppercase">{sysInfo?.uptime || '--'}</span>
            </div>
          </div>
          <div className="flex gap-3">
            {selectedDevice && (
              <Chip className="bg-secondary/20 text-secondary shadow-lg shadow-black/20">
                <span className="font-black uppercase text-[10px] tracking-widest px-1">
                  Vitals + Anomaly Engine
                </span>
              </Chip>
            )}
            <Chip className="bg-success/20 text-success shadow-lg shadow-black/20">
              <span className="font-black uppercase text-[10px] tracking-widest px-1">
                Secure
              </span>
            </Chip>
          </div>
        </header>

        <section className="max-w-[1500px] mx-auto min-h-full">
          {renderContent()}
        </section>

        <footer className="mt-20 py-8 text-center border-t border-default-100/10">
          <div className="flex flex-col gap-2">
            <p className="text-[10px] text-default-300 font-black uppercase tracking-[0.4em]">Privacy-First Edge Hub</p>
            <p className="text-[8px] text-default-500 font-bold uppercase tracking-widest">&copy; 2026 Powered by Vitals Telemetry Engine</p>
          </div>
        </footer>
      </main>
    </div>
  );
}

export default App;
