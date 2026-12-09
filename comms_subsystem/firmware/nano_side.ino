// nano_side.ino — Challenge 2, Nano ESP32 local controller.
//
// Architecture (team block diagram):
//   Sensors/Interfaces ─▶ Nano ESP32 (this board) ─▶ Drivers/Actuators ─▶ Bioreactor
//                          │ UART (Serial1, D0/D1)
//                          ▼
//                     ESP32 Bridge (DevKitC) ─▶ MQTT
//
// This file owns: telemetry every 500 ms, command handling + ack, heartbeat, failsafe.
// The subsystem leads fill in the control_* / sensors_* hooks at the bottom.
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
void  control_startPHCalibration(float bufferValue);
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
    } else if (strcmp(act, "ph_cal") == 0) {
        if (v != 4.00f && v != 7.00f && v != 10.00f) { sendAck(f.seq, false, "range"); return; }
        control_startPHCalibration(v);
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
void control_tick()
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



void  sensors_begin()
{
    pinMode(STIR_HALL_PIN, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(STIR_HALL_PIN), stirPulseIsr, RISING);
}
float sensors_tempC()                            { return NAN;   /* heating lead */ }
float sensors_pH()                               { return NAN;   /* pH lead */ }
float sensors_rpm()                              { return stirMeasuredRpm; }

void  control_begin()
{
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcAttach(STIR_PWM_PIN, STIR_PWM_FREQ_HZ, STIR_PWM_BITS);
#else
    ledcSetup(STIR_PWM_CHANNEL, STIR_PWM_FREQ_HZ, STIR_PWM_BITS);
    ledcAttachPin(STIR_PWM_PIN, STIR_PWM_CHANNEL);
#endif
    stirWritePwm(0);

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
    // Heater output is not assigned yet (no heater code is committed and no pin is allocated):
    // drive it LOW here once Leonardo/David name the pin, in the same place, so the failsafe
    // keeps de-energising both actuators.
}
void  control_setHeat(float /*celsius*/)          { /* heating lead */ }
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
void  control_startPHCalibration(float /*buffer*/){ /* pH lead */ }
float control_heatSetpoint()                      { return NAN; }
float control_stirSetpoint()                      { return stirTargetRpm; }
bool  control_heatOn()                            { return false; }
bool  control_stirOn()                            { return stirTargetRpm > 0.0f; }
