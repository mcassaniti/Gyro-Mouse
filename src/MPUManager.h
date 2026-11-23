#ifndef MPU_MANAGER_H
#define MPU_MANAGER_H

#include <Arduino.h>
#include <Wire.h>
#include <MPU6050_light.h>
#include "Config.h"

class MPUManager {
public:
  void begin();
  bool isReady();
  void update();
  
  void calibrateTare(const char* reason = "Manual");
  
  float getRawPitch();
  float getRawRoll();
  float getActivePitch();
  float getActiveRoll();
  
  float getAccX();
  float getAccY();
  float getAccZ();
  float getTemp();

  void scanI2C();
  uint32_t getConsecutiveFailures() const { return consecutiveFailures; }
  uint32_t getTotalFailures() const { return totalFailures; }

private:
  MPU6050 mpu{Wire};
  bool ready = false;
  float rawPitch = 0.0f;
  float rawRoll  = 0.0f;
  float accX     = 0.0f;
  float accY     = 0.0f;
  float accZ     = 1.0f;
  float temp     = 0.0f;

  uint32_t consecutiveFailures = 0;
  uint32_t totalFailures = 0;

  bool readRawData(int16_t* rawData);
  void triggerErrorAlert();
};

extern MPUManager Gyro;

#endif // MPU_MANAGER_H
