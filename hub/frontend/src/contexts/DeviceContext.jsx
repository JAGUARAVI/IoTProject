import React, { createContext, useContext, useState, useEffect } from 'react';
import axios from 'axios';

const DeviceContext = createContext();

export const useDevice = () => useContext(DeviceContext);

export const DeviceProvider = ({ children }) => {
  const [devices, setDevices] = useState([]);
  const [selectedDeviceId, setSelectedDeviceId] = useState(null);
  const [loading, setLoading] = useState(true);

  const fetchDevices = async () => {
    try {
      const response = await axios.get('/api/devices');
      setDevices(response.data);
      if (response.data.length > 0 && !selectedDeviceId) {
        setSelectedDeviceId(response.data[0].device_id);
      }
    } catch (error) {
      console.error("Error fetching devices:", error);
    } finally {
      setLoading(false);
    }
  };

  useEffect(() => {
    fetchDevices();
  }, []);

  const selectedDevice = devices.find(d => d.device_id === selectedDeviceId);

  return (
    <DeviceContext.Provider value={{ 
      devices, 
      selectedDeviceId, 
      setSelectedDeviceId, 
      selectedDevice,
      loading,
      refreshDevices: fetchDevices 
    }}>
      {children}
    </DeviceContext.Provider>
  );
};
