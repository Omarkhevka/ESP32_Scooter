#include <math.h>

#define DASH_RX_PIN 20
#define DASH_TX_PIN 21
#define PWM_OUT_PIN 4
#define BTN_PIN 3
#define SPEED_PULSE_PIN 6 // Сигнал YBS через дільник 10 кОм / 20 кОм + конденсатор 10-100 нФ на GND

const uint8_t THROTTLE_MIN = 42;
const uint8_t THROTTLE_MAX = 203;
const uint8_t BRAKE_THRESHOLD = 60;

// Калібрування колеса 8.5" (15 імпульсів/оберт)
const float PULSES_PER_REV = 15.0f;
const float WHEEL_DIAMETER_M = 0.216f;
const float WHEEL_CIRCUMFERENCE_M = 3.1415926f * WHEEL_DIAMETER_M;
const float KMH_PER_HZ = (WHEEL_CIRCUMFERENCE_M * 3.6f) / PULSES_PER_REV; // ~0.16286

// Фільтрація періоду імпульсів YBS:
// 29 км/год = ~180 Гц = період 5555 мкс.
// Все, що коротше 4500 мкс (~36 км/год), вважаємо ШІМ-наводкою і ігноруємо!
const uint32_t MIN_VALID_PERIOD_US = 4500UL;
const uint32_t MAX_VALID_PERIOD_US = 250000UL; // Менше 4 Гц (~0.65 км/год) = зупинка
const unsigned long SPEED_TIMEOUT_MS = 300UL;

const unsigned long BTN_CONFIRM_MS = 100;
const unsigned long BTN_DEBOUNCE_MS = 300;

uint8_t rxBuf[64];
uint8_t rxIdx = 0;
unsigned long lastRxTime = 0;

uint8_t currentPct = 0;
bool lightOn = false;

bool lowCandidateActive = false;
unsigned long lowStartMs = 0;
bool pressLatched = false;
unsigned long lastToggleMs = 0;

// Змінні вимірювання періоду YBS
volatile uint32_t lastEdgeUs = 0;
volatile uint32_t filteredPeriodUs = 0;
volatile uint32_t lastValidPulseMs = 0;
volatile uint8_t validStreak = 0;

float smoothedSpeedKmh = 0.0f;
uint8_t currentSpeedKmh = 0;
unsigned long lastSpeedUpdateMs = 0;

void IRAM_ATTR onSpeedPulse() {
uint32_t nowUs = (uint32_t)micros();
uint32_t dt = nowUs - lastEdgeUs;
lastEdgeUs = nowUs;

// Відсікаємо високочастотний ШІМ-шум (короткі імпульси < 4.5 мс)
if (dt < MIN_VALID_PERIOD_US) {
return;
}

if (dt > MAX_VALID_PERIOD_US) {
validStreak = 0;
return;
}

// Вимагаємо мінімум 3 стабільні імпульси поспіль, щоб відсіяти одиночні завади
if (validStreak < 3) {
validStreak++;
filteredPeriodUs = dt;
} else {
// Експоненційне згладжування періоду прямо в перериванні
filteredPeriodUs = (filteredPeriodUs * 3 + dt) / 4;
}
lastValidPulseMs = millis();
}

void updateSpeedMeasurement() {
unsigned long nowMs = millis();
if (nowMs - lastSpeedUpdateMs < 100UL) return;
lastSpeedUpdateMs = nowMs;

noInterrupts();
uint32_t period = filteredPeriodUs;
uint32_t lastMs = lastValidPulseMs;
uint8_t streak = validStreak;
interrupts();

float rawSpeed = 0.0f;

// Якщо імпульсів не було довше 300 мс — колесо стоїть
if ((nowMs - lastMs) > SPEED_TIMEOUT_MS || streak < 2 || period == 0UL) {
rawSpeed = 0.0f;
smoothedSpeedKmh *= 0.6f;
if (smoothedSpeedKmh < 0.6f) {
smoothedSpeedKmh = 0.0f;
}
} else {
float freqHz = 1000000.0f / (float)period;
rawSpeed = freqHz * KMH_PER_HZ;
smoothedSpeedKmh = (0.35f * rawSpeed) + (0.65f * smoothedSpeedKmh);
}

long roundedSpeed = lroundf(smoothedSpeedKmh);
if (roundedSpeed < 0L) roundedSpeed = 0L;
if (roundedSpeed > 99L) roundedSpeed = 99L;
currentSpeedKmh = (uint8_t)roundedSpeed;
}

uint16_t calcChecksum(uint8_t *data, uint8_t len) {
uint16_t sum = 0;
for (uint8_t i = 0; i < len; i++) {
sum += data[i];
}
return sum ^ 0xFFFF;
}

bool verifyPacketChecksum(uint8_t *buf, uint8_t totalLen) {
if (totalLen < 8) return false;
uint16_t expectedCrc = calcChecksum(&buf[2], totalLen - 4);
uint16_t actualCrc = (uint16_t)buf[totalLen - 2] | ((uint16_t)buf[totalLen - 1] << 8);
return expectedCrc == actualCrc;
}

void sendPacket(uint8_t displayValue, uint8_t lightByte) {
uint8_t packet[14] = {
0x55, 0xAA,
0x08,
0x21,
0x64,
0x00,
0x02,
displayValue,
lightByte,
0x00,
0x00,
0x00,
0x00, 0x00
};

uint16_t crc = calcChecksum(&packet[2], 10);
packet[12] = crc & 0xFF;
packet[13] = (crc >> 8) & 0xFF;

Serial1.write(packet, 14);
Serial1.flush();

unsigned long t = millis();
uint8_t discarded = 0;
while (discarded < 14 && (millis() - t < 3)) {
if (Serial1.available()) {
Serial1.read();
discarded++;
}
}
}

void handleHardwareButton() {
bool isLow = (digitalRead(BTN_PIN) == LOW);
unsigned long nowMs = millis();

if (isLow) {
if (!lowCandidateActive) {
lowCandidateActive = true;
lowStartMs = nowMs;
} else if (!pressLatched && (nowMs - lowStartMs >= BTN_CONFIRM_MS)) {
pressLatched = true;
if (nowMs - lastToggleMs >= BTN_DEBOUNCE_MS) {
lightOn = !lightOn;
lastToggleMs = nowMs;
sendPacket(currentSpeedKmh, lightOn ? 0x01 : 0x00);
}
}
} else {
lowCandidateActive = false;
pressLatched = false;
}
}

void setup() {
pinMode(BTN_PIN, INPUT_PULLUP);
pinMode(PWM_OUT_PIN, OUTPUT);
analogWrite(PWM_OUT_PIN, 0);

pinMode(SPEED_PULSE_PIN, INPUT);
attachInterrupt(digitalPinToInterrupt(SPEED_PULSE_PIN), onSpeedPulse, RISING);

Serial1.begin(115200, SERIAL_8N1, DASH_RX_PIN, DASH_TX_PIN);
Serial1.setRxBufferSize(256);
}

void loop() {
handleHardwareButton();
updateSpeedMeasurement();

if (rxIdx > 0 && (millis() - lastRxTime > 25)) {
rxIdx = 0;
}

while (Serial1.available()) {
uint8_t b = Serial1.read();
lastRxTime = millis();

if (rxIdx == 0) {
if (b != 0x55) continue;
rxBuf[rxIdx++] = b;
continue;
}

if (rxIdx == 1) {
if (b == 0xAA) {
rxBuf[rxIdx++] = b;
} else if (b == 0x55) {
rxIdx = 1;
} else {
rxIdx = 0;
}
continue;
}

rxBuf[rxIdx++] = b;
if (rxIdx >= sizeof(rxBuf)) {
rxIdx = 0;
continue;
}

if (rxIdx >= 6) {
uint8_t expectedLen = rxBuf[2] + 6;
if (expectedLen < 8 || expectedLen > sizeof(rxBuf)) {
rxIdx = 0;
continue;
}

if (rxIdx >= expectedLen) {
if (rxBuf[3] == 0x20 && verifyPacketChecksum(rxBuf, expectedLen)) {
uint8_t rawThrottle = (expectedLen > 7) ? rxBuf[7] : THROTTLE_MIN;
uint8_t cVal = constrain(rawThrottle, THROTTLE_MIN, THROTTLE_MAX);
currentPct = map(cVal, THROTTLE_MIN, THROTTLE_MAX, 0, 99);

uint8_t rawBrake = (expectedLen > 8) ? rxBuf[8] : 0;
bool brakeHeld = (rawBrake >= BRAKE_THRESHOLD);

uint8_t pwmVal = 0;
if (!brakeHeld && currentPct > 0) {
pwmVal = map(currentPct, 0, 99, 0, 255);
}
analogWrite(PWM_OUT_PIN, pwmVal);

sendPacket(currentSpeedKmh, lightOn ? 0x01 : 0x00);
}
rxIdx = 0;
}
}
}
}