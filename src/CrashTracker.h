#ifndef CRASH_TRACKER_H
#define CRASH_TRACKER_H

#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_idf_version.h>

// Execution Breadcrumbs (Checkpoints)
enum Breadcrumb : uint8_t {
  BREADCRUMB_NONE = 0,
  BREADCRUMB_BOOT,
  BREADCRUMB_TOUCH_CLUTCH,
  BREADCRUMB_TOUCH_BUTTONS,
  BREADCRUMB_MPU_UPDATE,
  BREADCRUMB_MOUSE_PROCESS,
  BREADCRUMB_CLI_UPDATE,
  BREADCRUMB_LOOP_DELAY,
  BREADCRUMB_TARE_CALIBRATE
};

struct CrashLogEntry {
  uint32_t bootNumber;
  uint8_t  resetReason;      // esp_reset_reason_t
  uint8_t  lastBreadcrumb;   // Breadcrumb enum
  uint32_t uptimeSeconds;    // Session uptime before reset/freeze
  uint32_t loopCount;        // Frame count before reset/freeze
};

struct CrashHistory {
  uint8_t count;
  uint8_t head;
  CrashLogEntry entries[8];
};

struct RTCCalibrationState {
  uint32_t magic;            // 0x4759524F ("GYRO")
  bool     valid;
  float    pitchOffset;
  float    rollOffset;
};

class CrashTrackerManager {
public:
  void begin();
  void initWatchdog(uint32_t timeoutMs = 3000);
  void feedWatchdog();
  
  void setBreadcrumb(Breadcrumb b);
  void heartbeat();

  bool hasValidCalibration();
  void saveCalibration(float pitch, float roll);
  float getSavedPitchOffset();
  float getSavedRollOffset();

  void printReport();
  void printHistory();
  void clearHistory();

  const char* getResetReasonName(uint8_t reason);
  const char* getBreadcrumbName(uint8_t b);

private:
  Preferences crashPrefs;
  CrashHistory history;
  esp_reset_reason_t currentResetReason;
  bool watchdogInitialized = false;

  void loadHistory();
  void saveHistory();
  void recordReset(esp_reset_reason_t reason);
};

extern CrashTrackerManager CrashTracker;

#endif // CRASH_TRACKER_H
