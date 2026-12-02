#pragma once

#include "config.h"

enum class I2cResult : uint8_t { Ok, AddressNack, DataNack, Receive, Timeout, Busy, Other };

void i2cBegin(I2cBus bus);
void i2cRecover(I2cBus bus);
I2cResult i2cTransfer(I2cBus bus, uint8_t address, const uint8_t *tx, uint8_t txLength,
                      uint8_t *rx = nullptr, uint8_t rxLength = 0);
const __FlashStringHelper *i2cResultText(I2cResult result);
const __FlashStringHelper *i2cBusName(I2cBus bus);
void i2cPrintDiagnostics();
void i2cStartScan();
void i2cScanService();
