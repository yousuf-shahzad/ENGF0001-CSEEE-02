// EXEMPLAR DATA OUTPUT (over physical RX0/TX1 via Serial0)
// 394.52\r\n
// 395.18\r\n
// 396.04\r\n
// Uses LINK_SERIAL.println(currentRPM, 2); to give the reading to 2dp followed by \r\n.
//
// HARDWARE NOTES FOR ARDUINO NANO ESP32:
// - Use a 3.3 V logic-level MOSFET (Ron < 1 Ohm), a flyback diode (1N4001/1N4148),
//   and a 470 uF supply decoupling capacitor on the 5 V VBUS rail.
// - Nano ESP32 GPIO pins are 3.3 V ONLY (NOT 5 V tolerant!).
//   If the other board is a 5 V Arduino (Uno/Nano), put a 3.3 V <-> 5 V level shifter
//   (or resistor divider on RX0) between RX0/TX1 and the other board, and ensure the
//   Hall sensor output does not drive D2 above 3.3 V (open-collector + INPUT_PULLUP is safe).

// On Arduino Nano ESP32:
// - Serial  = USB-C (PC Serial Monitor)
// - Serial0 = Physical RX0 (D0) / TX1 (D1) hardware UART pins
// Change to Serial for USB testing, or Serial1 (with custom pins) to avoid ESP32 boot logs on UART0.
#define LINK_SERIAL Serial0

// STIRRING CONSTANT SET UP
// Use board labels (D10, D2) so this works in both "By Arduino pin" and "By GPIO number" IDE modes
const int motorPin = D10;  // Connected to 3.3 V logic MOSFET Gate
const int hallPin  = D2;   // Hall effect sensor output
const float pulsesPerRev = 70.0f;

// ESP32 LEDC hardware PWM configuration (matches lecture slides: 20 kHz, 10-bit = 0..1023)
const uint32_t pwmFreqHz = 20000;
const uint8_t pwmResolutionBits = 10;
const int pwmMaxDuty = (1 << pwmResolutionBits) - 1; // 1023
const uint8_t pwmChannel = 0;                        // Used on Arduino ESP32 Core v2.x

// Motor (plant) and sensor parameters
const float Kv = 250.0f;              // Motor speed constant (RPM per Volt)
const float T = 0.15f;                // Motor and load time constant (s)
const float supplyVoltage = 5.0f;     // Motor supply voltage (V, from VBUS)
const float RPMmax = 1500.0f;         // Max valid RPM (noise rejection threshold)
const unsigned long TminUs = (unsigned long)(60000000.0f / (RPMmax * pulsesPerRev));

// Desired control parameters ('Fast' design: wn = 1/T; use 0.5f / T for 'Smooth' design)
const float wn = 1.0f / T;
const float zeta = 1.0f;

// PI controller coefficients
const float wo = 1.0f / T;
const float Kp = (2.0f * zeta * wn / wo - 1.0f) / Kv;
const float KI = (wn * wn) / (Kv * wo);
const float freqToRPM = 60.0f / pulsesPerRev;

// Timing constants
const unsigned long controlIntervalUs = 10000;   // 10 ms (100 Hz) PI loop
const unsigned long stallTimeoutUs = 100000;     // 100 ms (0.1 s) stall timeout
const unsigned long rpmReportIntervalMs = 250;   // 250 ms (4 Hz) telemetry report

// Integer-only 7-pulse averaging window (7 pulses = 1 full motor shaft rev before 10:1 gearbox)
// ESP32 ISRs must NOT use floating-point maths (triggers Coprocessor Exception panic).
const uint8_t avgPulseWindow = 7;

// Dual-core-safe spinlock mutex for sharing ISR data with loop() on ESP32
portMUX_TYPE isrMux = portMUX_INITIALIZER_UNLOCKED;

// Shared ISR variables (integers/booleans only)
volatile unsigned long pulseTimesUs[avgPulseWindow + 1] = {0};
volatile uint8_t validIntervalCount = 0; // Valid intervals recorded in window (0..7)
volatile bool hasFirstPulse = false;
volatile unsigned long lastPulseTimeUs = 0;
volatile unsigned long windowPeriodUs = 0;

// Controller and serial state
unsigned long lastControlTimeUs = 0;
unsigned long lastRPMReportTimeMs = 0;

float targetRPM = 0.0f;
float currentRPM = 0.0f;
float kiIntegralError = 0.0f;

char serialBuffer[16];
size_t serialIndex = 0;
bool discardSerialLine = false;

// Helper to write 10-bit PWM cleanly on both Arduino ESP32 Core v2.x and v3.x+
void writeMotorPWM(int duty) {
  duty = constrain(duty, 0, pwmMaxDuty);
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcWrite(motorPin, (uint32_t)duty);
#else
  ledcWrite(pwmChannel, (uint32_t)duty);
#endif
}

// IRAM_ATTR keeps the ISR in internal RAM; integer-only maths avoids ESP32 FPU ISR crash
void IRAM_ATTR countPulse() {
  unsigned long nowUs = micros();

  portENTER_CRITICAL_ISR(&isrMux);

  if (!hasFirstPulse) {
    pulseTimesUs[0] = nowUs;
    lastPulseTimeUs = nowUs;
    hasFirstPulse = true;
    validIntervalCount = 0;
    windowPeriodUs = 0;
  } else {
    unsigned long dtUs = nowUs - pulseTimesUs[0];

    if (dtUs > TminUs) { // Reject high-frequency sensor noise
      for (int i = avgPulseWindow; i > 0; i--) {
        pulseTimesUs[i] = pulseTimesUs[i - 1];
      }
      pulseTimesUs[0] = nowUs;
      lastPulseTimeUs = nowUs;

      if (validIntervalCount < avgPulseWindow) {
        validIntervalCount++;
      }
      windowPeriodUs = pulseTimesUs[0] - pulseTimesUs[validIntervalCount];
    }
  }

  portEXIT_CRITICAL_ISR(&isrMux);
}

void serialSetUp() {
  LINK_SERIAL.begin(115200); // Physical RX0 / TX1 connected to the other Arduino
}

void motorSetUp() {
  pinMode(hallPin, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(hallPin), countPulse, RISING);

#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcAttach(motorPin, pwmFreqHz, pwmResolutionBits);
#else
  ledcSetup(pwmChannel, pwmFreqHz, pwmResolutionBits);
  ledcAttachPin(motorPin, pwmChannel);
#endif
  writeMotorPWM(0);

  unsigned long nowUs = micros();
  portENTER_CRITICAL(&isrMux);
  lastPulseTimeUs = nowUs;
  hasFirstPulse = false;
  validIntervalCount = 0;
  windowPeriodUs = 0;
  portEXIT_CRITICAL(&isrMux);

  lastControlTimeUs = nowUs;
  lastRPMReportTimeMs = millis();
}

void applyReceivedRPMToken() {
  serialBuffer[serialIndex] = '\0';
  serialIndex = 0;

  if (serialBuffer[0] == '\0') return;

  bool sawDigit = false;
  bool sawDecimal = false;

  // Accepts 2-decimal-place numbers (e.g. "500.00") as well as integers ("500")
  for (size_t i = 0; serialBuffer[i] != '\0'; i++) {
    char c = serialBuffer[i];
    if (isDigit(c)) {
      sawDigit = true;
    } else if (c == '.' && !sawDecimal) {
      sawDecimal = true;
    } else {
      return;
    }
  }

  if (!sawDigit) return;

  float parsedRPM = atof(serialBuffer);
  targetRPM = constrain(parsedRPM, 0.0f, RPMmax);
}

// Checks RX0 for a new desired RPM (expects numbers like "500.00" terminated by '\n' or '\r')
void checkSerialRPM() {
  while (LINK_SERIAL.available() > 0) {
    char incoming = (char)LINK_SERIAL.read();

    if (incoming == '\n' || incoming == '\r') {
      if (discardSerialLine) {
        serialIndex = 0;
        discardSerialLine = false;
      } else {
        applyReceivedRPMToken();
      }
    } else if (discardSerialLine) {
      continue; // Ignore rest of an overlong line (e.g. ESP32 boot log on UART0)
    } else if (serialIndex < sizeof(serialBuffer) - 1) {
      serialBuffer[serialIndex++] = incoming;
    } else {
      serialIndex = 0;
      discardSerialLine = true;
    }
  }
}

// Safely reads integer pulse window from ISR, computes float RPM here, and zeroes RPM on stall
void updateMeasuredRPM(unsigned long nowUs) {
  unsigned long latestPulse;
  unsigned long periodSnapshot;
  uint8_t intervalCountSnapshot;

  portENTER_CRITICAL(&isrMux);
  latestPulse = lastPulseTimeUs;
  periodSnapshot = windowPeriodUs;
  intervalCountSnapshot = validIntervalCount;
  portEXIT_CRITICAL(&isrMux);

  if (nowUs - latestPulse > stallTimeoutUs) {
    portENTER_CRITICAL(&isrMux);
    if (nowUs - lastPulseTimeUs > stallTimeoutUs) {
      hasFirstPulse = false;
      validIntervalCount = 0;
      windowPeriodUs = 0;
    }
    portEXIT_CRITICAL(&isrMux);
    currentRPM = 0.0f;
  } else if (intervalCountSnapshot > 0 && periodSnapshot > 0) {
    float freqHz = (1000000.0f * (float)intervalCountSnapshot) / (float)periodSnapshot;
    currentRPM = freqHz * freqToRPM;
  } else {
    currentRPM = 0.0f;
  }
}

// Runs closed-loop PI speed control at a fixed 10 ms interval
void updatePIControl() {
  unsigned long nowUs = micros();
  unsigned long elapsedUs = nowUs - lastControlTimeUs;
  if (elapsedUs < controlIntervalUs) return;

  float dtSeconds = elapsedUs * 1e-6f;
  lastControlTimeUs = nowUs;

  updateMeasuredRPM(nowUs);

  if (targetRPM <= 0.0f) {
    kiIntegralError = 0.0f;
    writeMotorPWM(0);
    return;
  }

  float error = targetRPM - currentRPM;
  kiIntegralError += KI * error * dtSeconds;
  kiIntegralError = constrain(kiIntegralError, 0.0f, supplyVoltage); // Anti-windup clamp

  float motorVoltage = Kp * error + kiIntegralError;
  motorVoltage = constrain(motorVoltage, 0.0f, supplyVoltage);

  int pwmDuty = (int)roundf((motorVoltage / supplyVoltage) * (float)pwmMaxDuty);
  writeMotorPWM(pwmDuty);
}

// Sends measured RPM as a 2-decimal-place number over TX1
void sendRPM() {
  unsigned long nowMs = millis();
  if (nowMs - lastRPMReportTimeMs >= rpmReportIntervalMs) {
    lastRPMReportTimeMs = nowMs;
    LINK_SERIAL.println(currentRPM, 2);
  }
}

void setup() {
  serialSetUp();
  motorSetUp();
}

void loop() {
  checkSerialRPM();
  updatePIControl();
  sendRPM();
}
