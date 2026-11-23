#include "MPUManager.h"
#include "CrashTracker.h"

MPUManager Gyro;

void MPUManager::begin() {
  pinMode(PIN_I2C_SDA, INPUT_PULLUP);
  pinMode(PIN_I2C_SCL, INPUT_PULLUP);
  
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(100000);
  Wire.setTimeOut(30); // Prevent bus hangs if ribbon cable flexes or glitches

  scanI2C();

  // Try 0x68 first, then 0x69
  mpu.setAddress(0x68);
  byte status = mpu.begin(0, 0); // gyro +-250 deg/s, accel +-2g

  if (status != 0) {
    mpu.setAddress(0x69);
    status = mpu.begin(0, 0);
  }

  if (status == 0) {
    ready = true;
    Serial.printf("[OK]   MPU-6050 initialized successfully at I2C address 0x%02X!\n", mpu.getAddress());
    int16_t rawData[7];
    if (readRawData(rawData)) {
      accX = ((float)rawData[0]) / 16384.0f;
      accY = ((float)rawData[1]) / 16384.0f;
      accZ = ((float)rawData[2]) / 16384.0f;
      temp = (((float)rawData[3]) + 12412.0f) / 340.0f;
      rawPitch = atan2(-accX, accZ) * 180.0f / PI;
      rawRoll  = atan2(-accY, accZ) * 180.0f / PI;
    }
  } else {
    ready = false;
    Serial.printf("[ERROR] MPU-6050 begin() failed with status code: %d\n", status);
    triggerErrorAlert();
  }
}

bool MPUManager::isReady() {
  return ready;
}

bool MPUManager::readRawData(int16_t* rawData) {
  Wire.beginTransmission(mpu.getAddress());
  Wire.write(MPU6050_ACCEL_OUT_REGISTER);
  uint8_t txStatus = Wire.endTransmission(false);
  if (txStatus != 0) {
    return false;
  }

  size_t bytes = Wire.requestFrom((uint8_t)mpu.getAddress(), (size_t)14);
  if (bytes != 14) {
    return false;
  }

  for (int i = 0; i < 7; i++) {
    int high = Wire.read();
    int low  = Wire.read();
    if (high < 0 || low < 0) {
      return false;
    }
    rawData[i] = (int16_t)((high << 8) | low);
  }

  // Sanity check: Check for disconnected/floating bus (all zeros or all 0xFFFF)
  if (rawData[0] == 0 && rawData[1] == 0 && rawData[2] == 0) {
    return false;
  }
  if (rawData[0] == -1 && rawData[1] == -1 && rawData[2] == -1 && rawData[3] == -1) {
    return false;
  }

  return true;
}

void MPUManager::triggerErrorAlert() {
  Serial.println(F("[ERROR] MPU-6050 communication failure (3 consecutive errors) -> Alert: 3x Purple Flash"));

  for (int i = 0; i < 3; i++) {
    setStatusLED(true, 48, 0, 48); // Vibrant Purple (Red 48 + Blue 48)
    CrashTracker.feedWatchdog();
    delay(100);
    setStatusLED(false);           // Off
    CrashTracker.feedWatchdog();
    delay(100);
  }
}

void MPUManager::update() {
  if (!ready) return;

  int16_t rawData[7];
  if (!readRawData(rawData)) {
    consecutiveFailures++;
    totalFailures++;

    if (consecutiveFailures >= 3) {
      triggerErrorAlert();
      consecutiveFailures = 0;
    }
    return; // Ignore transient glitch, preserve previous pitch/roll
  }

  // Communication successful
  consecutiveFailures = 0;

  accX = ((float)rawData[0]) / 16384.0f;
  accY = ((float)rawData[1]) / 16384.0f;
  accZ = ((float)rawData[2]) / 16384.0f;
  temp = (((float)rawData[3]) + 12412.0f) / 340.0f;

  // Left edge of chip is Top/Front of mouse:
  // Forward/Back Pitch is on -ax, Left/Right Roll is on -ay
  rawPitch = atan2(-accX, accZ) * 180.0f / PI;
  rawRoll  = atan2(-accY, accZ) * 180.0f / PI;
}

void MPUManager::calibrateTare(const char* reason) {
  if (!ready) return;

  Serial.printf("\n[TARE] Starting Tare Calibration [%s]...\n", reason);
  Serial.println(F("[TARE] Averaging resting samples over 500ms..."));

  // LED on during calibration (Amber/Orange while sampling)
  setStatusLED(true, 64, 32, 0);

  float sumP = 0.0f;
  float sumR = 0.0f;
  int validSamples = 0;
  const int targetSamples = 10;

  for (int i = 0; i < 20 && validSamples < targetSamples; i++) {
    int16_t rawData[7];
    if (readRawData(rawData)) {
      float ax = ((float)rawData[0]) / 16384.0f;
      float ay = ((float)rawData[1]) / 16384.0f;
      float az = ((float)rawData[2]) / 16384.0f;

      sumP += atan2(-ax, az) * 180.0f / PI;
      sumR += atan2(-ay, az) * 180.0f / PI;
      validSamples++;
      consecutiveFailures = 0;
    } else {
      consecutiveFailures++;
      totalFailures++;
      if (consecutiveFailures >= 3) {
        triggerErrorAlert();
        consecutiveFailures = 0;
      }
    }
    delay(50);
  }

  if (validSamples > 0) {
    Config.config.pitchOffset = sumP / validSamples;
    Config.config.rollOffset  = sumR / validSamples;
    CrashTracker.saveCalibration(Config.config.pitchOffset, Config.config.rollOffset);

    Serial.printf("[TARE] Complete (Dynamic RAM & RTC) -> Pitch Offset: %+6.2f deg | Roll Offset: %+6.2f deg\n\n",
                  Config.config.pitchOffset, Config.config.rollOffset);
  } else {
    Serial.println(F("[TARE] Calibration failed: MPU-6050 did not provide valid samples!\n"));
  }

  setStatusLED(false);
}

float MPUManager::getRawPitch() {
  return rawPitch;
}

float MPUManager::getRawRoll() {
  return rawRoll;
}

float MPUManager::getActivePitch() {
  return rawPitch - Config.config.pitchOffset;
}

float MPUManager::getActiveRoll() {
  return rawRoll - Config.config.rollOffset;
}

float MPUManager::getAccX() { return accX; }
float MPUManager::getAccY() { return accY; }
float MPUManager::getAccZ() { return accZ; }
float MPUManager::getTemp() { return temp; }

void MPUManager::scanI2C() {
  Serial.println(F("[I2C SCAN] Scanning I2C bus on GPIO 4 (SDA) & GPIO 5 (SCL)..."));
  int count = 0;
  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      Serial.printf("[I2C SCAN] -> Device found at 0x%02X", address);
      if (address == 0x68) Serial.print(F(" (MPU Default)"));
      else if (address == 0x69) Serial.print(F(" (MPU AD0 High)"));
      Serial.println();
      count++;
    }
  }
  if (count == 0) {
    Serial.println(F("[I2C SCAN] -> No I2C devices found! Check wiring and power."));
  }
}
