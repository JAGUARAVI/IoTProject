import React from 'react';
import ReactDOM from 'react-dom/client';
import { BrowserRouter } from 'react-router-dom';
import App from './App';
import { DeviceProvider } from './contexts/DeviceContext';
import './index.css';

ReactDOM.createRoot(document.getElementById('root')).render(
  <React.StrictMode>
    <div className="dark text-foreground bg-background min-h-screen">
      <BrowserRouter>
        <DeviceProvider>
          <App />
        </DeviceProvider>
      </BrowserRouter>
    </div>
  </React.StrictMode>
);
