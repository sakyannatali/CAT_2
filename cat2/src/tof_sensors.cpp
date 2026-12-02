#include "config.h"
#include "app_state.h"
#include "i2c_buses.h"
#include "tof_sensors.h"

static uint32_t lastRead=0;
static uint8_t nextRead=0;
static uint8_t readFailures[TOF_SENSOR_COUNT];
static bool tofEnabled=false;
struct RangeRequest {
  uint32_t startedMs, lastPollMs;
  bool pending, printOnCompletion;
};
static RangeRequest rangeRequest[TOF_SENSOR_COUNT];
static const uint8_t VL6180X_ADDRESS = 0x29;
static const uint32_t VL6180X_READY_TIMEOUT_MS = 80;
static const uint32_t VL6180X_POLL_INTERVAL_MS = 3;
static const uint8_t VL6180X_MAX_FAILURES = 3;
static const uint16_t VL6180X_IDENTIFICATION_MODEL_ID = 0x0000;
static const uint16_t VL6180X_IDENTIFICATION_REVISION_ID = 0x0002;
static const uint16_t VL6180X_SYSTEM_INTERRUPT_CONFIG_GPIO = 0x0014;
static const uint16_t VL6180X_SYSTEM_INTERRUPT_CLEAR = 0x0015;
static const uint16_t VL6180X_SYSTEM_FRESH_OUT_OF_RESET = 0x0016;
static const uint16_t VL6180X_SYSRANGE_START = 0x0018;
static const uint16_t VL6180X_SYSRANGE_MAX_CONVERGENCE_TIME = 0x001C;
static const uint16_t VL6180X_SYSRANGE_INTERMEASUREMENT_PERIOD = 0x001B;
static const uint16_t VL6180X_RESULT_RANGE_STATUS = 0x004D;
static const uint16_t VL6180X_RESULT_INTERRUPT_STATUS_GPIO = 0x004F;
static const uint16_t VL6180X_RESULT_RANGE_VAL = 0x0062;

static void resetSlot(uint8_t slot) {
  app.tof[slot] = {};
  rangeRequest[slot] = {};
  readFailures[slot] = 0;
}

static bool writeReg8(I2cBus bus, uint16_t reg, uint8_t value) {
  const uint8_t bytes[] = {uint8_t(reg >> 8), uint8_t(reg), value};
  return i2cTransfer(bus, VL6180X_ADDRESS, bytes, sizeof(bytes)) == I2cResult::Ok;
}

static bool readReg8(I2cBus bus, uint16_t reg, uint8_t &value) {
  const uint8_t bytes[] = {uint8_t(reg >> 8), uint8_t(reg)};
  return i2cTransfer(bus, VL6180X_ADDRESS, bytes, sizeof(bytes), &value, 1) == I2cResult::Ok;
}

static bool vl6180xLoadSettings(I2cBus bus) {
  // Keep the existing VL6180X tuning sequence. Stop at the first bus error.
  return writeReg8(bus,0x0207,0x01)&&writeReg8(bus,0x0208,0x01)&&writeReg8(bus,0x0096,0x00)&&writeReg8(bus,0x0097,0xFD)&&
         writeReg8(bus,0x00E3,0x00)&&writeReg8(bus,0x00E4,0x04)&&writeReg8(bus,0x00E5,0x02)&&writeReg8(bus,0x00E6,0x01)&&
         writeReg8(bus,0x00E7,0x03)&&writeReg8(bus,0x00F5,0x02)&&writeReg8(bus,0x00D9,0x05)&&writeReg8(bus,0x00DB,0xCE)&&
         writeReg8(bus,0x00DC,0x03)&&writeReg8(bus,0x00DD,0xF8)&&writeReg8(bus,0x009F,0x00)&&writeReg8(bus,0x00A3,0x3C)&&
         writeReg8(bus,0x00B7,0x00)&&writeReg8(bus,0x00BB,0x3C)&&writeReg8(bus,0x00B2,0x09)&&writeReg8(bus,0x00CA,0x09)&&
         writeReg8(bus,0x0198,0x01)&&writeReg8(bus,0x01B0,0x17)&&writeReg8(bus,0x01AD,0x00)&&writeReg8(bus,0x00FF,0x05)&&
         writeReg8(bus,0x0100,0x05)&&writeReg8(bus,0x0199,0x05)&&writeReg8(bus,0x01A6,0x1B)&&writeReg8(bus,0x01AC,0x3E)&&
         writeReg8(bus,0x01A7,0x1F)&&writeReg8(bus,0x0030,0x00)&&writeReg8(bus,VL6180X_SYSRANGE_MAX_CONVERGENCE_TIME,0x32)&&
         writeReg8(bus,VL6180X_SYSRANGE_INTERMEASUREMENT_PERIOD,0x09)&&writeReg8(bus,VL6180X_SYSTEM_INTERRUPT_CONFIG_GPIO,0x24)&&
         writeReg8(bus,VL6180X_SYSTEM_INTERRUPT_CLEAR,0x07)&&writeReg8(bus,VL6180X_SYSTEM_FRESH_OUT_OF_RESET,0x00);
}

static void finishRange(uint8_t slot, bool ok, bool timeout,
                        const __FlashStringHelper *error, uint8_t distance = 0) {
  TofState &sensor = app.tof[slot];
  RangeRequest &request = rangeRequest[slot];
  request.pending = false;
  sensor.valid = ok;
  sensor.timeout = timeout;
  if (ok) {
    sensor.distanceMm = distance;
    sensor.updatedMs = millis();
    readFailures[slot] = 0;
  } else {
    ++readFailures[slot];
    Serial.print(F("ToF ")); Serial.print(slot + 1);
    Serial.print(F(": ")); Serial.println(error);
    if (readFailures[slot] >= VL6180X_MAX_FAILURES) {
      sensor.initialized = false;
      Serial.println(F("ToF polling stopped. Use 'tof scan' to retry."));
    }
  }
  if (request.printOnCompletion) {
    request.printOnCompletion = false;
    tofSensorsPrintStatus();
  }
}

static void startRange(uint8_t slot, bool printOnCompletion) {
  RangeRequest &request = rangeRequest[slot];
  request.printOnCompletion |= printOnCompletion;
  if (request.pending) return;
  if (!writeReg8(SKIN_SENSORS[slot].bus, VL6180X_SYSRANGE_START, 0x01)) {
    finishRange(slot, false, false, F("range start I2C error"));
    return;
  }
  const uint32_t now = millis();
  request.startedMs = request.lastPollMs = now;
  request.pending = true;
}

static void pollRange(uint8_t slot, uint32_t now) {
  RangeRequest &request = rangeRequest[slot];
  request.lastPollMs = now;
  const I2cBus bus = SKIN_SENSORS[slot].bus;
  uint8_t irq;
  if (!readReg8(bus, VL6180X_RESULT_INTERRUPT_STATUS_GPIO, irq)) {
    finishRange(slot, false, false, F("ready poll I2C error"));
    return;
  }
  if (!(irq & 0x04)) {
    if (intervalElapsed(now, request.startedMs, VL6180X_READY_TIMEOUT_MS))
      finishRange(slot, false, true, F("measurement ready timeout"));
    return;
  }
  uint8_t distance, status;
  const bool ok = readReg8(bus, VL6180X_RESULT_RANGE_VAL, distance) &&
                  readReg8(bus, VL6180X_RESULT_RANGE_STATUS, status) &&
                  writeReg8(bus, VL6180X_SYSTEM_INTERRUPT_CLEAR, 0x07);
  if (!ok) finishRange(slot, false, false, F("range read or clear I2C error"));
  else if (status >> 4) finishRange(slot, false, false, F("invalid range"));
  else finishRange(slot, true, false, nullptr, distance);
}

void tofSensorsSetEnabled(bool enabled) {
  tofEnabled = enabled;
  if (enabled) tofSensorsScan();
  else {
    for (uint8_t slot = 0; slot < TOF_SENSOR_COUNT; ++slot) resetSlot(slot);
    Serial.println(F("ToF disabled"));
  }
}

void tofSensorsScan() {
  if (!tofEnabled) {
    Serial.println(F("ToF scan skipped: disabled. Use 'tof on' to enable."));
    return;
  }
  for (uint8_t slot = 0; slot < TOF_SENSOR_COUNT; ++slot) {
    resetSlot(slot);
    const I2cBus bus = SKIN_SENSORS[slot].bus;
    TofState &sensor = app.tof[slot];
    const I2cResult probe = i2cTransfer(bus, VL6180X_ADDRESS, nullptr, 0);
    Serial.print(F("ToF ")); Serial.print(i2cBusName(bus));
    Serial.print(F(" probe 0x29: ")); Serial.println(probe == I2cResult::Ok ? F("ACK") : i2cResultText(probe));
    if (probe != I2cResult::Ok) continue;
    sensor.present = true;
    if (readReg8(bus, VL6180X_IDENTIFICATION_MODEL_ID, sensor.modelId)) {
      readReg8(bus, VL6180X_IDENTIFICATION_REVISION_ID, sensor.revisionId);
      sensor.supportedModel = sensor.modelId == 0xB4;
      if (sensor.supportedModel) sensor.initialized = vl6180xLoadSettings(bus);
    }
  }
  tofSensorsPrintStatus();
}

void tofSensorsBegin() {
  for (uint8_t slot = 0; slot < TOF_SENSOR_COUNT; ++slot) resetSlot(slot);
  Serial.println(F("ToF disabled by default. Use 'tof on' to enable."));
}

void tofSensorsService(uint32_t now) {
  if (!tofEnabled) return;
  for (uint8_t slot = 0; slot < TOF_SENSOR_COUNT; ++slot) {
    const RangeRequest &request = rangeRequest[slot];
    if (request.pending && intervalElapsed(now, request.lastPollMs, VL6180X_POLL_INTERVAL_MS))
      pollRange(slot, now);
  }
  if (!intervalElapsed(now, lastRead, TOF_READ_INTERVAL_MS)) return;
  lastRead = now;
  const uint8_t slot = nextRead;
  nextRead = (slot + 1) % TOF_SENSOR_COUNT;
  if (app.tof[slot].initialized) startRange(slot, false);
}

void tofSensorsPrintStatus() {
  Serial.print(F("ToF enabled=")); Serial.println(tofEnabled ? F("yes") : F("no"));
  for (uint8_t slot = 0; slot < TOF_SENSOR_COUNT; ++slot) {
    const TofState &sensor = app.tof[slot];
    Serial.print(F("ToF ")); Serial.print(slot + 1);
    Serial.print(F(" bus=")); Serial.print(i2cBusName(SKIN_SENSORS[slot].bus));
    Serial.print(F(" present=")); Serial.print(sensor.present ? F("yes") : F("no"));
    Serial.print(F(" model=0x")); Serial.print(sensor.modelId, HEX);
    Serial.print(F(" rev=0x")); Serial.print(sensor.revisionId, HEX);
    Serial.print(F(" supported=")); Serial.print(sensor.supportedModel ? F("yes") : F("no"));
    Serial.print(F(" init=")); Serial.print(sensor.initialized ? F("yes") : F("no"));
    Serial.print(F(" valid=")); Serial.print(sensor.valid ? F("yes") : F("no"));
    Serial.print(F(" timeout=")); Serial.print(sensor.timeout ? F("yes") : F("no"));
    Serial.print(F(" failures=")); Serial.print(readFailures[slot]);
    if (sensor.valid) { Serial.print(F(" mm=")); Serial.print(sensor.distanceMm); }
    Serial.println();
  }
}

void tofSensorsReadNow() {
  for (uint8_t i = 0; tofEnabled && i < TOF_SENSOR_COUNT; ++i) {
    const uint8_t slot = (nextRead + i) % TOF_SENSOR_COUNT;
    if (!app.tof[slot].initialized) continue;
    nextRead = (slot + 1) % TOF_SENSOR_COUNT;
    startRange(slot, true);
    return;
  }
  Serial.println(F("ToF read skipped: no initialized sensor. Use 'tof on' or 'tof scan'."));
}
