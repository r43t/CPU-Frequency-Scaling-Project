#include <Wire.h>
#include "DFRobot_INA219.h"

// DFRobot Gravity SEN0291, address selected on the board (0x45).
DFRobot_INA219_IIC ina219(&Wire, INA219_I2C_ADDRESS4);

// Match Day 5's neutral linear-calibration ratio.
// This is not a substitute for calibration with an external reference.
float ina219Reading_mA = 1000.0;
float extMeterReading_mA = 1000.0;

const uint8_t MARKER_PIN = 2;
const uint8_t WINDOW_MARKER_PIN = 3;
const uint32_t SAMPLE_INTERVAL_US = 5000;

uint32_t lastSampleStart = 0;
bool firstSample = true;


uint16_t readINA219Register(uint8_t reg) {
  Wire.beginTransmission(0x45);
  Wire.write(reg);

  if (Wire.endTransmission(false) != 0) {
    Serial.println("# ERROR: INA219 register address failed");
    return 0xFFFF;
  }

  if (Wire.requestFrom((uint8_t)0x45, (uint8_t)2) != 2) {
    Serial.println("# ERROR: INA219 register read failed");
    return 0xFFFF;
  }

  uint16_t value = (uint16_t)Wire.read() << 8;
  value |= Wire.read();

  return value;
}

void setup() {
  // External 10 kOhm resistor from D2 to GND; 3.3 V ESP32 HIGH signal.
  pinMode(MARKER_PIN, INPUT);
  pinMode(WINDOW_MARKER_PIN, INPUT);
  Serial.begin(230400);
  Wire.begin();

  if (!ina219.begin()) {
    Serial.println("# ERROR: INA219 not detected");
    while (true) { delay(1000); }
  }

  ina219.linearCalibrate(ina219Reading_mA, extMeterReading_mA);

  // Day 8: Verify INA219 settings after initialization.
  uint16_t config = readINA219Register(0x00);
  uint16_t calibration = readINA219Register(0x05);

  Serial.print("# INA219_CONFIG=0x");
  Serial.println(config, HEX);

  Serial.print("# INA219_CAL=0x");
  Serial.println(calibration, HEX);

  if (config != 0x3DDF || calibration != 0x1000) {
    Serial.println("# ERROR: INA219 configuration mismatch!");
    while (true) {
      delay(1000);
    }
  }

  Serial.println("# INA219 configuration verified.");

  // Keep the exact original eight-column CSV format, so the existing
  // capture_ina219.py script and power plotting code still work.
  Serial.println(
    "timestamp_us,dt_us,voltage_V,current_mA,"
    "power_mW,marker_before,marker_after,"
    "boundary_overlap,window_before,window_after,"
    "window_overlap"
  );
}

void loop() {
  uint32_t now = micros();
  if (!firstSample &&
      (uint32_t)(now - lastSampleStart) < SAMPLE_INTERVAL_US) {
    return;
  }

  uint32_t dt = firstSample ? 0 :
      (uint32_t)(now - lastSampleStart);
  firstSample = false;
  lastSampleStart = now;

  uint8_t markerBefore = digitalRead(MARKER_PIN);
  uint8_t windowBefore = digitalRead(WINDOW_MARKER_PIN);

  float voltage = ina219.getBusVoltage_V();
  float current = ina219.getCurrent_mA();
  // Same power calculation as Day 5: V * mA = mW.
  float power = voltage * current;

  uint8_t markerAfter = digitalRead(MARKER_PIN);
  uint8_t windowAfter = digitalRead(WINDOW_MARKER_PIN);
  uint8_t overlap = (markerBefore != markerAfter);
  uint8_t windowOverlap = (windowBefore != windowAfter);

  Serial.print(now);
  Serial.print(',');
  Serial.print(dt);
  Serial.print(',');
  Serial.print(voltage, 3);
  Serial.print(',');
  Serial.print(current, 3);
  Serial.print(',');
  Serial.print(power, 3);
  Serial.print(',');
  Serial.print(markerBefore);
  Serial.print(',');
  Serial.print(markerAfter);
  Serial.print(',');
  Serial.print(overlap);
  Serial.print(',');
  Serial.print(windowBefore);
  Serial.print(',');
  Serial.print(windowAfter);
  Serial.print(',');
  Serial.println(windowOverlap);
}
