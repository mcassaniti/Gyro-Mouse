#include "MouseController.h"
#include <esp_private/startup_internal.h>
#include <tusb.h>

// Configure USB descriptor for Bus-Powered + Remote Wakeup BEFORE app_main()
// calls USB.begin() (required when CDCOnBoot=cdc is enabled).
ESP_SYSTEM_INIT_FN(configure_usb_remote_wakeup, SECONDARY, BIT(0), 999) {
  USB.usbAttributes(TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP);
  return ESP_OK;
}

MouseController MousePad;

void MouseController::usbEventCallback(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data) {
  (void)arg;
  if (event_base != ARDUINO_USB_EVENTS) {
    return;
  }
  arduino_usb_event_data_t* data = static_cast<arduino_usb_event_data_t*>(event_data);

  switch (event_id) {
    case ARDUINO_USB_SUSPEND_EVENT:
      MousePad.usbSuspended = true;
      MousePad.remoteWakeupEnabled = (data != nullptr) ? data->suspend.remote_wakeup_en : false;
      break;
    case ARDUINO_USB_RESUME_EVENT:
    case ARDUINO_USB_STARTED_EVENT:
    case ARDUINO_USB_STOPPED_EVENT:
      MousePad.usbSuspended = false;
      MousePad.remoteWakeupEnabled = false;
      break;
    default:
      break;
  }
}

void MouseController::begin() {
  USB.onEvent(ARDUINO_USB_ANY_EVENT, usbEventCallback);
  usbSuspended = tud_suspended();
  mouse.begin();
  USB.begin();
}

bool MouseController::isUSBSuspended() const {
  return usbSuspended || tud_suspended();
}

void MouseController::requestRemoteWakeup() {
  unsigned long now = millis();
  if (now - lastWakeupAttemptMs < 500) {
    return;
  }
  lastWakeupAttemptMs = now;
  tud_remote_wakeup();
}

void MouseController::pressButton(uint8_t b) {
  // Ignore touch buttons while USB is suspended so accidental grazes never wake the host
  if (isUSBSuspended()) {
    return;
  }
  mouse.press(b);
}

void MouseController::releaseButton(uint8_t b) {
  if (isUSBSuspended()) {
    return;
  }
  mouse.release(b);
}

bool MouseController::isButtonPressed(uint8_t b) {
  return mouse.isPressed(b);
}

MotionState MouseController::process(float activePitch, float activeRoll, bool isTouched, bool isSettling, bool isSprint) {
  lastMoveX = 0;
  lastMoveY = 0;

  // Apply axis inversion
  float dirRoll  = Config.config.invertRoll  ? -activeRoll  : activeRoll;
  float dirPitch = Config.config.invertPitch ? -activePitch : activePitch;

  float multiplier = isSprint ? 2.0f : 1.0f;
  targetMoveX = calculateVelocity(dirRoll, multiplier);
  targetMoveY = calculateVelocity(dirPitch, multiplier);

  if (!isTouched) {
    if (isSettling) return STATE_FROZEN_SETTLING;
    if (targetMoveX != 0 || targetMoveY != 0) return STATE_FROZEN_MOVING;
    return STATE_FROZEN_DEADZONE;
  }

  if (isSettling) {
    return STATE_SETTLING;
  }

  lastMoveX = targetMoveX;
  lastMoveY = targetMoveY;

  if (lastMoveX != 0 || lastMoveY != 0) {
    if (isUSBSuspended()) {
      requestRemoteWakeup();
    } else {
      mouse.move(lastMoveX, lastMoveY, 0);
    }
    return STATE_MOVING;
  }

  return STATE_DEADZONE;
}

int MouseController::calculateVelocity(float angle, float speedMultiplier) {
  float maxT = Config.config.maxTilt;
  float maxS = Config.config.maxSpeed * speedMultiplier;
  float dead = Config.config.deadzone;

  // Constrain angle to software limits
  if (angle > maxT) angle = maxT;
  if (angle < -maxT) angle = -maxT;

  float absAngle = abs(angle);

  // Deadzone filter: Ignore micro-tremors
  if (absAngle <= dead) return 0;

  // Active travel normalization (from deadzone to maxTilt)
  float activeRange = maxT - dead;
  if (activeRange < 0.05f) activeRange = 0.05f;

  float normalized = (absAngle - dead) / activeRange;
  if (normalized > 1.0f) normalized = 1.0f;

  // Pure Linear Speed Mapping: Convert px/sec to px/frame (100 Hz / 10ms frame)
  float speed = (normalized * maxS) / 100.0f;

  // Preserve direction sign
  if (angle < 0) speed = -speed;

  return (int)roundf(speed);
}
