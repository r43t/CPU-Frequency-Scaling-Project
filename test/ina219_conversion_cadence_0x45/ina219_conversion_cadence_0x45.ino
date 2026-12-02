#include <Wire.h>
#include "DFRobot_INA219.h"

// Temporary Seeeduino diagnostic. Keep the same module and setup as Day 6.
const uint8_t INA219_ADDRESS = 0x45;
const uint8_t REG_CONFIG = 0x00;
const uint8_t REG_BUS_VOLTAGE = 0x02;
const uint8_t REG_POWER = 0x03;
const uint8_t REG_CALIBRATION = 0x05;
const uint16_t CNVR_MASK = 0x0002;
const uint16_t OVF_MASK = 0x0001;
const uint16_t TRIALS = 100;
const uint32_t TIMEOUT_US = 250000UL;

DFRobot_INA219_IIC ina219(&Wire, INA219_I2C_ADDRESS4);

bool read16(uint8_t reg, uint16_t &value) {
  Wire.beginTransmission(INA219_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(INA219_ADDRESS, (uint8_t)2) != 2) return false;
  value = ((uint16_t)Wire.read() << 8) | Wire.read();
  return true;
}

void fail(const char *message) {
  Serial.println(message);
  while (true) delay(1000);
}

void setup() {
  Serial.begin(115200);
  Wire.begin();
  delay(250);
  Serial.println("INA219 conversion-ready cadence test (0x45)");

  if (!ina219.begin()) fail("ERROR: INA219 initialization failed");
  ina219.linearCalibrate(1000.0f, 1000.0f); // Same neutral ratio as Day 5/6

  uint16_t config, calibration;
  if (!read16(REG_CONFIG, config) || !read16(REG_CALIBRATION, calibration))
    fail("ERROR: Cannot read INA219 configuration/calibration");
  Serial.print("Configuration register: 0x"); Serial.println(config, HEX);
  Serial.print("Calibration register: 0x"); Serial.println(calibration, HEX);
  Serial.print("BADC bits: "); Serial.println((config >> 7) & 0x0F);
  Serial.print("SADC bits: "); Serial.println((config >> 3) & 0x0F);
  Serial.print("MODE bits: "); Serial.println(config & 0x07);

  if ((config & 0x07) != 7)
    fail("ERROR: Expected continuous shunt + bus conversion (MODE=7). Do not change settings without recording them.");

  // INA219 CNVR bit (bus voltage register bit 1) goes HIGH after a
  // completed conversion sequence, and is cleared by reading POWER.
  uint16_t scratch;
  if (!read16(REG_POWER, scratch)) fail("ERROR: Cannot clear CNVR");

  uint32_t sum = 0;
  uint32_t minUs = UINT32_MAX;
  uint32_t maxUs = 0;
  uint16_t overflowCount = 0;

  for (uint16_t i = 0; i < TRIALS; ++i) {
    const uint32_t start = micros();
    uint16_t busReg = 0;

    while (true) {
      if (!read16(REG_BUS_VOLTAGE, busReg)) fail("ERROR: INA219 I2C read failed");
      if (busReg & CNVR_MASK) break;
      if ((uint32_t)(micros() - start) > TIMEOUT_US)
        fail("ERROR: Timed out waiting for CNVR; check sensor mode and connections");
    }

    const uint32_t elapsedUs = (uint32_t)(micros() - start);
    if (busReg & OVF_MASK) ++overflowCount;

    // Clear CNVR for the next observed conversion.
    if (!read16(REG_POWER, scratch)) fail("ERROR: Could not clear CNVR");

    sum += elapsedUs;
    if (elapsedUs < minUs) minUs = elapsedUs;
    if (elapsedUs > maxUs) maxUs = elapsedUs;
  }

  Serial.print("Completed conversions detected: "); Serial.println(TRIALS);
  Serial.print("Mean observed interval (us): "); Serial.println((float)sum / TRIALS, 2);
  Serial.print("Minimum observed interval (us): "); Serial.println(minUs);
  Serial.print("Maximum observed interval (us): "); Serial.println(maxUs);
  Serial.print("Overflow-flag observations: "); Serial.println(overflowCount);
  Serial.println("Test finished. Upload the Day 6 logger again before recording jobs.");
}

void loop() {}
