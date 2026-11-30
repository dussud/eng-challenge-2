#ifndef DETECTION_H
#define DETECTION_H

// One 1-second summary from the simulator
struct Sample {
  float temperature, ph, rpm;            // measured (mean over the second)
  float setTemperature, setPh, setRpm;   // setpoints
  bool faultActive;                      // simulator's label: is a fault active?
};

// Returns true if the sample looks anomalous
bool detectAnomaly(const Sample &s);

#endif
