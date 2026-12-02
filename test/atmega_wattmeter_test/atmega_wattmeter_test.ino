#include <Wire.h>
#include "DFRobot_INA219.h"

// Change this to match your I2C scanner result.
DFRobot_INA219_IIC ina219(&Wire, INA219_I2C_ADDRESS4);

// Default neutral calibration.
// Replace with measured values after calibration.
float ina219Reading_mA = 1000.0;
float extMeterReading_mA = 1000.0;

const unsigned long SAMPLE_INTERVAL_MS = 200;
unsigned long lastSample = 0;

void setup() {
  Serial.begin(115200);
  Wire.begin();

  Serial.println("ESP32 Day 5 Wattmeter Validation");

  if (!ina219.begin()) {
    Serial.println("ERROR: INA219 initialization failed");
    while (true) {
      delay(1000);
    }
  }

  ina219.linearCalibrate(
    ina219Reading_mA,
    extMeterReading_mA
  );

  Serial.println("INA219 initialized successfully");
  Serial.println(
    "time_ms,bus_voltage_V,shunt_voltage_mV,"
    "current_mA,power_mW"
  );
}

void loop() {
  unsigned long now = millis();

  if (now - lastSample >= SAMPLE_INTERVAL_MS) {
    lastSample = now;

    float voltage = ina219.getBusVoltage_V();
    float shunt = ina219.getShuntVoltage_mV();
    float current = ina219.getCurrent_mA();

    // Calculate power using measured bus voltage
    // and current instead of the hardware power register.
    float power = voltage * current;

    Serial.print(now);
    Serial.print(",");

    Serial.print(voltage, 3);
    Serial.print(",");

    Serial.print(shunt, 3);
    Serial.print(",");

    Serial.print(current, 2);
    Serial.print(",");

    Serial.println(power, 3);
  }
}
