#include <Wire.h>
#include "i2c_buses.h"

namespace {
static_assert(SDA == HW_I2C_SDA_PIN && SCL == HW_I2C_SCL_PIN, "Unexpected hardware Wire pins");
static_assert(RIGHT_MLX_SDA_PIN != RIGHT_MLX_SCL_PIN &&
              RIGHT_MLX_SDA_PIN != SDA && RIGHT_MLX_SDA_PIN != SCL &&
              RIGHT_MLX_SCL_PIN != SDA && RIGHT_MLX_SCL_PIN != SCL &&
              RIGHT_MLX_SDA_PIN != DS18B20_PIN && RIGHT_MLX_SCL_PIN != DS18B20_PIN,
              "Software I2C must use a separate pin pair");

uint16_t wireTimeoutCount = 0;
uint16_t wireRecoveryCount = 0;
uint16_t softRecoveryCount = 0;

// Single-master, open-drain GPIO bus. External pull-ups raise both lines.
class SoftwareI2c {
 public:
  void begin() {
    release(RIGHT_MLX_SDA_PIN);
    release(RIGHT_MLX_SCL_PIN);
  }

  void recover() {
    begin();
    started = micros();
    // A disconnected slave needs no clocks. A slave stalled mid-byte can
    // release SDA within nine clocks, after which we send STOP.
    for (uint8_t i = 0; i < 9 && !digitalRead(RIGHT_MLX_SDA_PIN); ++i) {
      low(RIGHT_MLX_SCL_PIN);
      hold();
      if (!raiseClock()) break;
    }
    if (digitalRead(RIGHT_MLX_SCL_PIN) && digitalRead(RIGHT_MLX_SDA_PIN)) stop();
    begin();
  }

  I2cResult transfer(uint8_t address, const uint8_t *tx, uint8_t txLength,
                     uint8_t *rx, uint8_t rxLength) {
    started = micros();
    I2cResult result = start();
    if (result != I2cResult::Ok) return finish(result);
    const uint8_t writeAddress = address << 1;
    result = writeByte(writeAddress, I2cResult::AddressNack);
    for (uint8_t i = 0; result == I2cResult::Ok && i < txLength; ++i)
      result = writeByte(tx[i], I2cResult::DataNack);

    if (result == I2cResult::Ok && rxLength != 0) {
      result = start();  // Repeated START, with no preceding STOP.
      if (result == I2cResult::Ok) result = writeByte(writeAddress | 1, I2cResult::AddressNack);
      for (uint8_t i = 0; result == I2cResult::Ok && i < rxLength; ++i)
        if (!readByte(rx[i], i + 1 < rxLength)) result = I2cResult::Timeout;
    }
    return finish(result);
  }

 private:
  uint32_t started = 0;
  static void release(uint8_t pin) { pinMode(pin, INPUT); }
  static void low(uint8_t pin) {
    digitalWrite(pin, LOW);
    pinMode(pin, OUTPUT);
  }
  static void hold() { delayMicroseconds(SOFT_I2C_HALF_PERIOD_US); }
  bool expired() const { return (uint32_t)(micros() - started) >= SOFT_I2C_TRANSACTION_TIMEOUT_US; }
  bool raiseClock() const {
    release(RIGHT_MLX_SCL_PIN);
    while (!digitalRead(RIGHT_MLX_SCL_PIN)) {
      if (expired()) return false;
    }
    hold();
    return !expired();
  }
  I2cResult start() const {
    release(RIGHT_MLX_SDA_PIN);
    hold();
    if (!raiseClock()) return I2cResult::Timeout;
    if (!digitalRead(RIGHT_MLX_SDA_PIN)) return I2cResult::Busy;
    low(RIGHT_MLX_SDA_PIN);
    hold();
    low(RIGHT_MLX_SCL_PIN);
    return I2cResult::Ok;
  }
  I2cResult stop() const {
    low(RIGHT_MLX_SCL_PIN);
    low(RIGHT_MLX_SDA_PIN);
    hold();
    if (!raiseClock()) return I2cResult::Timeout;
    release(RIGHT_MLX_SDA_PIN);
    hold();
    return digitalRead(RIGHT_MLX_SDA_PIN) ? I2cResult::Ok : I2cResult::Busy;
  }
  I2cResult finish(I2cResult result) {
    if (result != I2cResult::Timeout && result != I2cResult::Busy) {
      const I2cResult stopResult = stop();
      if (stopResult != I2cResult::Ok) result = stopResult;
    }
    begin();
    return result;
  }
  bool clockData(bool releaseSda, bool &sample) const {
    if (releaseSda) release(RIGHT_MLX_SDA_PIN);
    else low(RIGHT_MLX_SDA_PIN);
    hold();
    if (!raiseClock()) return false;
    sample = digitalRead(RIGHT_MLX_SDA_PIN);
    low(RIGHT_MLX_SCL_PIN);
    return true;
  }
  I2cResult writeByte(uint8_t value, I2cResult nack) const {
    bool sample;
    for (uint8_t bit = 0x80; bit != 0; bit >>= 1)
      if (!clockData(value & bit, sample)) return I2cResult::Timeout;
    if (!clockData(true, sample)) return I2cResult::Timeout;
    return sample ? nack : I2cResult::Ok;
  }
  bool readByte(uint8_t &value, bool ack) const {
    value = 0;
    bool sample;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      if (!clockData(true, sample)) return false;
      value = (value << 1) | sample;
    }
    return clockData(!ack, sample);
  }
} software;

bool takeWireTimeout() {
  if (!Wire.getWireTimeoutFlag()) return false;
  Wire.clearWireTimeoutFlag();
  // AVR's automatic peripheral reset restores the core's default clock.
  Wire.setClock(I2C_CLOCK_HZ);
  if (wireTimeoutCount < UINT16_MAX) ++wireTimeoutCount;
  return true;
}

uint8_t scanSlot = SKIN_SENSOR_COUNT;
uint8_t scanAddress = 0x08;
}

void i2cBegin(I2cBus bus) {
  if (bus == I2cBus::Software) {
    software.begin();
    return;
  }
  Wire.begin();
  Wire.setClock(I2C_CLOCK_HZ);
  Wire.setWireTimeout(I2C_WIRE_TIMEOUT_US, true);
  Wire.clearWireTimeoutFlag();
}

void i2cRecover(I2cBus bus) {
  if (bus == I2cBus::Software) {
    if (softRecoveryCount < UINT16_MAX) ++softRecoveryCount;
    software.recover();
  } else {
    if (wireRecoveryCount < UINT16_MAX) ++wireRecoveryCount;
    Wire.end();
    i2cBegin(bus);
  }
}

I2cResult i2cTransfer(I2cBus bus, uint8_t address, const uint8_t *tx, uint8_t txLength,
                      uint8_t *rx, uint8_t rxLength) {
  if (bus == I2cBus::Software) return software.transfer(address, tx, txLength, rx, rxLength);

  Wire.beginTransmission(address);
  if (txLength) Wire.write(tx, txLength);
  const uint8_t status = Wire.endTransmission(rxLength == 0);
  if (takeWireTimeout() || status == 5) return I2cResult::Timeout;
  if (status == 2) return I2cResult::AddressNack;
  if (status == 3) return I2cResult::DataNack;
  if (status != 0) return I2cResult::Other;
  if (rxLength == 0) return I2cResult::Ok;

  const uint8_t received = Wire.requestFrom(address, rxLength);
  if (takeWireTimeout()) return I2cResult::Timeout;
  if (received != rxLength) return I2cResult::Receive;
  for (uint8_t i = 0; i < rxLength; ++i) rx[i] = Wire.read();
  return I2cResult::Ok;
}

const __FlashStringHelper *i2cResultText(I2cResult result) {
  switch (result) {
    case I2cResult::Ok: return F("NONE");
    case I2cResult::AddressNack: return F("ADDRESS NACK");
    case I2cResult::DataNack: return F("DATA NACK");
    case I2cResult::Receive: return F("SHORT READ");
    case I2cResult::Timeout: return F("TIMEOUT");
    case I2cResult::Busy: return F("SDA HELD LOW");
    default: return F("I2C ERROR");
  }
}

const __FlashStringHelper *i2cBusName(I2cBus bus) {
  return bus == I2cBus::Wire ? F("HW Wire") : F("Software I2C");
}

void i2cPrintDiagnostics() {
  Serial.print(F("Wire timeout_count=")); Serial.print(wireTimeoutCount);
  Serial.print(F(" recover_count=")); Serial.println(wireRecoveryCount);
  Serial.print(F("Software I2C recover_count=")); Serial.println(softRecoveryCount);
}

void i2cStartScan() {
  scanSlot = SKIN_LEFT;
  scanAddress = 0x08;
  Serial.println(F("Scanning both I2C buses"));
}

void i2cScanService() {
  if (scanSlot >= SKIN_SENSOR_COUNT) return;
  const I2cBus bus = SKIN_SENSORS[scanSlot].bus;
  const I2cResult result = i2cTransfer(bus, scanAddress, nullptr, 0);
  if (result == I2cResult::Ok) {
    Serial.print(i2cBusName(bus)); Serial.print(F(" ACK at 0x")); Serial.println(scanAddress, HEX);
  } else if (result != I2cResult::AddressNack) {
    Serial.print(i2cBusName(bus)); Serial.print(F(" scan stopped: ")); Serial.println(i2cResultText(result));
  }
  if (++scanAddress > 0x77 || (result != I2cResult::Ok && result != I2cResult::AddressNack)) {
    scanAddress = 0x08;
    if (++scanSlot == SKIN_SENSOR_COUNT) Serial.println(F("I2C scan complete"));
  }
}
