const int LED_PIN = 2;

void setup() {
  Serial.begin(115200);

  pinMode(LED_PIN, OUTPUT);

  Serial.println("ESP32 External Power Test");
  Serial.println("Starting LED blink test...");
}

void loop() {
  digitalWrite(LED_PIN, HIGH);
  Serial.println("LED HIGH");
  delay(1000);

  digitalWrite(LED_PIN, LOW);
  Serial.println("LED LOW");
  delay(1000);
}