# Wiring

All pins below are defined in `cat2/include/config.h`; do not alter wiring based only on an old README.

| Function | Mega pin / connection |
|---|---|
| Compressor relay | D43, active LOW |
| Vent relay | D42, active LOW |
| Fan PWM | D9; polarity is controlled only by `FAN_PWM_INVERTED` |
| Gate servo | D45; signed −100/−50/0/+50/+100% map to the five `GATE_ANGLE_AT_*` settings in `config.h` |
| DS18B20 outlet temperature | OneWire data on A10 (Arduino digital 64) |
| D2 / D3 | Former pulse-flow inputs; physically disconnected and intentionally unassigned |
| Left MLX90614 (`fTSkin1`) | Hardware Wire at 50 kHz, SDA D20, SCL D21, address `0x5A` |
| Right MLX90614 (`fTSkin2`) | Software I²C, SDA D22, SCL D23, address `0x5A` |
| PCA9547 | Removed |
| Nextion default | Serial2: TX2 D16 → Nextion RX, RX2 D17 ← Nextion TX, 9600 |

The former NPN flow meters are not part of this firmware revision: there are no
interrupts, counters or conversion formulas for D2/D3. Do not repurpose those
pins until the physical harness and a future firmware change have both been
reviewed. If the disconnected sensor wiring is ever restored, its signal must
use a common ground and an **external 4.7–10 kΩ pull-up to Arduino 5 V**.
Never pull an Arduino input to 12 V or 24 V; keep the sensor arrow aligned with
flow direction.

If Serial1 is intentionally selected in `config.h`, use TX1 D18 → Nextion RX and RX1 D19 ← Nextion TX. Do not change Nextion baud rate unless the HMI is changed and recompiled too.

Keep the two SDA/SCL pairs separate and connect sensor grounds to Mega ground.
Each bus needs pull-ups on SDA and SCL to a voltage supported by every device
on that bus. Check the breakout board for existing pull-ups and voltage
translation before connecting it. The software bus uses open-drain GPIO and
relies on external pull-ups (including any fitted to the breakout).

The optional VL6180X driver checks address `0x29` on each bus when enabled.
If the rangefinders were on the removed hub, the supported direct wiring is one
VL6180X per bus. Wire maps to `fLSkin1`, software I²C maps to `fLSkin2`.
Ranging remains disabled by default.

## Gate-servo calibration

`config.h` contains five independently adjustable servo-angle points:
`GATE_ANGLE_AT_NEG_100`, `GATE_ANGLE_AT_NEG_50`, `GATE_ANGLE_AT_ZERO`,
`GATE_ANGLE_AT_POS_50`, and `GATE_ANGLE_AT_POS_100`. Firmware linearly
interpolates between neighbouring points. The defaults preserve the previous
23…70° mapping. To make the signed `+100%` closed position close farther,
increase only `GATE_ANGLE_AT_POS_100` in small verified increments; keep every
angle within 0…180° and check that the mechanism does not bind.
