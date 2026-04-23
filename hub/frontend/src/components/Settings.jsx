import React, { useState, useEffect } from 'react';
import axios from 'axios';
import { Card, Button, Switch, Input, Separator } from '@heroui/react';
import { useDevice } from '../contexts/DeviceContext';
import { Save, RefreshCw, Cpu, Settings as SettingsIcon, ShieldCheck } from 'lucide-react';

const Settings = ({ sysInfo }) => {
  const { selectedDevice, refreshDevices } = useDevice();
  const [isSaving, setIsSaving] = useState(false);
  const [hubConfig, setHubConfig] = useState({
    name: selectedDevice?.name || '',
  });

  const [hwConfig, setHwConfig] = useState(null);
  const [loadingHw, setLoadingHw] = useState(false);

  const fetchHwConfig = async () => {
    if (!selectedDevice) return;
    setLoadingHw(true);
    try {
      const res = await axios.get(`/api/proxy/${selectedDevice.device_id}/config`);
      setHwConfig(res.data);
    } catch (error) {
      console.error('Failed to fetch hardware config:', error);
    } finally {
      setLoadingHw(false);
    }
  };

  useEffect(() => {
    if (selectedDevice) {
      setHubConfig({ name: selectedDevice.name || '' });
      fetchHwConfig();
    }
  }, [selectedDevice?.device_id]);

  const updateHwField = (field, value) => {
    setHwConfig((prev) => ({ ...prev, [field]: value }));
  };

  const handleSave = async () => {
    if (!selectedDevice || !hwConfig) return;
    setIsSaving(true);
    try {
      await axios.post('/api/devices', {
        device_id: selectedDevice.device_id,
        name: hubConfig.name,
      });

      await axios.post(`/api/proxy/${selectedDevice.device_id}/config`, hwConfig);
      await refreshDevices();
      alert('Settings synchronized successfully!');
    } catch (error) {
      console.error('Save error:', error);
      alert('Failed to sync settings. Ensure device is online.');
    } finally {
      setIsSaving(false);
    }
  };

  if (!selectedDevice) {
    return (
      <div className="flex flex-col items-center justify-center h-[60vh] text-default-400 gap-4">
        <ShieldCheck size={48} className="opacity-20" />
        <p className="text-sm font-black uppercase tracking-widest">Select a device to configure</p>
      </div>
    );
  }

  return (
    <div className="max-w-5xl flex flex-col gap-8 animate-in fade-in slide-in-from-right-4 duration-500 pb-20">
      <div className="grid grid-cols-1 lg:grid-cols-2 gap-8">
        <Card className="border-none bg-default-50 shadow-sm overflow-hidden">
          <Card.Content className="p-6 flex flex-col gap-6">
            <div className="flex items-center gap-3 text-primary">
              <SettingsIcon size={18} />
              <h3 className="text-xs font-black uppercase tracking-widest">Hub Dashboard Settings</h3>
            </div>

            <div className="flex flex-col gap-1.5">
              <label className="text-[10px] font-black uppercase tracking-widest ml-1 text-default-400">Friendly Name</label>
              <Input
                value={hubConfig.name}
                onChange={(e) => setHubConfig({ ...hubConfig, name: e.target.value })}
                placeholder="e.g. Master Bedroom"
                className="bg-default-100/50"
                variant="bordered"
              />
            </div>
          </Card.Content>
        </Card>

        <Card className="border-none bg-default-50 shadow-sm overflow-hidden">
          <Card.Content className="p-6 flex flex-col gap-5">
            <div className="flex items-center gap-3 text-success">
              <Cpu size={18} />
              <h3 className="text-[10px] font-black uppercase tracking-widest">Core System Status</h3>
            </div>
            <div className="grid grid-cols-2 gap-4">
              <div className="flex flex-col bg-default-100/50 p-4 rounded-2xl border border-default-50">
                <span className="text-[9px] font-black text-default-400 uppercase tracking-widest">Hub IP</span>
                <span className="text-xs font-bold tabular-nums mt-1">{sysInfo?.ip || '0.0.0.0'}</span>
              </div>
              <div className="flex flex-col bg-default-100/50 p-4 rounded-2xl border border-default-50">
                <span className="text-[9px] font-black text-default-400 uppercase tracking-widest">Uptime</span>
                <span className="text-xs font-bold tabular-nums mt-1 uppercase">{sysInfo?.uptime || '--'}</span>
              </div>
            </div>
            <Button
              variant="flat"
              className="font-bold text-[10px] uppercase bg-default-100/50 py-5 rounded-xl mt-2"
              startContent={<RefreshCw size={14} />}
              onClick={() => axios.post('/api/system/restart').then(() => alert('Restart requested.'))}
            >
              Restart Hub Service
            </Button>
          </Card.Content>
        </Card>
      </div>

      <Card className="border-none bg-default-50 shadow-sm overflow-hidden">
        <Card.Content className="p-8 flex flex-col gap-8">
          <div className="flex justify-between items-center">
            <div className="flex items-center gap-3 text-warning">
              <Cpu size={20} />
              <h3 className="text-sm font-black uppercase tracking-widest">Device Configuration</h3>
            </div>
            {loadingHw && <div className="text-[10px] font-black uppercase animate-pulse text-primary">Fetching from Device...</div>}
          </div>

          {hwConfig ? (
            <div className="grid grid-cols-1 md:grid-cols-2 gap-8">
              <div className="flex flex-col gap-4">
                <label className="text-[10px] font-black uppercase tracking-widest text-default-400">Hub URL</label>
                <Input value={hwConfig.hub_url || ''} onChange={(e) => updateHwField('hub_url', e.target.value)} />

                <label className="text-[10px] font-black uppercase tracking-widest text-default-400">Device ID</label>
                <Input value={hwConfig.device_id || ''} onChange={(e) => updateHwField('device_id', e.target.value)} />

                <label className="text-[10px] font-black uppercase tracking-widest text-default-400">Push Interval (s)</label>
                <Input
                  type="number"
                  value={hwConfig.push_interval || 5}
                  onChange={(e) => updateHwField('push_interval', parseInt(e.target.value || '5', 10))}
                />

                <div className="flex justify-between items-center py-2 px-1">
                  <span className="text-sm font-bold">Cloud Push Enabled</span>
                  <Switch
                    isSelected={Boolean(hwConfig.cloud_push)}
                    onValueChange={(val) => updateHwField('cloud_push', val)}
                  />
                </div>

                <div className="flex justify-between items-center py-2 px-1">
                  <span className="text-sm font-bold">Buzzer Enabled</span>
                  <Switch
                    isSelected={Boolean(hwConfig.buzzer_enabled)}
                    onValueChange={(val) => updateHwField('buzzer_enabled', val)}
                  />
                </div>

                <label className="text-[10px] font-black uppercase tracking-widest text-default-400">Buzzer Warning (Hz)</label>
                <Input
                  type="number"
                  value={hwConfig.buzzer_warning_hz || 2200}
                  onChange={(e) => updateHwField('buzzer_warning_hz', parseInt(e.target.value || '2200', 10))}
                />

                <label className="text-[10px] font-black uppercase tracking-widest text-default-400">Buzzer Critical (Hz)</label>
                <Input
                  type="number"
                  value={hwConfig.buzzer_critical_hz || 2800}
                  onChange={(e) => updateHwField('buzzer_critical_hz', parseInt(e.target.value || '2800', 10))}
                />
              </div>

              <div className="flex flex-col gap-4">
                <h4 className="text-xs font-black uppercase tracking-widest text-default-500">Heart Rate Thresholds (BPM)</h4>
                <Input type="number" label="Warning Low" value={hwConfig.hr_warning_low_bpm || 55} onChange={(e) => updateHwField('hr_warning_low_bpm', parseInt(e.target.value || '55', 10))} />
                <Input type="number" label="Warning High" value={hwConfig.hr_warning_high_bpm || 100} onChange={(e) => updateHwField('hr_warning_high_bpm', parseInt(e.target.value || '100', 10))} />
                <Input type="number" label="Critical Low" value={hwConfig.hr_critical_low_bpm || 45} onChange={(e) => updateHwField('hr_critical_low_bpm', parseInt(e.target.value || '45', 10))} />
                <Input type="number" label="Critical High" value={hwConfig.hr_critical_high_bpm || 130} onChange={(e) => updateHwField('hr_critical_high_bpm', parseInt(e.target.value || '130', 10))} />

                <h4 className="text-xs font-black uppercase tracking-widest text-default-500 mt-2">SpO2 Thresholds (%)</h4>
                <Input type="number" label="Warning Low" value={hwConfig.spo2_warning_low_pct || 92} onChange={(e) => updateHwField('spo2_warning_low_pct', parseInt(e.target.value || '92', 10))} />
                <Input type="number" label="Critical Low" value={hwConfig.spo2_critical_low_pct || 88} onChange={(e) => updateHwField('spo2_critical_low_pct', parseInt(e.target.value || '88', 10))} />

                <h4 className="text-xs font-black uppercase tracking-widest text-default-500 mt-2">Temperature Thresholds (C)</h4>
                <Input type="number" step="0.1" label="Warning High" value={hwConfig.temp_warning_high_c || 38.0} onChange={(e) => updateHwField('temp_warning_high_c', parseFloat(e.target.value || '38.0'))} />
                <Input type="number" step="0.1" label="Critical High" value={hwConfig.temp_critical_high_c || 39.0} onChange={(e) => updateHwField('temp_critical_high_c', parseFloat(e.target.value || '39.0'))} />
                <Input type="number" step="0.1" label="Critical Low" value={hwConfig.temp_critical_low_c || 35.0} onChange={(e) => updateHwField('temp_critical_low_c', parseFloat(e.target.value || '35.0'))} />
              </div>
            </div>
          ) : (
            <div className="py-20 text-center text-default-400 italic text-sm">
              {!loadingHw ? 'Connect to device to load hardware settings.' : 'Synchronizing with device...'}
            </div>
          )}

          <Separator className="bg-default-100" />

          <div className="flex justify-between items-center">
            <p className="text-[10px] text-default-400 font-bold uppercase tracking-wider italic">
              * Changes apply immediately after saving.
            </p>
            <Button
              color="primary"
              className="font-black text-[11px] uppercase tracking-widest shadow-xl shadow-primary/30 px-10 py-6 rounded-2xl"
              startContent={<Save size={18} />}
              onClick={handleSave}
              isLoading={isSaving}
              disabled={!hwConfig}
            >
              Push and Sync Configuration
            </Button>
          </div>
        </Card.Content>
      </Card>
    </div>
  );
};

export default Settings;
