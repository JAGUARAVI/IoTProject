import React from 'react';
import { Select, ListBox, Card, Separator, Label, Button } from '@heroui/react';
import { useDevice } from '../contexts/DeviceContext';
import { Activity, History, Settings, Radio, ChevronDown } from 'lucide-react';
import { useLocation, useNavigate } from 'react-router-dom';

const Sidebar = () => {
  const { devices, selectedDeviceId, setSelectedDeviceId, selectedDevice } = useDevice();
  const location = useLocation();
  const navigate = useNavigate();

  const menuItems = [
    { id: 'live', label: 'Live Monitor', icon: <Activity size={20} />, path: '/live' },
    { id: 'history', label: 'History', icon: <History size={20} />, path: '/history' },
    { id: 'settings', label: 'Settings', icon: <Settings size={20} />, path: '/settings' },
  ];

  return (
    <div className="w-64 flex-shrink-0 border-r border-default-100 h-screen p-4 flex flex-col gap-6 bg-[#0f1219]">
      <div className="flex items-center gap-3 px-2">
        <div className="bg-primary/20 p-2 rounded-lg text-primary">
          <Radio size={24} />
        </div>
        <div>
          <h1 className="font-bold text-lg leading-tight uppercase tracking-tighter">Patient Hub</h1>
          <p className="text-[10px] font-bold text-default-500 uppercase tracking-widest">v1.0 Beta</p>
        </div>
      </div>

      <div className="px-2 flex flex-col gap-1.5">
        <Label className="text-[10px] font-bold text-default-400 uppercase tracking-widest ml-1">
          Select Active Device
        </Label>
        <Select
          selectedKeys={selectedDeviceId ? [selectedDeviceId] : []}
          onChange={(value) => setSelectedDeviceId(value)}
          className="w-full"
        >
          <Select.Trigger className="flex justify-between items-center bg-default-100 px-3 py-2 rounded-xl text-sm font-medium border border-transparent hover:border-default-200 transition-all">
            <Select.Value />
            <Select.Indicator>
              <ChevronDown size={14} className="text-default-400" />
            </Select.Indicator>
          </Select.Trigger>
          <Select.Popover className="bg-[#1A2332] border border-default-100 rounded-2xl shadow-[0_20px_50px_rgba(0,0,0,0.5)] p-1.5 min-w-[240px] backdrop-blur-xl">
            <ListBox className="flex flex-col gap-1">
              {devices.map((device) => (
                <ListBox.Item
                  key={device.device_id}
                  id={device.device_id}
                  textValue={device.name || device.device_id}
                  className="px-4 py-3 rounded-xl hover:bg-white/5 cursor-pointer transition-all border border-transparent hover:border-white/5 group outline-none"
                >
                  <div className="flex justify-between items-center w-full gap-4">
                    <div className="flex flex-col min-w-0 flex-1">
                      <span className="text-sm font-black text-white/90 truncate group-hover:text-primary transition-colors tracking-tight">
                        {device.name || 'Unnamed Device'}
                      </span>
                      <span className="text-[10px] font-black text-default-500 uppercase tracking-widest truncate mt-0.5">
                        {device.device_id}
                      </span>
                    </div>
                    <div
                      className={`w-2 h-2 rounded-full shrink-0 transition-all duration-500 ${device.online
                        ? 'bg-success shadow-[0_0_10px_rgba(34,197,94,0.8)] animate-pulse scale-110'
                        : 'bg-default-300 opacity-50'
                        }`}
                    />
                  </div>
                </ListBox.Item>
              ))}
            </ListBox>
          </Select.Popover>
        </Select>
      </div>

      <Separator className="bg-default-100/50" />

      <nav className="flex flex-col gap-1">
        {menuItems.map((item) => (
          <Button
            fullWidth
            key={item.id}
            onPress={() => navigate(item.path)}
            variant={location.pathname === item.path ? 'primary' : 'default'}
          >
            {item.icon}
            <span className="text-sm uppercase tracking-wide">{item.label}</span>
          </Button>
        ))}
      </nav>

      <div className="mt-auto">
        <Card className="border-none bg-default-100/30 overflow-hidden">
          <Card.Content className="p-3">
            <div className="flex items-center gap-2">
              <div className={`w-2 h-2 rounded-full ${selectedDevice ? 'bg-success animate-pulse' : 'bg-danger'}`} />
              <span className="text-[10px] font-bold uppercase tracking-wider text-default-500">
                {selectedDevice ? 'Telemetry Online' : 'No Device Linked'}
              </span>
            </div>
            {selectedDevice && (
              <p className="text-[9px] text-default-400 mt-1 font-bold">
                FW: {selectedDevice.firmware_version || '1.1.0'}
              </p>
            )}
          </Card.Content>
        </Card>
      </div>
    </div>
  );
};

export default Sidebar;
