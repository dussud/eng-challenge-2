#ifndef DETECTION_H
#define DETECTION_H

// One 1-second summary from the simulator
struct Sample {
  float temperature, ph, rpm;                   // measured (mean over the second)
  float setTemperature, setPh, setRpm;          // setpoints
  float heaterPwm, acidPwm, basePwm, motorPwm;  // actuator duty cycles (0-1)
  bool labelled;      // stream has fault labels (false in the unlabelled demo)
  bool faultActive;   // simulator's label: only for scoring, never for detecting
};

// Per-subsystem result
struct Detection {
  float tempScore, phScore, stirScore;   // largest |z| among the subsystem's features
  bool temperature, ph, stirring;        // alarm state (with hysteresis)
  bool any() const { return temperature || ph || stirring; }
};

// Called once per sample (1 Hz)
Detection detectAnomaly(const Sample &s);

#endif
