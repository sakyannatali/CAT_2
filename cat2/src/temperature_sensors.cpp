#include <OneWire.h>
#include <DallasTemperature.h>
#include "config.h"
#include "app_state.h"
#include "i2c_buses.h"
#include "mlx_logic.h"
#include "temperature_sensors.h"

static OneWire oneWire(DS18B20_PIN);
static DallasTemperature ds(&oneWire);
static bool dsPresent=false, conversionPending=false;
static uint32_t conversionStarted=0, lastDsRecovery=0;
static const __FlashStringHelper *dsLastError;
static MlxPollState mlxPoll[SKIN_SENSOR_COUNT];
static const __FlashStringHelper *mlxLastError[SKIN_SENSOR_COUNT];
static uint8_t nextMlx = SKIN_LEFT;

static const __FlashStringHelper *mlxName(uint8_t slot) {
  return slot == SKIN_LEFT ? F("LEFT MLX90614") : F("RIGHT MLX90614");
}

static void serviceMlx(uint8_t slot, MlxPollAction action) {
  const SkinSensorConfig &sensor = SKIN_SENSORS[slot];
  if (action == MlxPollAction::Begin) i2cBegin(sensor.bus);
  else if (action == MlxPollAction::Recover) i2cRecover(sensor.bus);

  uint8_t bytes[3];
  float value = NAN;
  const I2cResult transfer = i2cTransfer(sensor.bus, sensor.address, &MLX_OBJECT_TEMPERATURE_REGISTER,
                                        1, bytes, sizeof(bytes));
  MlxSampleError sampleError = MlxSampleError::None;
  if (transfer == I2cResult::Ok) sampleError = mlxDecodeObjectTemperature(sensor.address, bytes, value);
  const bool ok = transfer == I2cResult::Ok && sampleError == MlxSampleError::None;
  mlxLastError[slot] = sampleError == MlxSampleError::Pec ? F("PEC") :
                       sampleError == MlxSampleError::Range ? F("RANGE") : i2cResultText(transfer);

  mlxRecordSample(mlxPoll[slot], app.skinTemperature[slot], ok, value, millis());
  if (action == MlxPollAction::Begin || (action == MlxPollAction::Recover && ok)) {
    Serial.print(mlxName(slot)); Serial.print(F(": "));
    Serial.println(ok ? F("OK") : mlxLastError[slot]);
  }
}
static bool configureDs(){
  ds.begin();
  if(ds.getDeviceCount()==0)return false;
  ds.setWaitForConversion(false);
  ds.setResolution(DS18B20_RESOLUTION);
  return true;
}
static void requestDsConversion(uint32_t now){
  if(!dsPresent)return;
  ds.requestTemperatures();
  conversionPending=true;
  conversionStarted=now;
}
static void recordTemperatureSuccess(TemperatureFaultState &state,float value,uint32_t now,const __FlashStringHelper *name){
  const bool wasStale=state.stale;
  temperatureStateRecordSuccess(state,value,now);
  if(wasStale){Serial.print(name);Serial.println(F(" temperature recovered"));}
}

void temperatureSensorsBegin(){
  serviceMlx(SKIN_LEFT, MlxPollAction::Begin);
  serviceMlx(SKIN_RIGHT, MlxPollAction::Begin);
  const uint32_t now=millis();
  dsPresent=configureDs();
  Serial.print(F("DS18B20 A10: "));Serial.println(dsPresent?F("found"):F("not found"));
  if(dsPresent){dsLastError=F("NONE");requestDsConversion(now);}
  else {dsLastError=F("NOT FOUND");temperatureStateRecordFailure(app.outletTemperature,now,TEMP_FAIL_COUNT_LIMIT,TEMP_STALE_TIMEOUT_MS);lastDsRecovery=now;}
}
static void serviceDs(uint32_t now){
  temperatureStateRefresh(app.outletTemperature,now,TEMP_STALE_TIMEOUT_MS);
  if(dsPresent&&conversionPending&&intervalElapsed(now,conversionStarted,DS18B20_CONVERSION_MS)){
    const float value=ds.getTempCByIndex(0);
    if(value>-100.0f&&value<150.0f&&value!=DEVICE_DISCONNECTED_C){
      recordTemperatureSuccess(app.outletTemperature,value,now,F("DS18B20"));
      dsLastError=F("NONE");
      requestDsConversion(now);
    }else{
      dsLastError=F("DS READ");
      temperatureStateRecordFailure(app.outletTemperature,now,TEMP_FAIL_COUNT_LIMIT,TEMP_STALE_TIMEOUT_MS);
      if(app.outletTemperature.stale){dsPresent=false;conversionPending=false;lastDsRecovery=now;}
      else requestDsConversion(now);
    }
  }
  if(!dsPresent&&intervalElapsed(now,lastDsRecovery,TEMP_REINIT_INTERVAL_MS)){
    lastDsRecovery=now;
    dsPresent=configureDs();
    if(dsPresent){dsLastError=F("NONE");requestDsConversion(now);}
    else {dsLastError=F("NOT FOUND");temperatureStateRecordFailure(app.outletTemperature,now,TEMP_FAIL_COUNT_LIMIT,TEMP_STALE_TIMEOUT_MS);}
  }
}
void temperatureSensorsService(uint32_t now){
  serviceDs(now);
  for (auto &temperature : app.skinTemperature)
    temperatureStateRefresh(temperature, now, TEMP_STALE_TIMEOUT_MS);
  for (uint8_t i = 0; i < SKIN_SENSOR_COUNT; ++i) {
    const uint8_t slot = (nextMlx + i) % SKIN_SENSOR_COUNT;
    const MlxPollAction action = mlxPollAction(mlxPoll[slot], now);
    if (action == MlxPollAction::Wait) continue;
    serviceMlx(slot, action);
    nextMlx = (slot + 1) % SKIN_SENSOR_COUNT;
    break;
  }
}
static void printTemperatureState(const TemperatureFaultState &state,const __FlashStringHelper *error,uint32_t now){
  Serial.print(F(" value_C="));
  if(state.hasLastGood)Serial.print(state.lastGoodValue,2);else Serial.print(F("ERR"));
  Serial.print(F(" valid="));Serial.print(temperatureStateUsable(state,now,TEMP_STALE_TIMEOUT_MS)?F("yes"):F("no"));
  Serial.print(F(" stale="));Serial.print(state.stale?F("yes"):F("no"));
  Serial.print(F(" fail_count="));Serial.print(state.failCount);
  Serial.print(F(" age_ms="));
  if(state.hasLastGood)Serial.print(temperatureStateAgeMs(state,now));else Serial.print(F("never"));
  Serial.print(F(" last_error="));Serial.println(error);
}
void temperatureSensorsPrintStatus(){
  const uint32_t now=millis();
  Serial.print(F("DS18B20 pin=A10"));
  printTemperatureState(app.outletTemperature,dsLastError,now);
  for (uint8_t slot = 0; slot < SKIN_SENSOR_COUNT; ++slot) {
    const SkinSensorConfig &sensor = SKIN_SENSORS[slot];
    Serial.print(mlxName(slot));
    Serial.print(F(" bus=")); Serial.print(i2cBusName(sensor.bus));
    Serial.print(F(" address=0x")); Serial.print(sensor.address, HEX);
    Serial.print(F(" SDA=")); Serial.print(sensor.sda);
    Serial.print(F(" SCL=")); Serial.print(sensor.scl);
    Serial.print(F(" recovering=")); Serial.print(mlxPoll[slot].recovering ? F("yes") : F("no"));
    printTemperatureState(app.skinTemperature[slot], mlxLastError[slot], now);
  }
  i2cPrintDiagnostics();
}
