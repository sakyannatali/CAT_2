# Diagnostics

Use the 9600-baud serial monitor. Input is bounded to 95 characters; an unknown
or invalid command prints the compact help text.

| Command | Result |
|---|---|
| `status` | Central actuator state, pending edits, timer, temperature/ToF health, and model status |
| `flow model` | Applied model estimate: Q1, Q2, total, target, derived fan command, actual fan command, relay and raw PWM |
| `flow model <power> <gate>` | Diagnostic-only model calculation; power is 0…100 and gate is -100…100; no actuator changes |
| `control manual`, `control auto` | Select MANUAL or model AUTO |
| `control setpoint NONE` (or `0`) | Commit no flow demand, hence AUTO model PWM 0% without operating the relay |
| `control setpoint 30` … `500` | Commit a valid five-L/min target step |
| `control status` | Same detailed model-control status as `flow model` |
| `timer start\|pause\|reset\|status` | Arduino timer |
| `temp status` | DS18B20 on A10 and both MLX90614 readings, pin assignments, errors and recovery state |
| `i2c scan` | Scan Wire and software I²C, one address per loop iteration |
| `tof on\|off\|scan\|status\|read` | Direct-bus VL6180X diagnostics and ranging |
| `debug off\|sensors\|all` | Disable reports, sensor/ToF report, or sensor/ToF plus model report every second |

`flow`, `flow raw`, `flow density`, `flow reset`, PI tuning commands, pulse
counters and Hz output have been intentionally removed because the hardware
meters are disconnected. The `flow model` diagnostic is an estimate, not a
replacement for a sensor.

Each edit record reports applied value, pending value, editing state, age and
remaining time. The five-second timeout is measured from the latest `+`/`-`
event. An expired edit is discarded; Apply while not editing is a no-op.

`Fan command: <percent>% -> PWM <0..255>` appears only when the actual raw PWM
value changes. It is the trace of the sole hardware PWM path. With vent relay
OFF, applied fan power and calculated flow are zero even if a manual or model
command has been saved.

Temperature and ToF fault information remains independent from model AUTO.
A stale temperature is displayed and logged, but does not alter model PWM.

The left MLX90614 uses Wire on SDA D20/SCL D21, and the right MLX90614 uses
software I²C on SDA D22/SCL D23. Both use `0x5A`. One missing sensor leaves
the other sensor, DS18B20 and Nextion active. A faulty bus ends its scan early
and the scan continues on the other bus.

Both MLX90614 reads use SMBus Read Word for object temperature (register
`0x07`) with repeated START and PEC validation. Wire has a 50 ms AVR timeout
with peripheral reset on timeout. The software bus has a 5 ms transaction
deadline and releases both GPIO lines on exit. Each failed MLX retries on its
own schedule, at most once per second, after reinitializing its bus. Software
bus recovery attempts up to nine SCL pulses if SDA is held low.

`temp status` reports last good temperature and its age, validity, stale
state, consecutive failures and last error. It also shows the bus recovery
counters and the Wire timeout count. A stale field on Nextion shows a dash.
