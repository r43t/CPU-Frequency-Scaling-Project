#include <Wire.h>
#include "DFRobot_INA219.h"

// Temporary conversion-timing diagnostic for Seeeduino V4.3 / INA219 0x45.
// Run this sketch on the Seeeduino, then restore the Day 6 logger.
DFRobot_INA219_IIC ina219(&Wire, INA219_I2C_ADDRESS4);

const uint8_t ADDR = 0x45;
const uint8_t REG_CONFIG = 0x00;
const uint8_t REG_BUS = 0x02;
const uint8_t REG_POWER = 0x03;
const uint8_t REG_CAL = 0x05;
const uint16_t CNVR = 0x0002;
const uint8_t N = 50;
const uint32_t TIMEOUT_US = 100000UL;

struct Stats {
  uint32_t total, minimum, maximum;
  uint16_t count;
};

void add(Stats &s, uint32_t value) {
  s.total += value;
  if (value < s.minimum) s.minimum = value;
  if (value > s.maximum) s.maximum = value;
  ++s.count;
}
void init(Stats &s) {
  s.total = 0;
  s.minimum = UINT32_MAX;
  s.maximum = 0;
  s.count = 0;
}
void report(const char *name, const Stats &s) {
  Serial.print(name);
  Serial.print(": mean=");
  Serial.print(s.count ? (float)s.total / s.count : 0.0f, 1);
  Serial.print(" us, min=");
  Serial.print(s.count ? s.minimum : 0);
  Serial.print(" us, max=");
  Serial.print(s.maximum);
  Serial.print(" us, n=");
  Serial.println(s.count);
}

bool read16(uint8_t reg, uint16_t &value) {
  Wire.beginTransmission(ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(ADDR, (uint8_t)2) != 2) return false;
  value = ((uint16_t)Wire.read() << 8) | Wire.read();
  return true;
}
bool write16(uint8_t reg, uint16_t value) {
  Wire.beginTransmission(ADDR);
  Wire.write(reg);
  Wire.write((uint8_t)(value >> 8));
  Wire.write((uint8_t)value);
  return Wire.endTransmission() == 0;
}
void fail(const char *msg) {
  Serial.print("ERROR: "); Serial.println(msg);
  while (true) delay(1000);
}

// Return when CNVR is set. Count BUS-register read time separately.
bool waitReady(uint32_t &readyAt, Stats &busReadTime,
               uint16_t &pollCount, uint16_t &status) {
  uint32_t began = micros();
  pollCount = 0;
  while ((uint32_t)(micros() - began) < TIMEOUT_US) {
    uint32_t a = micros();
    if (!read16(REG_BUS, status)) return false;
    uint32_t b = micros();
    add(busReadTime, (uint32_t)(b - a));
    ++pollCount;
    if (status & CNVR) {
      readyAt = b;
      return true;
    }
  }
  return false;
}

void setup() {
  Serial.begin(115200);
  Wire.begin();
  Wire.setClock(400000);
  delay(250);
  Serial.println("INA219 timing diagnostic at 0x45");
  if (!ina219.begin()) fail("INA219 init failed");
  ina219.linearCalibrate(1000.0f, 1000.0f);
  uint16_t original, calibration;
  if (!read16(REG_CONFIG, original) || !read16(REG_CAL, calibration))
    fail("Cannot read configuration");
  Serial.print("Original CONFIG: 0x"); Serial.println(original, HEX);
  Serial.print("CAL: 0x"); Serial.println(calibration, HEX);
  Serial.print("BADC: "); Serial.println((original >> 7) & 15);
  Serial.print("SADC: "); Serial.println((original >> 3) & 15);
  Serial.print("MODE: "); Serial.println(original & 7);
  if ((original & 7) != 7) fail("Expected continuous shunt+bus mode 7");

  Stats busReads, powerReads, readySpacing, clearToReady, triggerToReady, triggerWrites;
  init(busReads); init(powerReads); init(readySpacing);
  init(clearToReady); init(triggerToReady); init(triggerWrites);
  uint16_t scratch = 0, status = 0, polls = 0;
  uint16_t badContinuous = 0, badTriggered = 0;

  Serial.println("PHASE A: continuous mode; polling CNVR, then clearing via POWER read");
  if (!read16(REG_POWER, scratch)) fail("Clear CNVR failed");
  uint32_t prevReady = 0;
  for (uint8_t i = 0; i < N; ++i) {
    uint32_t readyAt = 0;
    if (!waitReady(readyAt, busReads, polls, status)) {
      ++badContinuous;
      break;
    }
    if (i > 0) add(readySpacing, (uint32_t)(readyAt - prevReady));
    prevReady = readyAt;
    uint32_t a = micros();
    if (!read16(REG_POWER, scratch)) fail("POWER read failed");
    uint32_t clearedAt = micros();
    add(powerReads, (uint32_t)(clearedAt - a));
    // Measure time from power-register read completion to the NEXT ready detection
    // via readySpacing, below; no extra bus reads or Serial output in the loop.
  }
  report("Continuous detection-to-detection", readySpacing);
  report("Bus register I2C read", busReads);
  report("Power register I2C read", powerReads);
  Serial.print("Continuous timeouts: "); Serial.println(badContinuous);

  // PHASE B: triggered shunt+bus mode, keeping original gain and ADC bits.
  // Writing MODE=3 starts ONE new shunt+bus conversion cycle per iteration.
  const uint16_t triggeredConfig = (original & (uint16_t)~0x0007) | 0x0003;
  init(busReads);
  Serial.println("PHASE B: single-shot triggered shunt+bus conversion");
  Serial.print("Triggered CONFIG: 0x"); Serial.println(triggeredConfig, HEX);
  for (uint8_t i = 0; i < N; ++i) {
    uint32_t begin = micros();
    if (!write16(REG_CONFIG, triggeredConfig)) fail("Trigger write failed");
    uint32_t afterWrite = micros();
    add(triggerWrites, (uint32_t)(afterWrite - begin));
    uint32_t readyAt = 0;
    if (!waitReady(readyAt, busReads, polls, status)) {
      ++badTriggered;
      break;
    }
    add(triggerToReady, (uint32_t)(readyAt - begin));
    add(clearToReady, (uint32_t)(readyAt - afterWrite));
    // Clear CNVR, though writing the next MODE=3 also clears it.
    if (!read16(REG_POWER, scratch)) fail("Triggered POWER read failed");
  }
  // Restore the exact original register state before leaving the diagnostic.
  if (!write16(REG_CONFIG, original)) fail("Could not restore CONFIG");
  uint16_t restored;
  if (!read16(REG_CONFIG, restored)) fail("Cannot verify restored CONFIG");
  report("Trigger write I2C time", triggerWrites);
  report("Trigger-start to ready", triggerToReady);
  report("Trigger-write-end to ready", clearToReady);
  report("Triggered BUS register read", busReads);
  Serial.print("Triggered timeouts: "); Serial.println(badTriggered);
  Serial.print("Restored CONFIG: 0x"); Serial.println(restored, HEX);
  Serial.println("Finished. Re-upload Seeeduino Day 6 logger for normal captures.");
}

void loop() {}
