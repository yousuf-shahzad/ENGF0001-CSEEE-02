// heater_local.ino — standalone heater, no comms. ESP32-WROVER-E DevKitC.
// Kept separate from comms_subsystem/firmware/nano_side.ino while it is being tested.
//
// Wiring (team schematic): GPIO26 -> 100 ohm -> IRLB8748 gate (10k gate -> GND), heater 3 ohm / 30 W
// between +12 V and the drain. Thermistor: 10k from 3V3 to GPIO32, 10k NTC from GPIO32 to GND.
//
// Power: heater ON means 8.5 V effective (RMS). D = (8.5/12)^2 = 0.502 -> 513/1023 counts -> 24 W.
// A DC multimeter across the heater will read the AVERAGE, about 6 V, not 8.5 V; that is expected.
//
// Serial Monitor at 115200, "Newline" line ending:
//   on      -> start heating (holds Tset with +/-0.5 C on/off control)
//   off     -> heater off
//   25..35  -> new setpoint in C
// Starts OFF on every boot. Cuts out by itself if the sensor reading is bad or the water is
// below 5 C or above 38 C; type "on" again to restart after it cuts out.
//
// Heater-on measurement error: with the heater on, the reading was ~2.2 C low (24.52 C against a
// thermometer at 26.7 C) and accurate with it off. The heater's ~4 A return current shares ground
// wiring with the thermistor, lifting the bottom of the divider above the ESP32's ground: ~70-80 mV
// on GPIO32 is ~2 C low. Averaging cannot remove it because it is a steady offset, not noise.
// readTempClean() therefore cuts the heater for the few ms of each reading (~3 % of its power).
// The proper fix is wiring: heater return straight to the 12 V supply's negative, and the
// thermistor's GND leg straight to an ESP32 GND pin. The log prints both readings ("T" clean,
// "Traw" with the heater left as it is), so dT shows whether the wiring fix has worked.

const int THERM_PIN = 32, HEATER_PIN = 26;
const float R_FIXED = 10000;           // measured value of the fixed resistor
const float VCC = 3.30;                // measured voltage on the 3V3 pin
const float R0 = 10946, BETA = 3959;   // 4-point fit: 15.0 / 25.6 / 30.7 / 35.4 C, max error 0.34 C
const float T0K = 25.0 + 273.15;

const int ON_DUTY = 513;               // 8.5 V effective from 12 V (10-bit PWM)
const float T_MIN = 5, T_MAX = 38;     // safety cut-out limits
const unsigned int SETTLE_US = 500;    // heater current gone, ground back at 0 V, before reading

float Tset = 30, deltaT = 0.5;
bool enabled = false;                  // set by "on" / "off"
bool heater = false;                   // what the pin is actually doing
unsigned long t1 = 0, t2 = 0;
float lastV = 0, lastR = 0;

float readTemp()
{
    const int N = 64;
    uint32_t sum = 0;
    for (int i = 0; i < N; i++) sum += analogReadMilliVolts(THERM_PIN);
    float v = sum / (float)N / 1000.0;
    lastV = v;
    if (v < 0.10 || v > 3.00) return NAN;  // open/short circuit or outside reliable ADC range
    float Rth = R_FIXED * v / (VCC - v);   // thermistor on the GND side
    lastR = Rth;
    return 1.0 / (1.0 / T0K + log(Rth / R0) / BETA) - 273.15;
}

// Reads with the heater current stopped, so its ground drop is not in the measurement.
float readTempClean()
{
    const bool wasOn = heater;
    if (wasOn) { ledcWrite(HEATER_PIN, 0); delayMicroseconds(SETTLE_US); }
    float T = readTemp();
    if (wasOn) ledcWrite(HEATER_PIN, ON_DUTY);
    return T;
}

void setHeater(bool on)
{
    if (on != heater) {
        heater = on;
        ledcWrite(HEATER_PIN, heater ? ON_DUTY : 0);
    }
}

void setup()
{
    pinMode(HEATER_PIN, OUTPUT);
    digitalWrite(HEATER_PIN, LOW);
    Serial.begin(115200);
    Serial.setTimeout(20);
    analogReadResolution(12);
    analogSetPinAttenuation(THERM_PIN, ADC_11db);
    if (!ledcAttach(HEATER_PIN, 20000, 10)) {
        Serial.println("PWM setup failed on GPIO26 - heater stays off.");
        while (true) delay(1000);
    }
    ledcWrite(HEATER_PIN, 0);
    Serial.println("Heater ready, OFF. Type: on / off / 25..35 (setpoint C)");
}

void loop()
{
    if (Serial.available()) {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        if (cmd.equalsIgnoreCase("on"))       { enabled = true;  Serial.println("Heating ON"); }
        else if (cmd.equalsIgnoreCase("off")) { enabled = false; setHeater(false); Serial.println("Heating OFF"); }
        else if (cmd.length()) {
            float s = cmd.toFloat();
            if (s >= 25 && s <= 35) { Tset = s; Serial.printf("Tset = %.1f C\n", Tset); }
            else Serial.println("Use: on / off / a setpoint 25..35");
        }
    }

    if (millis() - t1 >= 100) {
        t1 += 100;
        float T = readTempClean();

        if (enabled && (isnan(T) || T < T_MIN || T > T_MAX)) {
            enabled = false;                       // latch off until someone types "on" again
            Serial.printf("CUT-OUT: T=%.2f C (v=%.3f V) - heater off. Check the probe, then type on.\n", T, lastV);
        }

        bool want = heater;
        if (T < Tset - deltaT) want = true;
        if (T > Tset + deltaT) want = false;
        if (!enabled || isnan(T)) want = false;
        setHeater(want);

        if (millis() - t2 >= 1000) {
            t2 += 1000;
            const float v = lastV, r = lastR;          // the clean reading's values
            const float Traw = readTemp();             // heater left as it is: shows the offset
            Serial.printf("T=%.2f  Traw=%.2f  dT=%.2f  v=%.3f  Rth=%.0f  Tset=%.1f  enabled=%d  heater=%d\n",
                          T, Traw, T - Traw, v, r, Tset, enabled, heater);
        }
    }
}
