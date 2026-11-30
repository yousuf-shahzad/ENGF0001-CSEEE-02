// devkit_bridge.ino — Challenge 2, ESP32 DevKitC bridge: UART ↔ MQTT.
//
//   Controller Nano ESP32 ──UART (Serial1, D0/D1)──▶ this board ──MQTT──▶ broker ──▶ dashboard
//
// This file owns: the UART side of the link (parse T/H, send C with retry), and the
// translation to/from MQTT. It does NOT own the broker, the dashboard or storage.
// SANITIZED HANDOVER COPY — fill WIFI_SSID, WIFI_PASS and MQTT_HOST yourself.
// The topic names are the seam described in PROTOCOL.md §6.

#include <WiFi.h>
#include <PubSubClient.h>
#include <math.h>        // isfinite(), used to decide number vs null in telemetry JSON
#include "comms_protocol.h"

// ------------------------------------------------------------------------ config
static const char* WIFI_SSID = "YOUR_WIFI_SSID";          // see the eduroam example sketch from Moodle
//static const char* WIFI_USER = "YOUR_UCL_ID@ucl.ac.uk"; // EAP identity for eduroam
static const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";                  // fill on the bench, never commit
static const char* MQTT_HOST = "YOUR_BROKER_IP";       // local bench broker on this laptop (Podman)
static const uint16_t MQTT_PORT = 1883;

static const char* TOPIC_TELEMETRY = "bioreactor/cseee02/telemetry";
static const char* TOPIC_COMMAND   = "bioreactor/cseee02/cmd";
static const char* TOPIC_STATUS    = "bioreactor/cseee02/status";

// Bridge board is a Nano ESP32 too — but the core does NOT bind Serial1 to D0/D1 by itself.
#define LINK Serial1
const unsigned long LINK_BAUD = 115200;
const int LINK_RX = 0;    // pin printed RX0 on these boards (native GPIO0)
const int LINK_TX = 1;    // pin printed TX1 on these boards (native GPIO1)

using namespace comms;

WiFiClient   net;
PubSubClient mqtt(net);
static Parser      parser;
static Frame       frame;
static uint8_t     txSeq = 0;

struct Pending {
    bool    active = false;
    uint8_t seq = 0;
    char    act[16] = {0};
    float   val = 0;
    uint8_t attempts = 0;
    unsigned long sentAt = 0;
} pending_;

static unsigned long lastRxMs = 0, lastHeartbeat = 0, lastMqttTry = 0;
static unsigned long lastWifiDiag = 0;    // periodic USB report so WiFi state is observable
static bool linkUp = true, mqttUp = false;

// --------------------------------------------------------------- helpers
static void publishStatus(const char* link, const char* err)
{
    char buf[96];
    snprintf(buf, sizeof(buf), "{\"link\":\"%s\",\"last_error\":\"%s\"}", link, err ? err : "");
    mqtt.publish(TOPIC_STATUS, buf, true);          // retained: the dashboard reads it on connect
}

static void sendCommand(const char* act, float val)
{
    char payload[40];
    snprintf(payload, sizeof(payload), "act=%s,val=%.2f", act, val);
    pending_.active   = true;
    pending_.attempts = 1;
    pending_.val      = val;
    strncpy(pending_.act, act, sizeof(pending_.act) - 1);

    char out[MAX_FRAME + 1];
    if (!build(out, sizeof(out), 'C', pending_.seq = txSeq++, payload)) {
        pending_.active = false;
        return;
    }
    LINK.print(out);
    pending_.sentAt = millis();
}

// Translate `key=value,key=value` into real JSON: quote the keys, keep finite numbers as
// numbers, and emit `null` for values that are not numbers (e.g. a sensor stub returning nan).
// The old '=' → ':' shortcut produced unquoted keys and bare `nan`, which is not valid JSON
// and the dashboard would reject. Bounded writes, no heap allocation, no broker dependency.
static void publishTelemetry(const Frame& f)
{
    if (!mqtt.connected()) return;                 // broker down must not stall the UART
    char buf[256];
    int n = snprintf(buf, sizeof(buf), "{\"seq\":%u,\"ts\":%lu", (unsigned)f.seq, millis());

    const char* p = f.payload;
    while (*p && n < (int)sizeof(buf) - 32) {
        const char* comma = strchr(p, ',');
        size_t seg = comma ? (size_t)(comma - p) : strlen(p);
        const char* eq = (const char*)memchr(p, '=', seg);
        if (eq && eq > p) {
            char key[24];
            size_t klen = (size_t)(eq - p);
            if (klen >= sizeof(key)) klen = sizeof(key) - 1;
            memcpy(key, p, klen);
            key[klen] = '\0';

            char value[32];
            size_t vlen = seg - klen - 1;
            if (vlen >= sizeof(value)) vlen = sizeof(value) - 1;
            memcpy(value, eq + 1, vlen);
            value[vlen] = '\0';

            char* end = nullptr;
            float num = strtof(value, &end);
            bool numeric = end && *end == '\0' && isfinite(num);
            n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                          numeric ? ",\"%s\":%s" : ",\"%s\":null", key, value);
        }
        if (!comma) break;
        p = comma + 1;
    }
    snprintf(buf + n, sizeof(buf) - (size_t)n, "}");
    mqtt.publish(TOPIC_TELEMETRY, buf);
}

// Dashboard sends {"act":"heat","val":33.0}; pull the two values out without a JSON lib.
static bool parseCommandJson(const char* json, char* act, size_t actsz, float* val)
{
    const char* a = strstr(json, "\"act\"");
    const char* v = strstr(json, "\"val\"");
    if (!a) return false;
    a = strchr(a, ':');
    if (!a) return false;
    ++a;
    while (*a == ' ' || *a == '"') ++a;
    size_t i = 0;
    while (*a && *a != '"' && *a != ',' && *a != '}' && i + 1 < actsz) act[i++] = *a++;
    act[i] = '\0';
    *val = 0;
    if (v) {
        v = strchr(v, ':');
        if (v) *val = atof(v + 1);
    }
    return i > 0;
}

static void onMqttMessage(char* topic, byte* payload, unsigned int len)
{
    if (strncmp(topic, TOPIC_COMMAND, strlen(TOPIC_COMMAND)) != 0) return;
    char json[160];
    const unsigned int n = len < sizeof(json) - 1 ? len : sizeof(json) - 1;
    memcpy(json, payload, n);
    json[n] = '\0';

    char act[16] = {0};
    float val = 0;
    if (!parseCommandJson(json, act, sizeof(act), &val)) { publishStatus("up", "bad_json"); return; }
    if (pending_.active) { publishStatus("busy", "previous_cmd_pending"); return; }
    sendCommand(act, val);
}

// --------------------------------------------------------------- setup / loop
void setup()
{
    Serial.begin(115200);            // this board's own debug
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);   // D0/D1 must be bound explicitly

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);            // eduroam needs the EAP call, see the Moodle sketch
    mqtt.setServer(MQTT_HOST, MQTT_PORT);
    mqtt.setCallback(onMqttMessage);
    mqtt.setBufferSize(384);                     // headroom over PubSubClient's 256 default
    lastRxMs = millis();
}

void loop()
{
    const unsigned long now = millis();

    // ---- UART side
    while (LINK.available())
        if (parser.push((char)LINK.read(), now, frame) && frame.error == nullptr) {
            lastRxMs = now;
            if (!linkUp) { linkUp = true; if (mqtt.connected()) publishStatus("up", ""); }
            if (frame.type == 'T') publishTelemetry(frame);
            if (frame.type == 'A' && pending_.active && frame.seq == pending_.seq) {
                if (hasFlag(frame, "ok")) {
                    pending_.active = false;
                } else {
                    char err[16] = {0};
                    getValue(frame, "err", err, sizeof(err));
                    pending_.active = false;         // deliberate rejection: never retry
                    if (mqtt.connected()) publishStatus("up", err[0] ? err : "rejected");
                }
            }
        }
    if (parser.tick(now, frame) && frame.error) { /* counted */ }

    // ---- command retry, then give up loudly
    if (pending_.active && now - pending_.sentAt > ACK_TIMEOUT_MS) {
        if (pending_.attempts < 3) {
            char payload[40];
            snprintf(payload, sizeof(payload), "act=%s,val=%.2f", pending_.act, pending_.val);
            char out[MAX_FRAME + 1];
            if (build(out, sizeof(out), 'C', pending_.seq, payload)) {
                LINK.print(out);
                pending_.sentAt = millis();
                pending_.attempts++;
            }
        } else {
            pending_.active = false;
            if (mqtt.connected()) publishStatus("up", "no_ack");
        }
    }

    // ---- link watchdog
    if (now - lastHeartbeat >= HEARTBEAT_MS) {
        lastHeartbeat = now;
        // The heartbeat reports two different things: the UART is alive (the frame arriving at all)
        // and whether this board currently has a broker. The controller is then able to tell "the
        // wire died" apart from "the cloud died", which the two-alarm policy in PROTOCOL.md §4 needs.
        char hpayload[16];
        snprintf(hpayload, sizeof(hpayload), "cloud=%d", mqtt.connected() ? 1 : 0);
        char out[MAX_FRAME + 1];
        if (build(out, sizeof(out), 'H', txSeq++, hpayload)) LINK.print(out);
        if (now - lastRxMs > 3000 && linkUp) {
            linkUp = false;
            if (mqtt.connected()) publishStatus("down", "no_heartbeat");
            sendCommand("all_off", 0);               // best effort; the Nano self-failsafes too
        }
    }

    // ---- MQTT: reconnect at most every 2 s so a dead broker cannot stall the loop
    if (!mqtt.connected() && now - lastMqttTry > 2000) {
        lastMqttTry = now;
        char clientId[24];
        snprintf(clientId, sizeof(clientId), "cseee02-bridge");
        if (mqtt.connect(clientId, TOPIC_STATUS, 0, true, "{\"link\":\"down\",\"reason\":\"bridge_offline\"}")) {
            mqtt.subscribe(TOPIC_COMMAND);
            publishStatus(linkUp ? "up" : "down", "");
            mqttUp = true;
        } else {
            mqttUp = false;
        }
    }
    if (mqtt.connected()) mqtt.loop();

    if (now - lastWifiDiag >= 5000) {
        lastWifiDiag = now;
        Serial.printf("[wifi] status=%d ip=%s mqtt=%d mqttHost=%s\n",
                      (int)WiFi.status(), WiFi.localIP().toString().c_str(),
                      mqtt.connected() ? 1 : 0, MQTT_HOST);
    }

    // TODO (dashboard lead): nothing to do here — storage and the UI read the broker.
    // If the Nano should survive a 60 s broker outage, add a ring buffer before publish.
}
