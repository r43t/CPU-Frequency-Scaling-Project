#include <Wire.h>
#include <Adafruit_INA219.h>

Adafruit_INA219 ina219(0x45);

const uint8_t MARKER_PIN = 2;
const uint32_t SAMPLE_INTERVAL_US = 5000;

uint32_t lastSampleStart = 0;
bool firstSample = true;

void setup() {
  pinMode(MARKER_PIN, INPUT);
  Serial.begin(230400);
  Wire.begin();

  if (!ina219.begin()) {
    Serial.println("# ERROR: INA219 not detected");
    while (true) {}
  }

  // Use the SAME calibration as Day 5.
  ina219.setCalibration_32V_2A();

  Serial.println(
    "timestamp_us,dt_us,voltage_V,current_mA,"
    "power_mW,marker_before,marker_after,"
    "boundary_overlap"
  );
}

void loop() {
  uint32_t now = micros();

  if (!firstSample &&
      (uint32_t)(now - lastSampleStart)
          < SAMPLE_INTERVAL_US) {
    return;
  }

  uint32_t dt = firstSample
      ? 0
      : (uint32_t)(now - lastSampleStart);

  firstSample = false;
  lastSampleStart = now;

  uint8_t markerBefore = digitalRead(MARKER_PIN);

  float voltage = ina219.getBusVoltage_V();
  float current = ina219.getCurrent_mA();
  float power = ina219.getPower_mW();

  uint8_t markerAfter = digitalRead(MARKER_PIN);
  uint8_t overlap = (markerBefore != markerAfter);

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
  Serial.println(overlap);
}