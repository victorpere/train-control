/*
N-guage model railway control system using Arduino.
2-way communication with upstream control via serial.

Protocol (3 bytes):
  Byte 0: [type:1 | device_type:3 | device_id:4]
  Byte 1: [value:8] (signed for voltage: -127 to +127; target voltage -128 = emergency stop)
  Byte 2: [CRC8]

Device types:
  000 - Actual voltage (read-only)
  001 - Target voltage (write and read)
  010 - Block (future use)
  011 - Sensor
  100 - Point direction (turnout), ID 0-1, value 0 or 1

Request types:
  0 - Query (request device state)
  1 - Set (write value to device)
*/

// Device Types
const uint8_t DEVICE_TYPE_ACTUAL_VOLTAGE = 0b000;
const uint8_t DEVICE_TYPE_TARGET_VOLTAGE = 0b001;
const uint8_t DEVICE_TYPE_BLOCK = 0b010;
const uint8_t DEVICE_TYPE_SENSOR = 0b011;
const uint8_t DEVICE_TYPE_POINT_DIRECTION = 0b100;

// Device IDs
const uint8_t DEVICE_ID_TRACK = 0b0000;

// Message Types
const uint8_t MSG_TYPE_QUERY = 0;
const uint8_t MSG_TYPE_SET = 1;

// Pin numbers
const int NUM_SENSORS = 4;
const int PIN_SENSOR[NUM_SENSORS] = {2, 3, 4, 7};  // Sensor ID = index

// Turnout H-bridge inputs; reversing polarity switches the Kato solenoid
const int NUM_TURNOUTS = 2;
const int TURNOUT_PIN_A[NUM_TURNOUTS] = {22, 24};
const int TURNOUT_PIN_B[NUM_TURNOUTS] = {23, 25};
const unsigned long TURNOUT_PULSE_TIME = 50;  // Kato solenoids must only be pulsed briefly

// Track control constants
const int MAX_VOLTAGE = 127;  // Command range is -127..127; -128 is reserved for emergency stop
const int MIN_PWM = 170;      // lowest PWM at which the loco starts; tune with supply voltage
const int MAX_PWM = 255;      // 100% duty
const uint8_t EMERGENCY_STOP_VALUE = 0b10000000;  // -128 as target voltage
const int VOLTAGE_CHANGE_RATE = 1;
const unsigned long SENSOR_DEBOUNCE_TIME = 50;  // Debounce time for sensor in milliseconds
const unsigned long VOLTAGE_UPDATE_INTERVAL = 100;  // Update every 100ms

// Track control variables
int voltage = 0;
int targetVoltage = 0;
int sensorState[NUM_SENSORS] = {0};
unsigned long lastSensorOnTime[NUM_SENSORS] = {0};
unsigned long lastSensorOffTime[NUM_SENSORS] = {0};
unsigned long lastVoltageUpdateTime = 0;

// Turnout state (index = ID)
uint8_t turnoutDirection[NUM_TURNOUTS] = {0, 0};
unsigned long turnoutPulseStart[NUM_TURNOUTS] = {0, 0};
bool turnoutPulsing[NUM_TURNOUTS] = {false, false};

// Start a pulse in the requested direction; loop() ends it
void setTurnout(uint8_t index, uint8_t direction) {
  turnoutDirection[index] = direction;
  digitalWrite(TURNOUT_PIN_A[index], direction ? LOW : HIGH);
  digitalWrite(TURNOUT_PIN_B[index], direction ? HIGH : LOW);
  turnoutPulseStart[index] = millis();
  turnoutPulsing[index] = true;
}


// Map a command magnitude (0..MAX_VOLTAGE) to PWM: 0 -> 0, 1 -> MIN_PWM, MAX_VOLTAGE -> MAX_PWM
int commandToPwm(int magnitude) {
  if (magnitude <= 0) return 0;
  if (magnitude >= MAX_VOLTAGE) return MAX_PWM;
  return MIN_PWM + (long)(magnitude - 1) * (MAX_PWM - MIN_PWM) / (MAX_VOLTAGE - 1);
}

// Calculate CRC8 for two bytes (CRC8-ATM polynomial)
uint8_t calculateCRC8(uint8_t byte0, uint8_t byte1) {
  uint8_t crc = 0;
  
  crc ^= byte0;
  for (int i = 0; i < 8; i++) {
    crc = (crc << 1) ^ ((crc & 0x80) ? 0x07 : 0x00);
  }
  
  crc ^= byte1;
  for (int i = 0; i < 8; i++) {
    crc = (crc << 1) ^ ((crc & 0x80) ? 0x07 : 0x00);
  }
  
  return crc;
}

// Extract fields from header byte
uint8_t getMessageType(uint8_t header) {
  return (header >> 7) & 0x01;
}

uint8_t getDeviceType(uint8_t header) {
  return (header >> 4) & 0x07;
}

uint8_t getDeviceID(uint8_t header) {
  return header & 0x0F;
}

// Build header byte
uint8_t buildHeader(uint8_t msgType, uint8_t deviceType, uint8_t deviceID) {
  return (msgType << 7) | (deviceType << 4) | (deviceID & 0x0F);
}

// Send a message with header, value, and CRC
void sendMessage(uint8_t msgType, uint8_t deviceType, uint8_t deviceID, int msgValue) {
  uint8_t header = buildHeader(msgType, deviceType, deviceID);
  uint8_t value = (uint8_t)msgValue;
  uint8_t crc = calculateCRC8(header, value);
  
  uint8_t buf[3] = {header, value, crc};
  Serial.write(buf, 3);
}

void setup() {
  Serial.begin(9600);
  pinMode(5, OUTPUT);   // DRV8876 EN/IN1 (PWM, IN/IN mode)
  pinMode(6, OUTPUT);   // DRV8876 PH/IN2 (PWM, IN/IN mode)
  for (int i = 0; i < NUM_SENSORS; i++) {
    pinMode(PIN_SENSOR[i], INPUT_PULLUP);
  }
  for (int i = 0; i < NUM_TURNOUTS; i++) {
    pinMode(TURNOUT_PIN_A[i], OUTPUT);
    pinMode(TURNOUT_PIN_B[i], OUTPUT);
    digitalWrite(TURNOUT_PIN_A[i], LOW);
    digitalWrite(TURNOUT_PIN_B[i], LOW);
  }

  // Increase PWM frequency on Timer 3 and 4 (pins 5, 6)
  // Shift frequency from ~490 Hz to ~31 kHz
  TCCR3B = (TCCR3B & 0b11111000) | 0b001;
  TCCR4B = (TCCR4B & 0b11111000) | 0b001;
}

void loop() {
  // Detect sensors
  for (int i = 0; i < NUM_SENSORS; i++) {
    unsigned long t = millis();
    if (digitalRead(PIN_SENSOR[i]) == LOW) {
      if (sensorState[i] == 0 && (t - lastSensorOffTime[i] > SENSOR_DEBOUNCE_TIME)) {
        sensorState[i] = 1;
        lastSensorOnTime[i] = t;
        sendMessage(MSG_TYPE_SET, DEVICE_TYPE_SENSOR, i, 1);
      }
    } else {
      if (sensorState[i] == 1 && (t - lastSensorOnTime[i] > SENSOR_DEBOUNCE_TIME)) {
        sensorState[i] = 0;
        lastSensorOffTime[i] = t;
        sendMessage(MSG_TYPE_SET, DEVICE_TYPE_SENSOR, i, 0);
      }
    }
  }

  // Read incoming 3-byte messages; on CRC failure drop one byte so framing recovers after a lost byte
  static uint8_t msgBuf[3];
  static uint8_t msgLen = 0;
  while (Serial.available() > 0) {
    msgBuf[msgLen++] = Serial.read();
    if (msgLen < 3) continue;

    uint8_t header = msgBuf[0];
    uint8_t value = msgBuf[1];
    uint8_t crc = msgBuf[2];
    
    uint8_t calcCRC = calculateCRC8(header, value);
    
    // Verify CRC
    if (calcCRC == crc) {
      uint8_t msgType = getMessageType(header);
      uint8_t deviceType = getDeviceType(header);
      uint8_t deviceID = getDeviceID(header);
      
      if (deviceType == DEVICE_TYPE_POINT_DIRECTION) {
        if (deviceID < NUM_TURNOUTS) {
          if (msgType == MSG_TYPE_SET && value <= 1) {
            setTurnout(deviceID, value);
          } else if (msgType == MSG_TYPE_QUERY) {
            sendMessage(MSG_TYPE_SET, DEVICE_TYPE_POINT_DIRECTION, deviceID, turnoutDirection[deviceID]);
          }
        }
      } else if (deviceID == DEVICE_ID_TRACK) {
        if (msgType == MSG_TYPE_SET && deviceType == DEVICE_TYPE_TARGET_VOLTAGE) {
          if (value == EMERGENCY_STOP_VALUE) {
            // Emergency stop: cut power immediately, no ramp
            targetVoltage = 0;
            voltage = 0;
            analogWrite(5, 0);
            analogWrite(6, 0);
            sendMessage(MSG_TYPE_SET, DEVICE_TYPE_ACTUAL_VOLTAGE, DEVICE_ID_TRACK, voltage);
          } else {
            // Set target voltage
            targetVoltage = (int8_t)value;

            // Cap voltage
            if (targetVoltage > MAX_VOLTAGE) {
              targetVoltage = MAX_VOLTAGE;
            } else if (targetVoltage < -MAX_VOLTAGE) {
              targetVoltage = -MAX_VOLTAGE;
            }
          }
        } else if (msgType == MSG_TYPE_QUERY && deviceType == DEVICE_TYPE_TARGET_VOLTAGE) {
          // Query target voltage
          sendMessage(MSG_TYPE_SET, DEVICE_TYPE_TARGET_VOLTAGE, DEVICE_ID_TRACK, targetVoltage);  
        } else if (msgType == MSG_TYPE_QUERY && deviceType == DEVICE_TYPE_ACTUAL_VOLTAGE) {
          // Query actual voltage
          sendMessage(MSG_TYPE_SET, DEVICE_TYPE_ACTUAL_VOLTAGE, DEVICE_ID_TRACK, voltage);
        }
      }
      msgLen = 0;
    } else {
      msgBuf[0] = msgBuf[1];
      msgBuf[1] = msgBuf[2];
      msgLen = 2;
    }
  }

  // End turnout pulses
  for (int i = 0; i < NUM_TURNOUTS; i++) {
    if (turnoutPulsing[i] && millis() - turnoutPulseStart[i] >= TURNOUT_PULSE_TIME) {
      digitalWrite(TURNOUT_PIN_A[i], LOW);
      digitalWrite(TURNOUT_PIN_B[i], LOW);
      turnoutPulsing[i] = false;
    }
  }

  unsigned long now = millis();
  if (now - lastVoltageUpdateTime >= VOLTAGE_UPDATE_INTERVAL) {
    if (voltage != targetVoltage) {
      if (voltage < targetVoltage) {
        voltage += VOLTAGE_CHANGE_RATE;
        if (voltage > targetVoltage) {
          voltage = targetVoltage;
        }
      } else {
        voltage -= VOLTAGE_CHANGE_RATE;
        if (voltage < targetVoltage) {
          voltage = targetVoltage;
        }
      }

      if (voltage > 0) {
        // Forward
        analogWrite(5, commandToPwm(voltage));    // IN1 gets PWM
        analogWrite(6, 0);          // IN2 stays off
      } else if (voltage < 0) {
        // Backward
        analogWrite(5, 0);
        analogWrite(6, commandToPwm(-voltage));   // IN2 gets PWM (negate to positive)
      } else {
        // Stop
        analogWrite(5, 0);
        analogWrite(6, 0);
      }
      
      // Send status update
      sendMessage(MSG_TYPE_SET, DEVICE_TYPE_ACTUAL_VOLTAGE, DEVICE_ID_TRACK, voltage);
    }

    lastVoltageUpdateTime = now;
  }
}
