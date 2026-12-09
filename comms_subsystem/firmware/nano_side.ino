// nano_side.ino — Challenge 2, Nano ESP32 local controller.
//
// Architecture (team block diagram):
//   Sensors/Interfaces ─▶ Nano ESP32 (this board) ─▶ Drivers/Actuators ─▶ Bioreactor
//                          │ UART (Serial1, D0/D1)
//                          ▼
//                     ESP32 Bridge (DevKitC) ─▶ MQTT
//
// This file owns: telemetry every 500 ms, command handling + ack, heartbeat, failsafe, and the three
// local loops behind the control_* / sensors_* hooks at the bottom: stirring, heating and pH.
// Frame code lives in comms_protocol.h and is shared unchanged with the bridge.

#include "comms_protocol.h"

#define LINK Serial1            // D0 = RX, D1 = TX on the Nano ESP32
const unsigned long LINK_BAUD = 115200;  // both ends are Nano ESP32 — see PROTOCOL.md §2
// The esp32 core does not define PIN_SERIAL1_TX/RX; bind the header pins explicitly or UART1
// transmits into nowhere and the other board sees silence indistinguishable from a dead wire.
const int LINK_RX = 0;    // pin printed RX0 on these boards (native GPIO0)
const int LINK_TX = 1;    // pin printed TX1 on these boards (native GPIO1)

using namespace comms;

// ---- bounds, one place, matching PROTOCOL.md §4 and the block diagram spec ----
static const float TEMP_MIN = 25.0f, TEMP_MAX = 35.0f;   // °C, ±0.5
static const float RPM_MIN  = 500.0f, RPM_MAX = 1500.0f; // rpm, ±20
static const float PH_MIN   = 3.0f,   PH_MAX  = 7.0f;    // pH target, as the dashboard validates it

// Open decision D7 (PROTOCOL.md §4): how long the plant may keep holding setpoint after the bridge
// reports cloud=0, before it stops heating. 30 s covers a broker reconnect (the bridge retries every
// 2 s). Used by the recommended bounded-grace policy; the hook below is where it gets applied.
static const unsigned long CLOUD_GRACE_MS = 30000;

// Forward declarations (Arduino IDE would generate these; explicit keeps PlatformIO happy too).
void  sensors_begin();
float sensors_tempC();
float sensors_pH();
float sensors_rpm();
void  control_begin();
void  control_allOff();
void  control_setHeat(float celsius);
void  control_setStir(float rpm);
void  control_setPH(float ph);
void  control_tick();                       // local feedback loops, called once per loop()
void  cloud_changed(bool up, unsigned long outageMs);
float control_heatSetpoint();
float control_stirSetpoint();
bool  control_heatOn();
bool  control_stirOn();

static Parser      parser;
static Frame       frame;
static uint8_t     txSeq = 0;
static unsigned long lastTelemetry = 0, lastHeartbeat = 0, lastRxMs = 0;
static unsigned long lastDiag = 0;       // periodic USB liveness line for the bench
static unsigned long txFrames = 0;       // frames handed to the UART, for the bench counter
static bool        safeState = true;      // never heat on boot
static bool        cloudUp = false;       // the bridge's uplink, as reported in its H frames
static unsigned long cloudDownSince = 0;  // millis() when the uplink was last seen going down

static void send(char type, const char* payload = "")
{
    char out[MAX_FRAME + 1];
    if (build(out, sizeof(out), type, txSeq++, payload)) { LINK.print(out); txFrames++; }
}

static void sendAck(uint8_t seq, bool ok, const char* why = "")
{
    char payload[24];
    if (ok) snprintf(payload, sizeof(payload), "ok");
    else    snprintf(payload, sizeof(payload), "err=%s", why);
    char out[MAX_FRAME + 1];
    if (build(out, sizeof(out), 'A', seq, payload)) LINK.print(out);
}

static void sendTelemetry()
{
    char payload[PAYLOAD_MAX + 1];
    snprintf(payload, sizeof(payload),
             "temp=%.1f,temp_sp=%.1f,ph=%.2f,rpm=%d,rpm_sp=%d,heat=%d,stir=%d",
             sensors_tempC(), control_heatSetpoint(), sensors_pH(),
             (int)(sensors_rpm() + 0.5f), (int)(control_stirSetpoint() + 0.5f),
             control_heatOn() ? 1 : 0, control_stirOn() ? 1 : 0);
    send('T', payload);
}

// The H frame carries the bridge's own view of its uplink, so the controller sees two separate
// faults: silence on the wire (failsafe, below) and a bridge that is alive but cloudless. What the
// local loops should DO about a cloud outage is the heating lead's decision, not the link's, so this
// only tracks it and hands it to the hook at the bottom of the file.
static void handleHeartbeat(const Frame& f, unsigned long now)
{
    char c[4] = {0};
    if (!getValue(f, "cloud", c, sizeof(c))) return;
    const bool up = (c[0] == '1');
    if (up == cloudUp) return;

    const unsigned long outageMs = (up && cloudDownSince) ? (now - cloudDownSince) : 0;
    cloudDownSince = up ? 0 : now;
    cloudUp = up;
    cloud_changed(up, outageMs);
}

static void handleCommand(const Frame& f)
{
    char act[16] = {0}, val[16] = {0};
    if (!getValue(f, "act", act, sizeof(act))) { sendAck(f.seq, false, "unsupported"); return; }

    if (strcmp(act, "all_off") == 0) {              // always honoured
        control_allOff();
        safeState = true;
        sendAck(f.seq, true);
        return;
    }

    if (!getValue(f, "val", val, sizeof(val))) { sendAck(f.seq, false, "range"); return; }
    const float v = atof(val);

    if (strcmp(act, "heat") == 0) {
        if (v < TEMP_MIN || v > TEMP_MAX) { sendAck(f.seq, false, "range"); return; }
        control_setHeat(v);
        safeState = false;
    } else if (strcmp(act, "stir") == 0) {
        if (v < RPM_MIN || v > RPM_MAX) { sendAck(f.seq, false, "range"); return; }
        control_setStir(v);
        safeState = false;
    } else if (strcmp(act, "ph") == 0 || strcmp(act, "ph_cal") == 0) {
        // The dashboard sends its pH *target* as act=ph_cal (val 3.0-7.0); "ph" is accepted too so
        // the clearer name works if the dashboard is changed. No buffer calibration exists in the pH
        // code, so ph_cal has no other meaning to collide with.
        if (v < PH_MIN || v > PH_MAX) { sendAck(f.seq, false, "range"); return; }
        control_setPH(v);
        safeState = false;
    } else {
        sendAck(f.seq, false, "unsupported");
        return;
    }
    sendAck(f.seq, true);
}

void setup()
{
    Serial.begin(115200);          // USB debug, independent of the link
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    Serial.println("[comms] controller boot: UART1 D0/D1 @115200");
    sensors_begin();
    control_begin();
    control_allOff();
    lastRxMs = millis();
}

void loop()
{
    const unsigned long now = millis();

    while (LINK.available())
        if (parser.push((char)LINK.read(), now, frame) && frame.error == nullptr) {
            lastRxMs = now;
            if (frame.type == 'C') handleCommand(frame);
            else if (frame.type == 'H') handleHeartbeat(frame, now);  // no reply: arrival refreshed lastRxMs
        }

    if (parser.tick(now, frame) && frame.error) { /* counted, nothing else to do */ }

    if (now - lastTelemetry >= TELEMETRY_MS) { lastTelemetry = now; sendTelemetry(); }
    if (now - lastHeartbeat >= HEARTBEAT_MS) { lastHeartbeat = now; send('H'); }

    // failsafe: five seconds of silence from the bridge and the reactor stops
    if (!safeState && (now - lastRxMs) > 5000) {
        control_allOff();
        safeState = true;
    }

    // Periodic USB liveness line: proves the app is running and shows link health at the bench.
    // It never touches the link, so it cannot disturb the protocol under test.
    if (now - lastDiag >= 2000) {
        lastDiag = now;
        Serial.printf("[comms] alive %lus, tx=%lu, rx age %lums, safe=%d, rx ok/crc/len/timeout=%u/%u/%u/%u\n",
                      now / 1000, txFrames, now - lastRxMs, safeState ? 1 : 0,
                      parser.ok(), parser.crc(), parser.lenErr(), parser.timeouts());
    }

    // Local feedback loops. Non-blocking: each one gates on its own interval and returns.
    control_tick();
}

// ============================ hooks for the subsystem leads ============================
// Called once on each uplink change, with the length of the outage just ended (0 when going down).
void  cloud_changed(bool /*up*/, unsigned long /*outageMs*/) { /* TODO: policy decision, PROTOCOL.md §4 */ }

// ------------------------------------------------------------------ stirring
// Ported from physical_subsytem/stirring_control.ino (Nevir's sketch) on 7 Dec 2026, so the loop
// runs inside the controller firmware instead of a sketch that talks text over USB.
// Re-synced 8 Dec 2026 with his Nano ESP32 rewrite: integer-only ISR behind a portMUX critical
// section (float in an ISR is a coprocessor-exception risk on this core), a 7-pulse sliding window
// instead of a per-interval inference, and 10-bit LEDC PWM at 20 kHz instead of 8-bit analogWrite.
// His constants and his PI design; the additions are the interval guard and the shared hooks.
// Pins per physical_subsytem/PIN-ALLOCATION.md: D10 = MOSFET gate, D2 = hall sensor.
// Board labels, not bare numbers: with the IDE's "By GPIO number" pin mode a bare 10 means GPIO10,
// which is not the D10 header pin. D10/D2 resolve correctly in both pin-numbering modes.
static const int STIR_PWM_PIN  = D10;  // printed D10, GPIO21
static const int STIR_HALL_PIN = D2;   // printed D2,  GPIO5

static const float STIR_PULSES_PER_REV = 70.0f;
static const float STIR_KV             = 250.0f;   // rpm per volt
static const float STIR_T              = 0.15f;    // motor + load time constant, s
static const float STIR_SUPPLY_V       = 5.0f;
static const float STIR_RPM_MAX        = 1500.0f;  // protocol ceiling: 500-1500 per the brief

// What the drive can actually reach: a DC motor's no-load speed is Kv x rail, so 250 rpm/V x 5 V
// = 1250 rpm at 100 % duty. A 1500 rpm setpoint therefore sat pinned at full duty and never
// arrived, while the protocol still accepted it. Commands above this stay legal (the specified
// range is 500-1500) but the setpoint is clamped here, so the loop settles instead of hunting at
// saturation and telemetry reports the target it is really chasing.
//
// The Kv above is a datasheet figure, not a measurement. Bench-measure the motor's top speed and
// put the measured number here; if the drive is fed from a different rail, STIR_SUPPLY_V above
// carries that too and this follows it.
static const float STIR_RPM_DRIVE_MAX  = STIR_KV * STIR_SUPPLY_V;   // 1250 rpm at 5 V

static const float STIR_WN   = 1.0f / STIR_T;                       // 'Fast' design
static const float STIR_WO   = 1.0f / STIR_T;
static const float STIR_KP   = (2.0f * 1.0f * STIR_WN / STIR_WO - 1.0f) / STIR_KV;
static const float STIR_KI   = (STIR_WN * STIR_WN) / (STIR_KV * STIR_WO);
static const float STIR_HZ_TO_RPM = 60.0f / STIR_PULSES_PER_REV;

// Reject pulses closer together than the period of STIR_RPM_MAX: faster than the motor can turn
// is electrical noise, not speed.
static const unsigned long STIR_MIN_PULSE_US =
    (unsigned long)(60000000.0f / (STIR_RPM_MAX * STIR_PULSES_PER_REV));
static const unsigned long STIR_STALL_US = 100000;   // 0.1 s with no pulse -> 0 rpm
static const unsigned long STIR_LOOP_US  = 10000;    // 10 ms PI period (100 Hz)

// PWM: 20 kHz, 10-bit (0..1023) on the LEDC peripheral, as in Nevir's Nano ESP32 rewrite. 8-bit
// analogWrite ran at an audible ~1 kHz and quantised the loop to ~5 rpm per step.
static const uint32_t STIR_PWM_FREQ_HZ = 20000;
static const uint8_t  STIR_PWM_BITS    = 10;
static const int      STIR_PWM_MAX     = (1 << STIR_PWM_BITS) - 1;   // 1023
static const uint8_t  STIR_PWM_CHANNEL = 0;   // only consulted by core 2.x

// 7 pulses = one motor-shaft revolution ahead of the 10:1 gearbox, so the window averages over a
// whole shaft turn instead of inferring speed from a single interval.
static const uint8_t STIR_AVG_WINDOW = 7;

// Shared with the ISR. Integer-only behind stirMux: floating point inside an ISR is a
// coprocessor-exception risk on this core, which is why Nevir's rewrite moved it all to integers.
static portMUX_TYPE   stirMux = portMUX_INITIALIZER_UNLOCKED;
static volatile unsigned long stirPulseTimesUs[STIR_AVG_WINDOW + 1] = {0};
static volatile uint8_t       stirValidIntervals = 0;   // 0..STIR_AVG_WINDOW
static volatile bool          stirHasFirstPulse  = false;
static volatile unsigned long stirLastPulseUs    = 0;
static volatile unsigned long stirWindowUs       = 0;

static float         stirTargetRpm   = 0.0f;
static float         stirMeasuredRpm = 0.0f;
static float         stirIntegral    = 0.0f;
static unsigned long stirLastLoopUs  = 0;

// Duty write that works on both core 2.x and 3.x: 3.x keys ledcWrite on the pin, 2.x on the channel.
static void stirWritePwm(int duty)
{
    duty = constrain(duty, 0, STIR_PWM_MAX);
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcWrite(STIR_PWM_PIN, (uint32_t)duty);
#else
    ledcWrite(STIR_PWM_CHANNEL, (uint32_t)duty);
#endif
}

static void IRAM_ATTR stirPulseIsr()   // IRAM: runs even while flash cache is disabled
{
    const unsigned long nowUs = micros();

    portENTER_CRITICAL_ISR(&stirMux);
    if (!stirHasFirstPulse) {
        stirPulseTimesUs[0] = nowUs;
        stirLastPulseUs     = nowUs;
        stirHasFirstPulse   = true;
        stirValidIntervals  = 0;
        stirWindowUs        = 0;
    } else {
        const unsigned long dtUs = nowUs - stirPulseTimesUs[0];
        if (dtUs > STIR_MIN_PULSE_US) {          // faster than the motor can turn = electrical noise
            for (int i = STIR_AVG_WINDOW; i > 0; i--) stirPulseTimesUs[i] = stirPulseTimesUs[i - 1];
            stirPulseTimesUs[0] = nowUs;
            stirLastPulseUs     = nowUs;
            if (stirValidIntervals < STIR_AVG_WINDOW) stirValidIntervals++;
            stirWindowUs = stirPulseTimesUs[0] - stirPulseTimesUs[stirValidIntervals];
        }
    }
    portEXIT_CRITICAL_ISR(&stirMux);
}

static void stirUpdateMeasured(unsigned long nowUs)
{
    unsigned long lastPulse, windowUs;
    uint8_t       intervals;

    portENTER_CRITICAL(&stirMux);
    lastPulse  = stirLastPulseUs;
    windowUs   = stirWindowUs;
    intervals  = stirValidIntervals;
    portEXIT_CRITICAL(&stirMux);

    if (nowUs - lastPulse > STIR_STALL_US) {
        portENTER_CRITICAL(&stirMux);
        if (nowUs - stirLastPulseUs > STIR_STALL_US) {
            stirHasFirstPulse  = false;
            stirValidIntervals = 0;
            stirWindowUs       = 0;
        }
        portEXIT_CRITICAL(&stirMux);
        stirMeasuredRpm = 0.0f;
    } else if (intervals > 0 && windowUs > 0) {
        const float freqHz = (1000000.0f * (float)intervals) / (float)windowUs;
        stirMeasuredRpm    = freqHz * STIR_HZ_TO_RPM;
    } else {
        stirMeasuredRpm = 0.0f;
    }
}

// Runs the PI loop at 100 Hz. Returns immediately when the interval has not elapsed, so it never
// holds the link polling in loop().
static void stirTick()
{
    const unsigned long nowUs     = micros();
    const unsigned long elapsedUs = nowUs - stirLastLoopUs;
    if (elapsedUs < STIR_LOOP_US) return;
    stirLastLoopUs = nowUs;
    const float dt = elapsedUs * 1e-6f;

    stirUpdateMeasured(nowUs);

    if (stirTargetRpm <= 0.0f) {
        stirIntegral = 0.0f;
        stirWritePwm(0);
        return;
    }

    const float error = stirTargetRpm - stirMeasuredRpm;
    stirIntegral += STIR_KI * error * dt;
    stirIntegral = constrain(stirIntegral, 0.0f, STIR_SUPPLY_V);   // anti-windup

    float volts = STIR_KP * error + stirIntegral;
    volts = constrain(volts, 0.0f, STIR_SUPPLY_V);

    int duty = (int)(((volts / STIR_SUPPLY_V) * (float)STIR_PWM_MAX) + 0.5f);
    stirWritePwm(duty);
}

// ------------------------------------------------------------------ heating
// Ported from physical_subsytem/heater_local/heater_local.ino (the ESP32-WROVER test sketch): same
// divider, the same fitted thermistor constants, 8.5 V-effective duty and +/-0.5 C on/off control.
// The pins are new: GPIO26/GPIO32 do not exist on the Nano ESP32 (see PIN-ALLOCATION.md).
//
// Heater-on error: on the bench the reading was ~2.2 C low with the heater on (24.52 C against a
// thermometer at 26.7 C) and accurate with it off. The heater's ~4 A return current shares ground
// wiring with the thermistor and lifts the bottom of the divider above the ESP32's ground; ~80 mV
// on the ADC is ~2 C. It is a steady offset, so averaging cannot remove it. plantSample() therefore
// cuts the heater for the few ms of each reading (~4 % of its power). The pH probe shares the same
// ground, so it is sampled inside the same pause. The real fix is wiring: heater return straight to
// the 12 V supply's negative, sensor grounds straight to a Nano GND pin.
static const int   HEAT_PIN       = D6;      // -> 100 ohm -> IRLB8748 gate (10k gate -> GND)
static const int   THERM_PIN      = A1;      // 10k from 3V3 to A1, 10k NTC from A1 to GND (ADC1)
static const float THERM_R_FIXED  = 10000.0f;   // measured fixed resistor
static const float THERM_VCC      = 3.30f;      // measured on the WROVER: re-measure the Nano's 3V3
static const float THERM_R0       = 10946.0f;   // 4-point fit 15.0 / 25.6 / 30.7 / 35.4 C,
static const float THERM_BETA     = 3959.0f;    // max error 0.34 C
static const float THERM_T0K      = 25.0f + 273.15f;
static const int   THERM_SAMPLES  = 64;

static const int   HEAT_ON_DUTY   = 513;     // 8.5 V effective from 12 V: (8.5/12)^2 x 1023, ~24 W
static const float HEAT_HYST      = 0.5f;    // +/- C around the setpoint
static const float HEAT_CUT_MIN   = 5.0f;    // latching cut-out, independent of the link: the
static const float HEAT_CUT_MAX   = 38.0f;   // over-temperature guard PROTOCOL.md section 4 asks for
static const uint8_t HEAT_PWM_CHANNEL = 2;   // only consulted by core 2.x; stirring has channel 0
static const unsigned int  HEAT_SETTLE_US = 500;   // heater current gone before the ADC reads
static const unsigned long PLANT_SAMPLE_MS = 100;

static float heatTarget  = NAN;
static bool  heatEnabled = false;   // armed by a heat command, cleared by all_off or the cut-out
static bool  heatOutput  = false;   // what the gate is actually doing
static float tempC       = NAN;
static float thermV      = NAN;

static void heatWritePwm(int duty)
{
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcWrite(HEAT_PIN, (uint32_t)duty);
#else
    ledcWrite(HEAT_PWM_CHANNEL, (uint32_t)duty);
#endif
}

static void heatSet(bool on)
{
    if (on != heatOutput) {
        heatOutput = on;
        heatWritePwm(on ? HEAT_ON_DUTY : 0);
    }
}

// ------------------------------------------------------------------ pH
// Ported from physical_subsytem/PH sensor.ino (SEN0161, Uno). Same calibration line, same
// trimmed-mean window, same 500 ms dose then 10 s mixing. Changes for this board:
//  - voltage from analogReadMilliVolts() (calibrated, 3.3 V ADC) instead of analogRead x 5 / 1024;
//  - sampled in bursts inside the heater pause (see heating) instead of every 3 ms;
//  - the target comes from the dashboard (act=ph_cal / act=ph, 3.0-7.0) instead of a fixed 5.00,
//    and receiving one is the master switch ON; all_off and the failsafe are OFF.
// The calibration line was fitted on the Uno, whose 5 V reference was assumed exact. At 14.27 pH/V
// a 10 mV ADC difference is 0.14 pH, so re-check it against pH 4 and 7 buffers on this board.
// SEN0161 runs from 5 V; its output stays under ~2.5 V across pH 0-14, but never feed the Nano's
// 3.3 V-only pins from a probe board that can swing to 5 V.
static const int   PH_PIN         = A0;
static const int   PH_ACID_PIN    = D9;
static const int   PH_ALKALI_PIN  = D8;      // pH code says D8; PIN-ALLOCATION.md had proposed D5
static const float PH_SLOPE       = 14.2749f;  // pH = slope x V + offset
static const float PH_OFFSET      = -20.5030f;
static const float PH_TOL         = 0.20f;     // dead band either side of the target
static const unsigned long PH_PUMP_MS    = 500;
static const unsigned long PH_MIX_MS     = 10000;
static const unsigned long PH_RECHECK_MS = 1000;
static const int   PH_WINDOW      = 40;
static const int   PH_PER_SAMPLE  = 8;         // 8 per 100 ms burst: window refreshes every 0.5 s

static uint16_t      phMv[PH_WINDOW] = {0};
static int           phIdx = 0, phCount = 0;
static float         phV = NAN, phValue = NAN, phTarget = NAN;
static bool          phEnabled = false, phPumpOn = false;
static unsigned long phPumpStart = 0, phNextControl = 0;

static void phStopPumps()
{
    digitalWrite(PH_ACID_PIN, LOW);
    digitalWrite(PH_ALKALI_PIN, LOW);
    phPumpOn = false;
}

// Mean of the window without its single lowest and highest sample (the pH code's avergearray).
static float phTrimmedMeanMv()
{
    uint32_t sum = 0;
    uint16_t lo = 0xFFFF, hi = 0;
    for (int i = 0; i < phCount; i++) {
        sum += phMv[i];
        if (phMv[i] < lo) lo = phMv[i];
        if (phMv[i] > hi) hi = phMv[i];
    }
    if (phCount < 5) return (float)sum / phCount;
    return (float)(sum - lo - hi) / (phCount - 2);
}

// ------------------------------------------------------------------ shared sampling
// Every 100 ms: heater off, both analogue sensors read, heater back as it was.
static void plantSample()
{
    const bool wasOn = heatOutput;
    if (wasOn) { heatWritePwm(0); delayMicroseconds(HEAT_SETTLE_US); }

    uint32_t thermSum = 0;
    for (int i = 0; i < THERM_SAMPLES; i++) thermSum += analogReadMilliVolts(THERM_PIN);
    for (int i = 0; i < PH_PER_SAMPLE; i++) {
        phMv[phIdx] = (uint16_t)analogReadMilliVolts(PH_PIN);
        phIdx = (phIdx + 1) % PH_WINDOW;
        if (phCount < PH_WINDOW) phCount++;
    }

    if (wasOn) heatWritePwm(HEAT_ON_DUTY);

    thermV = thermSum / (THERM_SAMPLES * 1000.0f);
    if (thermV < 0.10f || thermV > 3.00f) {
        tempC = NAN;                                   // open/short, or outside the reliable ADC range
    } else {
        const float rth = THERM_R_FIXED * thermV / (THERM_VCC - thermV);   // NTC on the GND side
        tempC = 1.0f / (1.0f / THERM_T0K + logf(rth / THERM_R0) / THERM_BETA) - 273.15f;
    }

    if (phCount == PH_WINDOW) {
        phV = phTrimmedMeanMv() / 1000.0f;
        phValue = (phV < 0.10f || phV > 3.00f) ? NAN : PH_SLOPE * phV + PH_OFFSET;
    }
}

static void heatTick()
{
    if (heatEnabled && (isnan(tempC) || tempC < HEAT_CUT_MIN || tempC > HEAT_CUT_MAX)) {
        heatEnabled = false;                            // latched until the next heat command
        Serial.printf("[heat] CUT-OUT: T=%.2f C (v=%.3f V), heater off until the next heat command\n",
                      tempC, thermV);
    }

    bool want = heatOutput;
    if (tempC < heatTarget - HEAT_HYST) want = true;
    if (tempC > heatTarget + HEAT_HYST) want = false;
    if (!heatEnabled || isnan(tempC)) want = false;
    heatSet(want);
}

static void phTick(unsigned long now)
{
    if (!phEnabled) { if (phPumpOn) phStopPumps(); return; }

    if (phPumpOn && now - phPumpStart >= PH_PUMP_MS) {
        phStopPumps();
        phNextControl = now + PH_MIX_MS;
        Serial.println("[ph] pump off, mixing");
    }
    if (phPumpOn || isnan(phValue) || (long)(now - phNextControl) < 0) return;

    if (phValue < phTarget - PH_TOL) {                  // too acidic: add alkali
        digitalWrite(PH_ALKALI_PIN, HIGH);
        phPumpOn = true; phPumpStart = now;
        Serial.printf("[ph] pH %.2f < %.2f: alkali pump on\n", phValue, phTarget - PH_TOL);
    } else if (phValue > phTarget + PH_TOL) {           // too alkaline: add acid
        digitalWrite(PH_ACID_PIN, HIGH);
        phPumpOn = true; phPumpStart = now;
        Serial.printf("[ph] pH %.2f > %.2f: acid pump on\n", phValue, phTarget + PH_TOL);
    } else {
        phNextControl = now + PH_RECHECK_MS;
    }
}

// Called once per loop(). Every part gates on its own interval and returns, so the link is never held.
static unsigned long plantLastMs = 0, plantDiagMs = 0;

void control_tick()
{
    stirTick();

    const unsigned long now = millis();
    if (now - plantLastMs >= PLANT_SAMPLE_MS) {
        plantLastMs = now;
        plantSample();
        heatTick();
    }
    phTick(now);

    // USB bench line: raw voltages next to each reading, so calibration can be checked live.
    if (now - plantDiagMs >= 2000) {
        plantDiagMs = now;
        Serial.printf("[plant] T=%.2f (%.3f V) sp=%.1f heat=%d | pH=%.2f (%.3f V) sp=%.1f acid=%d alk=%d"
                      " | rpm=%.0f sp=%.0f\n",
                      tempC, thermV, control_heatSetpoint(), heatOutput ? 1 : 0,
                      phValue, phV, phEnabled ? phTarget : NAN,
                      digitalRead(PH_ACID_PIN), digitalRead(PH_ALKALI_PIN),
                      stirMeasuredRpm, stirTargetRpm);
    }
}

// ------------------------------------------------------------------ hooks
void  sensors_begin()
{
    pinMode(STIR_HALL_PIN, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(STIR_HALL_PIN), stirPulseIsr, RISING);

    analogReadResolution(12);
    analogSetPinAttenuation(THERM_PIN, ADC_11db);
    analogSetPinAttenuation(PH_PIN, ADC_11db);
}
float sensors_tempC()                            { return tempC; }
float sensors_pH()                               { return phValue; }
float sensors_rpm()                              { return stirMeasuredRpm; }

void  control_begin()
{
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcAttach(STIR_PWM_PIN, STIR_PWM_FREQ_HZ, STIR_PWM_BITS);
    ledcAttach(HEAT_PIN, STIR_PWM_FREQ_HZ, STIR_PWM_BITS);
#else
    ledcSetup(STIR_PWM_CHANNEL, STIR_PWM_FREQ_HZ, STIR_PWM_BITS);
    ledcAttachPin(STIR_PWM_PIN, STIR_PWM_CHANNEL);
    ledcSetup(HEAT_PWM_CHANNEL, STIR_PWM_FREQ_HZ, STIR_PWM_BITS);   // 20 kHz, 10-bit, as the test sketch
    ledcAttachPin(HEAT_PIN, HEAT_PWM_CHANNEL);
#endif
    stirWritePwm(0);
    heatWritePwm(0);

    pinMode(PH_ACID_PIN, OUTPUT);
    pinMode(PH_ALKALI_PIN, OUTPUT);
    phStopPumps();

    const unsigned long nowUs = micros();
    portENTER_CRITICAL(&stirMux);
    stirLastPulseUs   = nowUs;
    stirHasFirstPulse = false;
    stirValidIntervals = 0;
    stirWindowUs      = 0;
    portEXIT_CRITICAL(&stirMux);

    stirLastLoopUs = nowUs;
}
void  control_allOff()
{
    stirTargetRpm = 0.0f;
    stirIntegral  = 0.0f;
    portENTER_CRITICAL(&stirMux);
    stirHasFirstPulse  = false;
    stirValidIntervals = 0;
    stirWindowUs       = 0;
    portEXIT_CRITICAL(&stirMux);
    stirWritePwm(0);

    heatEnabled = false;
    heatOutput  = false;
    heatWritePwm(0);

    phEnabled = false;
    phStopPumps();
}
void  control_setHeat(float celsius)
{
    heatTarget  = celsius;
    heatEnabled = true;        // also re-arms after a cut-out, like typing "on" in the test sketch
}
void  control_setStir(float rpm)
{
    if (rpm > STIR_RPM_DRIVE_MAX) {
        // Accepted by the protocol, unreachable by the drive — say so rather than let the
        // operator infer a broken loop from a setpoint that never arrives.
        Serial.printf("[stir] %.0f rpm requested, drive ceiling is %.0f rpm\n",
                      rpm, STIR_RPM_DRIVE_MAX);
    }
    stirTargetRpm = constrain(rpm, 0.0f, STIR_RPM_DRIVE_MAX);
}
void  control_setPH(float ph)
{
    if (!phEnabled) phNextControl = millis() + PH_MIX_MS;   // fresh mixing delay, as the "ON" command
    phTarget  = ph;
    phEnabled = true;
}
float control_heatSetpoint()                      { return heatEnabled ? heatTarget : NAN; }
float control_stirSetpoint()                      { return stirTargetRpm; }
bool  control_heatOn()                            { return heatOutput; }
bool  control_stirOn()                            { return stirTargetRpm > 0.0f; }
