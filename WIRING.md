# Arduino Motorized Desk — Wiring Guide

## Important safety information

This is an experimental DIY project, not a certified motorized desk controller. Disconnect power before wiring. Use a properly rated emergency stop, fuses, insulated connections, and appropriate wire sizes. The ACS712 software current limit is not a safety-rated anti-crush system.

## Components

- Arduino Uno
- IBT-2 / BTS7960 H-bridge motor driver
- 12V windshield wiper motor
- ACS712 30A current sensor
- SSD1306 128x64 I2C OLED display
- Analog joystick with pushbutton
- Two NC microswitches (upper and lower limits)
- 12V cooling fan and MOSFET switching module
- Optional LED strip and switching module
- 12V power supply and emergency cutoff

## Arduino pin assignments

| Arduino | Component | Function |
|---|---|---|
| A0 | Joystick VRx/VRy | Position input |
| A1 | ACS712 OUT | Current measurement |
| D2 | Bottom limit NC | Lower travel limit |
| D3 | Top limit NC | Upper travel limit |
| D4 | Joystick SW | Pushbutton |
| D5 | IBT-2 RPWM | Motor DOWN |
| D6 | IBT-2 LPWM | Motor UP |
| D7 | IBT-2 R_EN | Right enable |
| D8 | IBT-2 L_EN | Left enable |
| D9 | Fan MOSFET trigger | Automatic fan |
| D10 | LED switching input | Optional lighting |
| A4 | OLED SDA | I2C data |
| A5 | OLED SCL | I2C clock |

## 1. Joystick

- Joystick VCC -> Arduino 5V
- Joystick GND -> Arduino GND
- Joystick analog output -> Arduino A0
- Joystick SW -> Arduino D4

The firmware expects approximately 0 for UP, 514 at center, and 1023 for DOWN. Check the actual analog axis and orientation.

## 2. IBT-2 motor driver

- RPWM -> Arduino D5
- LPWM -> Arduino D6
- R_EN -> Arduino D7
- L_EN -> Arduino D8
- VCC (logic) -> Arduino 5V
- GND (logic) -> Arduino GND
- B+ / B- -> 12V motor power supply through appropriate protection
- M+ / M- -> Wiper motor terminals

Motor direction depends on the physical motor connections. The firmware maps LPWM to UP and RPWM to DOWN. Verify direction at low load before connecting the desk mechanism.

## 3. ACS712 current sensor

- VCC -> Arduino 5V
- GND -> Arduino GND
- OUT -> Arduino A1

Install the sensor's high-current terminals in series with the motor supply path being measured, using the manufacturer's terminal markings. Do not connect motor current through the Arduino.

The firmware assumes the ACS712 30A version (nominal sensitivity 66 mV/A) and calibrates zero current during startup. The sensor must be unloaded during calibration.

## 4. OLED display (SSD1306 I2C)

- VCC -> Compatible supply voltage according to the OLED module specification
- GND -> Arduino GND
- SDA -> Arduino A4
- SCL -> Arduino A5

Firmware uses I2C address 0x3C and rotates the display 180 degrees.

## 5. Upper and lower limit switches

Use the NC (normally closed) and C (common) contacts.

Bottom limit:
- C -> Arduino GND
- NC -> Arduino D2
- NO -> Not connected

Top limit:
- C -> Arduino GND
- NC -> Arduino D3
- NO -> Not connected

With INPUT_PULLUP:
- LOW = Normal / switch closed
- HIGH = Limit activated or disconnected wire

Position each switch to activate before the desk reaches its mechanical end of travel. Verify that UP is inhibited by the upper limit and DOWN by the lower limit.

## 6. Cooling fan MOSFET

- Arduino D9 -> MOSFET control input (if compatible with 5V logic)
- Arduino GND -> MOSFET control reference
- 12V supply -> MOSFET power input
- 12V fan -> MOSFET switched output

IMPORTANT: The exact control and screw-terminal pinout depends on the MOSFET board. Confirm the manufacturer's markings and switching topology before wiring. Do not assume the control VCC terminal accepts 12V or 5V without checking.

The firmware assumes an active-HIGH control input.

Fan behavior:
- Motor operating: fan ON
- Motor stopped: fan remains ON for 60 seconds
- After cooldown: fan OFF

## 7. Optional LED lighting

- Arduino D10 -> Compatible LED switching module control input
- LED strip -> Correctly rated DC supply through switching module

Confirm switching polarity and load ratings before connecting.

## 8. Emergency stop and power distribution

Use a properly rated physical emergency cutoff that removes motor drive power independently of the Arduino program. Fit suitable supply and branch protection. Keep all grounds at a defined common reference where required by the modules. Never power the motor from an Arduino pin or its 5V output.

## 9. Initial commissioning

1. Disconnect the motor from the desk mechanism.
2. Check all power polarities and wiring continuity.
3. Power the Arduino and verify joystick center readings.
4. Verify the OLED and both limit-switch states.
5. Test motor UP and DOWN at low load.
6. Confirm that each limit blocks movement toward that limit.
7. Test the physical emergency cutoff.
8. Test the fan switching and cooldown.
9. Verify ACS712 readings with an external meter.
10. Reconnect the mechanism only after the control and protective functions have been verified.

## Firmware

[DeskController.ino](firmware/DeskController/DeskController.ino)

## Disclaimer

Use at your own risk. This documentation describes a hobby prototype and does not establish compliance with electrical or machinery safety standards.
