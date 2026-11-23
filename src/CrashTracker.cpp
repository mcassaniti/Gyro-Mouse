#include "CrashTracker.h"

CrashTrackerManager CrashTracker;

#define RTC_MAGIC_CALIBRATION 0x4759524F // 'GYRO'
#define RTC_MAGIC_STATE       0x53544154 // 'STAT'

RTC_DATA_ATTR static uint32_t rtcStateMagic = 0;
RTC_DATA_ATTR static uint32_t rtcBootCount = 0;
RTC_DATA_ATTR volatile uint8_t rtcCurrentBreadcrumb = BREADCRUMB_NONE;
RTC_DATA_ATTR volatile uint32_t rtcLoopCount = 0;
RTC_DATA_ATTR volatile uint32_t rtcUptimeSeconds = 0;
RTC_DATA_ATTR static RTCCalibrationState rtcCal = { 0, false, 0.0f, 0.0f };

void CrashTrackerManager::begin() {
  currentResetReason = esp_reset_reason();
  crashPrefs.begin("gyro_crash", false);
  loadHistory();

  bool isColdPowerOn = (currentResetReason == ESP_RST_POWERON) || (rtcStateMagic != RTC_MAGIC_STATE);

  if (isColdPowerOn) {
    rtcStateMagic = RTC_MAGIC_STATE;
    rtcBootCount = 1;
    rtcCurrentBreadcrumb = BREADCRUMB_BOOT;
    rtcLoopCount = 0;
    rtcUptimeSeconds = 0;
    rtcCal.magic = 0;
    rtcCal.valid = false;
  } else {
    rtcBootCount++;
    // Record abnormal / warm resets (Watchdog, Button Reset, Panic, Brownout, etc.)
    recordReset(currentResetReason);
  }

  // Arm hardware Task Watchdog Timer
  initWatchdog(3000);

  // Print startup reset report
  printReport();

  // Reset tracking state for current session
  rtcCurrentBreadcrumb = BREADCRUMB_BOOT;
  rtcLoopCount = 0;
  rtcUptimeSeconds = 0;
}

void CrashTrackerManager::initWatchdog(uint32_t timeoutMs) {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
  esp_task_wdt_config_t twdt_config = {
    .timeout_ms = timeoutMs,
    .idle_core_mask = 0,
    .trigger_panic = true,
  };
  if (esp_task_wdt_reconfigure(&twdt_config) != ESP_OK) {
    esp_task_wdt_init(&twdt_config);
  }
  esp_task_wdt_add(NULL);
#else
  esp_task_wdt_init(timeoutMs / 1000, true);
  esp_task_wdt_add(NULL);
#endif
  watchdogInitialized = true;
}

void CrashTrackerManager::feedWatchdog() {
  if (watchdogInitialized) {
    esp_task_wdt_reset();
  }
}

void CrashTrackerManager::setBreadcrumb(Breadcrumb b) {
  rtcCurrentBreadcrumb = (uint8_t)b;
}

void CrashTrackerManager::heartbeat() {
  rtcLoopCount++;
  rtcUptimeSeconds = millis() / 1000;
}

bool CrashTrackerManager::hasValidCalibration() {
  return (currentResetReason != ESP_RST_POWERON) &&
         (rtcCal.magic == RTC_MAGIC_CALIBRATION) &&
         rtcCal.valid;
}

void CrashTrackerManager::saveCalibration(float pitch, float roll) {
  rtcCal.magic = RTC_MAGIC_CALIBRATION;
  rtcCal.valid = true;
  rtcCal.pitchOffset = pitch;
  rtcCal.rollOffset = roll;
}

float CrashTrackerManager::getSavedPitchOffset() {
  return rtcCal.pitchOffset;
}

float CrashTrackerManager::getSavedRollOffset() {
  return rtcCal.rollOffset;
}

void CrashTrackerManager::loadHistory() {
  size_t len = crashPrefs.getBytes("history", &history, sizeof(CrashHistory));
  if (len != sizeof(CrashHistory)) {
    memset(&history, 0, sizeof(CrashHistory));
  }
}

void CrashTrackerManager::saveHistory() {
  crashPrefs.putBytes("history", &history, sizeof(CrashHistory));
}

void CrashTrackerManager::recordReset(esp_reset_reason_t reason) {
  uint8_t idx = history.head;
  history.entries[idx].bootNumber     = rtcBootCount - 1;
  history.entries[idx].resetReason    = (uint8_t)reason;
  history.entries[idx].lastBreadcrumb = (uint8_t)rtcCurrentBreadcrumb;
  history.entries[idx].uptimeSeconds  = rtcUptimeSeconds;
  history.entries[idx].loopCount      = rtcLoopCount;

  history.head = (history.head + 1) % 8;
  if (history.count < 8) {
    history.count++;
  }
  saveHistory();
}

void CrashTrackerManager::clearHistory() {
  memset(&history, 0, sizeof(CrashHistory));
  saveHistory();
  Serial.println(F("[DIAGNOSTIC] Crash history cleared from NVS flash."));
}

const char* CrashTrackerManager::getResetReasonName(uint8_t reason) {
  switch ((esp_reset_reason_t)reason) {
    case ESP_RST_POWERON:   return "POWER_ON (Cable attached / cold power-on)";
    case ESP_RST_EXT:       return "BUTTON_RESET (Physical RESET button pressed)";
    case ESP_RST_SW:        return "SW_RESET (Software restart via command)";
    case ESP_RST_PANIC:     return "CRASH_PANIC (Software Exception / LoadProhibited)";
    case ESP_RST_INT_WDT:   return "INT_WDT (Interrupt watchdog timeout)";
    case ESP_RST_TASK_WDT:  return "TASK_WDT (Main loop frozen / Watchdog triggered)";
    case ESP_RST_DEEPSLEEP: return "DEEP_SLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT (Voltage dipped below 2.8V)";
    case ESP_RST_SDIO:      return "SDIO_RESET";
    default:                return "UNKNOWN";
  }
}

const char* CrashTrackerManager::getBreadcrumbName(uint8_t b) {
  switch ((Breadcrumb)b) {
    case BREADCRUMB_NONE:            return "NONE";
    case BREADCRUMB_BOOT:            return "BOOT_INITIALIZATION";
    case BREADCRUMB_TOUCH_CLUTCH:    return "TOUCH_CLUTCH (GPIO 6 read)";
    case BREADCRUMB_TOUCH_BUTTONS:   return "TOUCH_BUTTONS (GPIO 1/2 read)";
    case BREADCRUMB_MPU_UPDATE:      return "MPU_UPDATE (I2C Gyro/Accel read)";
    case BREADCRUMB_MOUSE_PROCESS:   return "MOUSE_PROCESS (USB HID movement send)";
    case BREADCRUMB_CLI_UPDATE:      return "CLI_UPDATE (USB CDC serial command)";
    case BREADCRUMB_LOOP_DELAY:      return "LOOP_DELAY (Sleep / 100Hz frame rate)";
    case BREADCRUMB_TARE_CALIBRATE:  return "TARE_CALIBRATE (Averaging samples)";
    default:                         return "UNKNOWN";
  }
}

void CrashTrackerManager::printReport() {
  Serial.println(F("\n================================================================="));
  Serial.println(F("              SYSTEM BOOT & DIAGNOSTIC REPORT                   "));
  Serial.println(F("================================================================="));
  Serial.printf("  Current Boot Number : #%u\n", rtcBootCount);
  Serial.printf("  Current Reset Reason: %s\n", getResetReasonName(currentResetReason));

  if (currentResetReason == ESP_RST_EXT) {
    Serial.printf("  Prior State Before Reset Button Press:\n");
    Serial.printf("    - Last Checkpoint: %s\n", getBreadcrumbName(rtcCurrentBreadcrumb));
    Serial.printf("    - Session Uptime : %u seconds (Loop #%u)\n", rtcUptimeSeconds, rtcLoopCount);
  } else if (currentResetReason == ESP_RST_TASK_WDT || currentResetReason == ESP_RST_PANIC || currentResetReason == ESP_RST_BROWNOUT) {
    Serial.printf("  Crash Details from Previous Session:\n");
    Serial.printf("    - Failed at Subsystem: %s\n", getBreadcrumbName(rtcCurrentBreadcrumb));
    Serial.printf("    - Uptime Before Drop : %u seconds (Loop #%u)\n", rtcUptimeSeconds, rtcLoopCount);
  }

  if (hasValidCalibration()) {
    Serial.printf("  Calibration Restored: YES (Pitch: %+5.2f°, Roll: %+5.2f° from RTC RAM)\n",
                  rtcCal.pitchOffset, rtcCal.rollOffset);
  } else {
    Serial.println(F("  Calibration Restored: NO (Cold boot or first power-on -> Fresh Tare)"));
  }
  Serial.println(F("=================================================================\n"));
}

void CrashTrackerManager::printHistory() {
  Serial.println(F("\n================================================================="));
  Serial.println(F("           SYSTEM RESET & CRASH HISTORY (Last 8 Entries)        "));
  Serial.println(F("================================================================="));
  if (history.count == 0) {
    Serial.println(F("  No abnormal resets or crashes recorded yet. System running clean."));
    Serial.println(F("=================================================================\n"));
    return;
  }

  Serial.println(F(" # | Boot | Reason / Event           | Uptime | Last Checkpoint (Freeze/Crash)"));
  Serial.println(F("---+------+--------------------------+--------+--------------------------------"));

  for (uint8_t i = 0; i < history.count; i++) {
    // Read from oldest to newest in circular buffer
    int idx = (history.head - history.count + i + 8) % 8;
    CrashLogEntry &e = history.entries[idx];

    const char* reasonShort = "UNKNOWN";
    switch ((esp_reset_reason_t)e.resetReason) {
      case ESP_RST_EXT:      reasonShort = "BUTTON_RESET"; break;
      case ESP_RST_TASK_WDT: reasonShort = "TASK_WATCHDOG"; break;
      case ESP_RST_PANIC:    reasonShort = "CRASH_PANIC"; break;
      case ESP_RST_BROWNOUT: reasonShort = "BROWNOUT_VOLT"; break;
      case ESP_RST_SW:       reasonShort = "SW_RESTART"; break;
      default:               reasonShort = "OTHER"; break;
    }

    Serial.printf(" %d | #%-3u | %-24s | %5us | %s\n",
                  i + 1, e.bootNumber, reasonShort, e.uptimeSeconds, getBreadcrumbName(e.lastBreadcrumb));
  }
  Serial.println(F("=================================================================\n"));
}
