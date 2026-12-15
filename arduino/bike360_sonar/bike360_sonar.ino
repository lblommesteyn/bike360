// Bike360 rear sonar for Arduino Uno.
//
// Measures distance behind the rider with an HC-SR04 about 16 times a second
// and sends each reading as a D500-format 47-byte lidar frame (header 0x54
// 0x2C, CRC-8 poly 0x4D), so the monitor's lidar decoder is used unchanged.
// The sonar is treated as a narrow rear sector, 175 to 185 degrees.
//
// The monitor answers with one state byte about every 100 ms:
//   'C' clear, 'W' vehicle behind, 'A' close pass, 'L' sensor lost.
// If the monitor goes quiet for 700 ms the board signals "monitor lost"
// on its own instead of staying silent.
//
// Wiring: HC-SR04 VCC->5V, GND->GND, TRIG->D9, ECHO->D10.
//         Buzzer + -> D8, - -> GND (passive or active; driven with a tone).  LED: built-in on D13
//         (optional external LED + 220 ohm resistor on D12).

const uint8_t PIN_TRIG = 9, PIN_ECHO = 10, PIN_BUZZ = 8, PIN_LED = 13, PIN_LED2 = 12;
const unsigned long PING_MS = 60;          // HC-SR04 needs ~60 ms between pings
const unsigned long ECHO_TIMEOUT_US = 26000; // ~4.5 m round trip
const unsigned long MONITOR_TIMEOUT_MS = 700;

char monitorState = 0;          // 0 = never heard
unsigned long lastMonitorMs = 0, lastPingMs = 0;

uint8_t crc8(const uint8_t *d, uint8_t n) {
  uint8_t crc = 0;
  for (uint8_t i = 0; i < n; ++i) {
    crc ^= d[i];
    for (uint8_t b = 0; b < 8; ++b) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x4D) : (uint8_t)(crc << 1);
  }
  return crc;
}

void put16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }

void sendFrame(uint16_t distanceMm) {
  uint8_t f[47];
  f[0] = 0x54; f[1] = 0x2C;
  put16(f + 2, 360);              // nominal "speed" field: the sonar does not rotate
  put16(f + 4, 17500);            // start angle 175.00 deg (rear)
  uint8_t conf = distanceMm ? 200 : 0;
  for (uint8_t i = 0; i < 12; ++i) {
    put16(f + 6 + 3 * i, distanceMm);
    f[8 + 3 * i] = conf;
  }
  put16(f + 42, 18500);           // end angle 185.00 deg
  put16(f + 44, (uint16_t)(millis() % 30000));
  f[46] = crc8(f, 46);
  Serial.write(f, sizeof f);
}

uint16_t measureMm() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(3);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  unsigned long us = pulseIn(PIN_ECHO, HIGH, ECHO_TIMEOUT_US);
  if (us == 0) return 0;                      // no echo in range
  unsigned long mm = us * 343UL / 2000UL;     // speed of sound ~343 m/s
  if (mm < 30 || mm > 4500) return 0;
  return (uint16_t)mm;
}

// Driven with a 2.7 kHz tone, so both passive buzzers (silent on plain DC)
// and active ones sound. tone() is only called when the state changes.
const unsigned int BUZZ_HZ = 2700;
bool buzzing = false;

void setOutputs(bool led, bool buzz) {
  digitalWrite(PIN_LED, led);
  digitalWrite(PIN_LED2, led);
  if (buzz != buzzing) {
    buzzing = buzz;
    if (buzz) tone(PIN_BUZZ, BUZZ_HZ); else noTone(PIN_BUZZ);
  }
}

void updateOutputs(unsigned long now) {
  bool monitorLost = monitorState == 0 || now - lastMonitorMs > MONITOR_TIMEOUT_MS;
  if (monitorLost) {
    // double blink every 2 s, short chirp on the first blink once heard before
    unsigned long p = now % 2000;
    bool led = p < 80 || (p > 200 && p < 280);
    setOutputs(led, monitorState != 0 && p < 40);
    return;
  }
  switch (monitorState) {
    case 'A': { bool on = (now / 90) % 2; setOutputs(on, on); break; }  // fast beeping
    case 'W': setOutputs((now / 400) % 2, false); break;                // slow blink
    case 'L': { unsigned long p = now % 1500; setOutputs(p < 700, p < 60); break; }
    default:  setOutputs(false, false); break;                          // clear
  }
}

void setup() {
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_BUZZ, OUTPUT);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_LED2, OUTPUT);
  Serial.begin(115200);
  setOutputs(true, true); delay(60); setOutputs(false, false);   // power-on chirp
}

void loop() {
  unsigned long now = millis();
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'C' || c == 'W' || c == 'A' || c == 'L') { monitorState = c; lastMonitorMs = now; }
  }
  if (now - lastPingMs >= PING_MS) {
    lastPingMs = now;
    sendFrame(measureMm());
  }
  updateOutputs(millis());
}
