// How long does analogRead() take? Reads A0 and A1 in turn, 5000 times each, and prints the mean time a call.
#include <Arduino_RouterBridge.h>  // Serial on the UNO Q

void setup() {
  Serial.begin(115200);
}

void loop() {
  static const int BITS[] = {10, 14};  // 10 is the default
  for (int bits : BITS) {
    analogReadResolution(bits);
    uint32_t sum = 0;
    uint32_t start = micros();
    for (int i = 0; i < 5000; i++) sum += analogRead(A0) + analogRead(A1);
    float us = (micros() - start) / 10000.0;
    Serial.println(String(bits) + " bits: " + String(us, 1) + " us a call, " + String(500000 / us, 0) +
                   " Hz per pin for two pins, mean reading " + String(sum / 10000));
  }
  delay(200);
}
