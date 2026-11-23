#include <Arduino.h>
#include "src/Config.h"
#include "src/TouchClutch.h"
#include "src/TouchButtons.h"
#include "src/MPUManager.h"
#include "src/MouseController.h"
#include "src/SerialCLI.h"
#include "src/CrashTracker.h"

void setup() {
  // 1. Initialize Persistent Configuration from NVS Flash
  Config.begin();

  // 2. Initialize Status LED
  setStatusLED(false);

  // 3. Initialize Interactive Serial CLI & USB Handshake
  CLI.begin();

  // 4. Initialize Crash Tracker, Reset Reason History & Hardware Watchdog
  CrashTracker.begin();

  // 5. Initialize Hardware Touch Clutch, Touch Buttons & MPU-6050
  Clutch.begin();
  Buttons.begin();
  Gyro.begin();

  // 6. Initialize Native USB HID Mouse
  MousePad.begin();

  // 7. Calibration: Restore from RTC RAM across warm/watchdog/button resets, or Tare fresh on cold boot
  if (Gyro.isReady()) {
    if (CrashTracker.hasValidCalibration()) {
      Config.config.pitchOffset = CrashTracker.getSavedPitchOffset();
      Config.config.rollOffset  = CrashTracker.getSavedRollOffset();
      Serial.printf("[TARE] Calibration restored from RTC RAM: Pitch %+6.2f°, Roll %+6.2f° (Zero-delay ready!)\n\n",
                    Config.config.pitchOffset, Config.config.rollOffset);
    } else {
      delay(100);
      Gyro.calibrateTare("Boot Tare Baseline");
    }
    Serial.println(F("[READY] Gyro Mouse Base initialized and running loop!\n"));
  }
}

void loop() {
  // Feed hardware Task Watchdog Timer & update loop heartbeat
  CrashTracker.feedWatchdog();
  CrashTracker.heartbeat();

  // 1. Update Touch Clutch State & Check Multi-Tap Gestures
  CrashTracker.setBreadcrumb(BREADCRUMB_TOUCH_CLUTCH);
  Clutch.update();
  if (Clutch.checkTripleTap()) {
    Serial.println(F("\n[EVENT] Triple-Tap Detected -> Re-Zeroing Gyro Tare..."));
    CrashTracker.setBreadcrumb(BREADCRUMB_TARE_CALIBRATE);
    Gyro.calibrateTare("Triple-Tap Gesture");
    setStatusLED(true, 0, 64, 0); // Green confirmation flash
    delay(100);
  }

  // 2. Visual Clutch Status (Blue for 2x Sprint, Red for Normal Clutch, Off when disengaged)
  if (Clutch.isEngaged()) {
    if (Clutch.isSprint()) {
      setStatusLED(true, 0, 0, 64); // Blue (2x Sprint Speed)
    } else {
      setStatusLED(true, 48, 0, 0); // Red (1x Normal Speed)
    }
  } else {
    setStatusLED(false);            // Off
  }

  // 3. Update Capacitive Touch Buttons (GPIO 1 -> Btn 4, GPIO 2 -> Btn 5)
  CrashTracker.setBreadcrumb(BREADCRUMB_TOUCH_BUTTONS);
  Buttons.update();

  // 4. Update MPU Sensor Angles
  CrashTracker.setBreadcrumb(BREADCRUMB_MPU_UPDATE);
  Gyro.update();

  // 5. Process Linear Mouse Motion
  CrashTracker.setBreadcrumb(BREADCRUMB_MOUSE_PROCESS);
  MotionState state = MousePad.process(
    Gyro.getActivePitch(),
    Gyro.getActiveRoll(),
    Clutch.isEngaged(),
    Clutch.isSettling(),
    Clutch.isSprint()
  );

  // 6. Update Serial CLI, Telemetry Stream & Command Handlers
  CrashTracker.setBreadcrumb(BREADCRUMB_CLI_UPDATE);
  CLI.update(state);

  // 7. Loop Stability (100 Hz Polling Rate)
  CrashTracker.setBreadcrumb(BREADCRUMB_LOOP_DELAY);
  delay(10);
}
