import React from 'react';
import { Card, ProgressBar } from '@heroui/react';

const MetricCard = ({ label, value, unit, icon, color = "primary", progress, statusText }) => {
  return (
    <Card className="border-none bg-default-50 shadow-sm">
      <Card.Content className="p-4 flex flex-col gap-3">
        <div className="flex justify-between items-start">
          <div className="flex flex-col">
            <span className="text-xs font-semibold text-default-400 uppercase tracking-wider">{label}</span>
            <div className="flex items-baseline gap-1 mt-1">
              <span className="text-3xl font-bold text-default-900">{value || '--'}</span>
              <span className="text-sm font-medium text-default-500">{unit}</span>
            </div>
          </div>
          <div className={`p-2 rounded-xl bg-${color}/10 text-${color}`}>
            {icon}
          </div>
        </div>
        
        {progress !== undefined && (
          <div className="flex flex-col gap-1.5">
            <div className="flex justify-between items-center text-[10px] font-bold text-default-400">
              <span>INTENSITY</span>
              <span>{Math.round(progress)}%</span>
            </div>
            <ProgressBar 
              aria-label={`${label} progress`}
              value={progress} 
              color={color} 
              className="max-w-md"
            >
              <ProgressBar.Track>
                <ProgressBar.Fill />
              </ProgressBar.Track>
            </ProgressBar>
          </div>
        )}

        {statusText && (
          <div className="flex items-center gap-1.5">
            <div className={`w-1.5 h-1.5 rounded-full bg-${color}`} />
            <span className="text-[10px] font-bold text-default-500 uppercase tracking-tighter">
              {statusText}
            </span>
          </div>
        )}
      </Card.Content>
    </Card>
  );
};

export default MetricCard;
