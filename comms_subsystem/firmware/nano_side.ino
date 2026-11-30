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

    // TODO (heating / stirring / pH leads): run the local feedback loops here.
    // They must not block — the link is polled by this loop.
}

// ============================ hooks for the subsystem leads ============================
// Called once on each uplink change, with the length of the outage just ended (0 when going down).
void  cloud_changed(bool /*up*/, unsigned long /*outageMs*/) { /* TODO: policy decision, PROTOCOL.md §4 */ }


void  sensors_begin()                            { /* TODO: probe pins */ }
float sensors_tempC()                            { return NAN; }
float sensors_pH()                               { return NAN; }
float sensors_rpm()                              { return NAN; }

void  control_begin()                            { /* TODO: pinMode, PWM setup */ }
void  control_allOff()                           { /* TODO: heater LOW, stirrer 0 */ }
void  control_setHeat(float celsius)             { /* TODO: set PI setpoint */ }
void  control_setStir(float rpm)                 { /* TODO: set duty via PI or PWM */ }
void  control_startPHCalibration(float buffer)   { /* TODO */ }
float control_heatSetpoint()                     { return NAN; }
float control_stirSetpoint()                     { return 0; }
bool  control_heatOn()                           { return false; }
bool  control_stirOn()                           { return false; }
