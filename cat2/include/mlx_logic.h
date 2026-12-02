#pragma once

#include "config.h"

static const uint8_t MLX_OBJECT_TEMPERATURE_REGISTER = 0x07;

inline uint8_t mlxReadWordPec(uint8_t address, uint8_t reg, uint8_t low, uint8_t high) {
  const uint8_t writeAddress = address << 1;
  const uint8_t bytes[] = {writeAddress, reg, (uint8_t)(writeAddress | 1), low, high};
  uint8_t crc = 0;
  for (uint8_t byte : bytes) {
    crc ^= byte;
    for (uint8_t bit = 0; bit < 8; ++bit)
      crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
  }
  return crc;
}

enum class MlxSampleError : uint8_t { None, Pec, Range };

inline MlxSampleError mlxDecodeObjectTemperature(uint8_t address, const uint8_t (&bytes)[3], float &value) {
  if (bytes[2] != mlxReadWordPec(address, MLX_OBJECT_TEMPERATURE_REGISTER, bytes[0], bytes[1]))
    return MlxSampleError::Pec;
  const uint16_t raw = (uint16_t(bytes[1]) << 8) | bytes[0];
  if (raw & 0x8000) return MlxSampleError::Range;
  const float temperature = raw * 0.02f - 273.15f;
  if (temperature <= -100.0f || temperature >= 150.0f) return MlxSampleError::Range;
  value = temperature;
  return MlxSampleError::None;
}

enum class MlxPollAction : uint8_t { Wait, Begin, Read, Recover };
struct MlxPollState {
  uint32_t lastAttemptMs;
  bool attempted, recovering;
};

inline MlxPollAction mlxPollAction(const MlxPollState &poll, uint32_t now) {
  if (!poll.attempted) return MlxPollAction::Begin;
  const uint32_t interval = poll.recovering ? TEMP_REINIT_INTERVAL_MS : MLX_READ_INTERVAL_MS;
  if (!intervalElapsed(now, poll.lastAttemptMs, interval)) return MlxPollAction::Wait;
  return poll.recovering ? MlxPollAction::Recover : MlxPollAction::Read;
}

inline void mlxRecordSample(MlxPollState &poll, TemperatureFaultState &temperature,
                            bool ok, float value, uint32_t now) {
  poll.attempted = true;
  poll.lastAttemptMs = now;
  if (ok) temperatureStateRecordSuccess(temperature, value, now);
  else temperatureStateRecordFailure(temperature, now, TEMP_FAIL_COUNT_LIMIT, TEMP_STALE_TIMEOUT_MS);
  poll.recovering = temperature.stale;
}
