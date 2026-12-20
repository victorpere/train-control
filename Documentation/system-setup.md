# Train Control System: Current Setup

N-gauge model railway controller built on an Arduino Mega 2560. It drives the track voltage and two turnouts, reads four Hall-effect sensors, and talks to an upstream controller over serial. Firmware: [train_control_sketch_001.ino](../train_control_sketch_001.ino).

## 1. Hardware

| Item | Qty | Role |
|---|---|---|
| Arduino Mega 2560 | 1 | Controller |
| DRV8876 single H-bridge carrier (e.g. Pololu 4036) | 1 | Track voltage (PWM, bidirectional, IN/IN mode) |
| L298N dual H-bridge module #2 | 1 | Turnout solenoids (brief polarity pulses) |
| LM2596 adjustable buck converter | 1 | Steps the track-driver supply down (about 5–7 V, see section 5) |
| A3144 Hall-effect sensor | 4 | Train detection (magnet on train) |
| Kato Unitrack and Kato solenoid turnouts | – | Layout |
| ~12 V DC supply | 1 | Powers the LM2596 and L298N #2 |

## 2. Block diagram

```mermaid
flowchart LR
    PSU["12 V supply"] --> FUSE["Fuse / polyfuse (recommended)"]
    FUSE --> V12["+12 V terminal block"]
    PSU --> GNDB["GND terminal block (star point)"]

    subgraph TRACKSUPPLY["Track-driver supply"]
        BUCK["LM2596<br/>output ~5-7 V"]
    end

    subgraph CTRL["Controller"]
        MEGA["Arduino Mega 2560"]
    end

    subgraph TRACKDRV["Track drive"]
        L1["DRV8876<br/>IN/IN mode (PMODE, SLEEP high)"]
    end

    subgraph TURNDRV["Turnout drive"]
        L2["L298N #2<br/>IN1-IN4, ENA/ENB jumpered"]
    end

    subgraph SENS["Sensors (A3144 Hall)"]
        S0["S0"]
        S1["S1"]
        S2["S2"]
        S3["S3"]
    end

    V12 --> BUCK
    BUCK -->|"~5-7 V to VIN"| L1
    V12 --> L2
    GNDB --> L1
    GNDB --> L2
    GNDB --> BUCK
    GNDB --> MEGA
    GNDB --> SENS

    MEGA -- "pin 5 (EN/IN1), pin 6 (PH/IN2), 5 V (PMODE, SLEEP)" --> L1
    MEGA -- "pins 22, 23, 24, 25" --> L2

    L1 -- "OUT1 / OUT2" --> TRK["Track feeder"]
    L2 -- "OUT1 / OUT2" --> T0["Turnout 0"]
    L2 -- "OUT3 / OUT4" --> T1["Turnout 1"]

    MEGA -- "5 V" --> SENS
    S0 -- "pin 2" --> MEGA
    S1 -- "pin 3" --> MEGA
    S2 -- "pin 4" --> MEGA
    S3 -- "pin 7" --> MEGA

    MEGA <-- "USB serial (pins 0/1)" --> PC["Host PC"]
```

## 3. Pin map

| Arduino pin | Function | Connected to | Label |
|---|---|---|---|
| 0 / 1 | USB serial (9600 baud) | Host PC | – |
| 2 | Sensor 0 (`INPUT_PULLUP`, active low) | A3144 #0 signal | `S0` |
| 3 | Sensor 1 | A3144 #1 signal | `S1` |
| 4 | Sensor 2 | A3144 #2 signal | `S2` |
| 7 | Sensor 3 | A3144 #3 signal | `S3` |
| 5 | Track forward PWM | DRV8876 EN/IN1 | `TRK-IN1` |
| 6 | Track reverse PWM | DRV8876 PH/IN2 | `TRK-IN2` |
| 22 | Turnout 0, side A | L298N #2 IN1 | `T0-A` |
| 23 | Turnout 0, side B | L298N #2 IN2 | `T0-B` |
| 24 | Turnout 1, side A | L298N #2 IN3 | `T1-A` |
| 25 | Turnout 1, side B | L298N #2 IN4 | `T1-B` |
| 5 V | Sensor supply | A3144 VCC (all four) | – |
| 5 V | Driver mode and wake | DRV8876 PMODE and SLEEP | – |
| GND | Common ground | GND terminal block | – |

Sensor ID is the index in `PIN_SENSOR` (`{2, 3, 4, 7}`). Turnout ID is the index in `TURNOUT_PIN_A/B`.

## 4. Wiring table

| From | To | Notes |
|---|---|---|
| 12 V supply + | +12 V terminal block | Add a fuse (recommended) |
| +12 V terminal block | LM2596 IN+ | |
| GND terminal block | LM2596 IN− / OUT− | Common ground |
| LM2596 OUT+ | DRV8876 VIN | Reverse-protected input; adjust LM2596 output (see section 5) |
| +12 V terminal block | L298N #2 +12 V | |
| 12 V supply − | GND terminal block | Star point |
| GND terminal block | DRV8876 GND | |
| GND terminal block | L298N #2 GND | |
| GND terminal block | Arduino GND | |
| GND terminal block | A3144 GND (all four) | |
| Arduino 5 V | A3144 VCC (all four) | |
| Arduino pin 5 | DRV8876 EN/IN1 | |
| Arduino pin 6 | DRV8876 PH/IN2 | |
| Arduino 5 V | DRV8876 PMODE | High selects IN/IN mode; latched when SLEEP goes high, so it must be high first |
| Arduino 5 V | DRV8876 SLEEP | Driver is asleep (outputs coast) unless high |
| DRV8876 OUT1 / OUT2 | Track feeder | Rails A and B |
| Arduino pin 22 / 23 | L298N #2 IN1 / IN2 | |
| Arduino pin 24 / 25 | L298N #2 IN3 / IN4 | |
| L298N #2 OUT1 / OUT2 | Turnout 0 | |
| L298N #2 OUT3 / OUT4 | Turnout 1 | |
| A3144 #0 / #1 / #2 / #3 signal | Arduino pins 2 / 3 / 4 / 7 | Open-collector, internal pull-up used |

Module settings:
- Keep the ENA and ENB jumpers fitted on the L298N module. No enable pin is driven by the Arduino.
- Leave the L298N 5 V terminal unconnected.
- DRV8876: PMODE must be high (not floating) when SLEEP goes high, otherwise the driver enters independent half-bridge mode. The default current limit is about 2 A; adjust VREF for a lower limit.

## 5. Firmware behaviour

### Track voltage
- The target voltage is set over serial as a signed 8-bit value, capped at ±`MAX_VOLTAGE` (127).
- The actual voltage (in the same command units) ramps toward the target by 1 step every 100 ms (`VOLTAGE_CHANGE_RATE`, `VOLTAGE_UPDATE_INTERVAL`). The serial protocol always carries command units, not PWM values.
- The LM2596 supplies the DRV8876 with a track supply of about 5–5.5 V. The DRV8876 drops only a few tenths of a volt (the replaced L298N dropped roughly 1.5–2 V), so the supply is set lower than before to keep a similar track voltage range. Its minimum supply is 4.5 V.
- The DRV8876 runs in IN/IN (PWM) mode, drive/coast: the same two-pin scheme as the L298N, so the sketch needs no change.
- `commandToPwm()` maps a command magnitude to PWM: 0 gives 0, 1 jumps straight to `MIN_PWM` (170, about 67% duty), and the maximum command magnitude (`MAX_VOLTAGE`, 127) maps to `MAX_PWM` (255, 100% duty), linearly in between. The sketch therefore skips ramping through 0–about 67% duty; the ramp is in command units, not PWM values.
- Positive values: `analogWrite(5, pwm)` with pin 6 at 0. Negative values: pin 5 at 0 and `analogWrite(6, pwm)` using the magnitude.
- `MIN_PWM` is the duty at which the locomotive just starts moving. It depends on the track supply voltage, so retune it whenever the LM2596 output setting or the driver changes (the initial value 170 was found with the L298N).
- Each change of the actual voltage is reported over serial as an actual-voltage message.

### PWM frequency
- The sketch sets the Timer 3 and Timer 4 prescaler bits to `0b001` (divide by 1), giving about 31 kHz on the Mega.
- This frequency is above the typical audible range. Monitor locomotive temperature and avoid prolonged stalls.

### Turnouts
- A serial set message with value 0 or 1 starts a pulse in that direction.
- The pulse lasts 50 ms (`TURNOUT_PULSE_TIME`), then both inputs return to LOW.

### Sensors
- Each pin is read with `INPUT_PULLUP`. A LOW level means a magnet is detected.
- Changes are debounced for 50 ms (`SENSOR_DEBOUNCE_TIME`) and sent over serial as set messages.

### Serial protocol (9600 baud, 3 bytes per message)

| Byte | Contents |
|---|---|
| 0 | Message type (1 bit), device type (3 bits), device ID (4 bits) |
| 1 | Value (signed for voltage) |
| 2 | CRC8 (polynomial 0x07) over bytes 0 and 1 |

| Message type | Meaning |
|---|---|
| 0 | Query |
| 1 | Set |

| Device type | Meaning |
|---|---|
| 000 | Actual voltage (read-only) |
| 001 | Target voltage (write/read) |
| 010 | Block (reserved) |
| 011 | Sensor |
| 100 | Point direction (turnout), ID 0–1, value 0 or 1 |

Messages with a bad CRC are ignored. The track uses device ID 0.

## 6. Known issues and recommendations

- **Pull-downs:** Mega pins float during reset, so the driver inputs (DRV8876 and L298N) can briefly be driven randomly. Add 10 kΩ pull-downs from each IN line (pins 5, 6, 22–25) to GND.
- **Fuse:** Add a fuse or polyfuse on the 12 V input.
- **Sensor wiring:** For long sensor wires, add an external 10 kΩ pull-up to 5 V and a 100 nF capacitor from signal to GND near the Arduino.
- **PWM frequency:** Check the track waveform and driver and motor temperatures under load.
- **Common ground:** Keep all grounds joined at a single star point.

### Locomotive fault (Kato 10-1491S)
- The locomotive's motor stopped working while the lights stayed on. It also stayed dead on a Kato DC controller, so the fault is inside the locomotive.
- A contribution from PWM drive (brush arcing, low-speed stalling) cannot be ruled out, but the electrical levels are within the motor's rating, and a Kato 10-1898 runs normally on the same setup.
- Recommended checks: motor contacts and wiring, motor resistance across rotor positions, commutator and brushes. Contact the seller or Kato about warranty.

### Possible upgrade: smooth DC track supply
- A DAC (MCP4725) feeding an op-amp and a power transistor would replace the PWM track drive, with a DPDT relay for polarity. This is not built yet.
- Reserved pins for it: 20/21 (I2C) and 8 (relay).
