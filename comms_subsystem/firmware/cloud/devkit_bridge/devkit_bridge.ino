// devkit_bridge.ino — CLOUD BUILD: Nano ESP32 bridge, UART <-> MQTT over TLS.
//
//   Controller Nano ESP32 --UART (RX0/TX1)--> this board --MQTT/TLS--> EMQX Serverless
//
// This is the bench sketch (../../devkit_bridge.ino) with the four changes the team's
// mqtt/README.md requires, plus two fixes that spec does not mention:
//
//   1. WiFiClient        -> WiFiClientSecure, port 1883 -> 8883, CA pinned with setCACert()
//   2. anonymous         -> username/password ("bridge"), ACL-limited to two publish topics
//   3. NTP clock sync before the first handshake, or mbedTLS rejects the server cert
//   4. credentials out of the sketch and into an untracked secrets.h
//   5. (extra) one status schema instead of three: link is always up|down, detail rides in
//      "reason", and the LWT payload is byte-identical to the documented one
//   6. (extra) client ID is derived from the chip MAC, so a second bridge (or a
//      second person flashing a copy) cannot take this one's session away in a loop
//
// The UART side is unchanged: same frame layer, same retry, same heartbeat, same
// behaviour when the broker is down. Only the network client and the connect call differ.
//
// Build:  arduino-cli compile --fqbn esp32:esp32:nano_nora firmware/cloud/devkit_bridge
// Needs:  secrets.h beside this file (see secrets.h in this folder), PubSubClient 2.8,
//         esp32 core 3.3.12. emqxsl_ca.h is generated from mqtt/emqxsl-ca.crt.

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <time.h>
#include <math.h>        // isfinite(), used to decide number vs null in telemetry JSON

#include "../../comms_protocol.h"   // firmware/comms_protocol.h
#include "emqxsl_ca.h"
#include "secrets.h"
#include "../../wifi_join.h"       // PSK or eduroam, chosen in secrets.h

// ------------------------------------------------------------------------ config
static const char* MQTT_HOST = "sf6fce64.ala.eu-central-1.emqxsl.com";   // EMQX Serverless
static const uint16_t MQTT_PORT = 8883;                                   // MQTT over TLS
static const char* MQTT_USER = SECRET_MQTT_USER;                          // "bridge"
static const char* MQTT_PASS = SECRET_MQTT_PASS;

static const char* TOPIC_TELEMETRY = "bioreactor/cseee02/telemetry";
static const char* TOPIC_COMMAND   = "bioreactor/cseee02/cmd";
static const char* TOPIC_STATUS    = "bioreactor/cseee02/status";

// Documented verbatim in mqtt/README.md. The broker publishes this itself if we vanish.
static const char* LWT_PAYLOAD = "{\"link\":\"down\",\"reason\":\"bridge_offline\"}";

// Certificate validity is checked against this clock, so it must be roughly right
// before the handshake. Anything after 2023 proves NTP answered.
static const time_t CLOCK_FLOOR = 1672531200;

#define LINK Serial1
const unsigned long LINK_BAUD = 115200;
const int LINK_RX = 0;    // pin printed RX0 on these boards (native GPIO0)
const int LINK_TX = 1;    // pin printed TX1 on these boards (native GPIO1)

using namespace comms;

WiFiClientSecure net;         // was WiFiClient on the bench build
PubSubClient     mqtt(net);
static Parser    parser;
static Frame     frame;
static uint8_t   txSeq = 0;

struct Pending {
    bool    active = false;
    uint8_t seq = 0;
    char    act[16] = {0};
    float   val = 0;
    uint8_t attempts = 0;
    unsigned long sentAt = 0;
} pending_;

static unsigned long lastRxMs = 0, lastHeartbeat = 0, lastMqttTry = 0;
static unsigned long lastWifiDiag = 0;
static bool linkUp = true;

// --------------------------------------------------------------- helpers
// One schema on TOPIC_STATUS: link is always "up" or "down" so a dashboard can switch on it,
// and the detail goes in "reason" -- the same key the retained LWT uses. The bench sketch wrote
// "last_error" here and also put "busy" in the link field, which made three shapes on one topic.
static void publishStatus(const char* link, const char* reason)
{
    char buf[96];
    // Both keys always present, so the dashboard never has to branch on a missing field.
    snprintf(buf, sizeof(buf), "{\"link\":\"%s\",\"reason\":\"%s\"}", link, reason ? reason : "");
    mqtt.publish(TOPIC_STATUS, buf, true);          // retained: the dashboard reads it on connect
}

// The link state belongs to the UART side, so a status publish never asserts it on its own.
// Without this, a command that timed out because the wire was dead published {"link":"up",
// "reason":"no_ack"} -- overwriting an honest "down" with a claim that the link was healthy.
static void publishLinkStatus(const char* reason)
{
    publishStatus(linkUp ? "up" : "down", reason);
}

// "cseee02-bridge-A1B2C3" from the chip MAC. The README says the bridge already owns
// cseee02-bridge; a fixed ID means the second device to connect evicts the first, forever.
static void buildClientId(char* out, size_t n)
{
    const uint64_t mac = ESP.getEfuseMac();
    snprintf(out, n, "cseee02-bridge-%06lX", (unsigned long)(mac & 0xFFFFFFULL));
}

static bool clockReady() { return time(nullptr) >= CLOCK_FLOOR; }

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
// numbers, emit `null` for values that are not numbers (e.g. a sensor stub returning nan).
// `ts` is this board's uptime in ms -- the team spec says so, and the logger adds UTC.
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
    while (*a == ' ' || *a == '\"') ++a;
    size_t i = 0;
    while (*a && *a != '\"' && *a != ',' && *a != '}' && i + 1 < actsz) act[i++] = *a++;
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
    if (!parseCommandJson(json, act, sizeof(act), &val)) { publishLinkStatus("bad_json"); return; }
    if (pending_.active) { publishLinkStatus("busy"); return; }   // link stays "up"
    sendCommand(act, val);
}

// --------------------------------------------------------------- setup / loop
void setup()
{
    Serial.begin(115200);            // this board's own debug
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);   // RX0/TX1 must be bound explicitly

    // TLS: pin the root the team committed, and bound every blocking step. The controller
    // safe-states after 5000 ms of silence from this board (nano_side.ino failsafe), so the
    // worst case here is TCP connect (setTimeout) + mbedTLS handshake (setHandshakeTimeout):
    // 2 + 2 = 4 s, leaving a 1 s margin. WiFiClientSecure's defaults (120 s handshake, 15 s
    // socket) would guarantee a false "wire dead" trip on every reconnect attempt.
    net.setCACert(EMQX_CA_PEM);
    net.setHandshakeTimeout(2);      // seconds, mbedTLS handshake
    net.setTimeout(2);               // seconds, TCP connect / read

    WiFi.mode(WIFI_STA);
    wifiAttach();                    // eduroam on campus, PSK at home; same header

    mqtt.setServer(MQTT_HOST, MQTT_PORT);
    mqtt.setCallback(onMqttMessage);
    mqtt.setBufferSize(384);
    mqtt.setKeepAlive(15);           // the broker fires the Will at 1.5x this, ~22 s worst case
    mqtt.setSocketTimeout(2);        // never block the link for the 15 s default

    // Kick NTP but do NOT wait for it: a blocking wait here stalls the heartbeat the
    // controller is timing, which safe-states the heater. The connect gate below skips
    // attempts until the clock is real, and NTP resolves within a few seconds of association.
    configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
    lastRxMs = millis();
}

void loop()
{
    const unsigned long now = millis();

    wifiService(now);                // eduroam drops the session; re-attach without a reflash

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
                    if (mqtt.connected()) publishLinkStatus(err[0] ? err : "rejected");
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
            if (mqtt.connected()) publishLinkStatus("no_ack");
        }
    }

    // ---- link watchdog
    if (now - lastHeartbeat >= HEARTBEAT_MS) {
        lastHeartbeat = now;
        // The heartbeat reports two different things: the UART is alive (the frame arriving at
        // all) and whether this board has a broker, so the controller can tell "the wire died"
        // apart from "the cloud died" (PROTOCOL.md section 4).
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

    // ---- MQTT/TLS: reconnect at most every 5 s so a dead broker cannot stall the loop
    if (!mqtt.connected() && now - lastMqttTry > 5000) {
        lastMqttTry = now;
        if (!clockReady()) {                         // no clock, no valid chain: skip, don't block
            Serial.println("[mqtt] clock not synced yet; skipping connect");
        } else {
            char clientId[32];
            buildClientId(clientId, sizeof(clientId));
            if (mqtt.connect(clientId, MQTT_USER, MQTT_PASS, TOPIC_STATUS, 0, true, LWT_PAYLOAD)) {
                mqtt.subscribe(TOPIC_COMMAND);
                // The link watchdog only publishes at the instant it trips, so if the UART was
                // already dead when the broker came up, this connect publish is the only status the
                // dashboard ever sees. It has to carry the reason, or the topic reads "down" with no
                // explanation.
                publishStatus(linkUp ? "up" : "down", linkUp ? "" : "no_heartbeat");
                Serial.printf("[mqtt] connected as %s\n", clientId);
            } else {
                // WiFiClientSecure keeps the socket after a failed handshake; release it or the
                // next attempt inherits a half-open connection.
                net.stop();
                Serial.printf("[mqtt] connect failed rc=%d\n", mqtt.state());
            }
        }
    }
    if (mqtt.connected()) mqtt.loop();

    if (now - lastWifiDiag >= 5000) {
        lastWifiDiag = now;
        Serial.printf("[wifi] status=%d ip=%s mqtt=%d rssi=%d clock=%lu\n",
                      (int)WiFi.status(), WiFi.localIP().toString().c_str(),
                      mqtt.connected() ? 1 : 0, (int)WiFi.RSSI(), (unsigned long)time(nullptr));
    }
}
