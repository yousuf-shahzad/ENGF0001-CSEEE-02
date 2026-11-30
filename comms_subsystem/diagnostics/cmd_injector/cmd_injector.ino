// cmd_injector.ino — prove the return direction of the link.
// Bridge sends a valid $C command every 3 s and echoes everything it hears back
// from the controller. The controller's nano_side.ino should answer with $A<seq>,ok.
// Uses the same comms_protocol.h builder/parser as the real firmware.

#include "comms_protocol.h"
#include <Arduino.h>

#define LINK Serial1
const unsigned long LINK_BAUD = 115200;
const int LINK_RX = 0;    // printed RX0
const int LINK_TX = 1;    // printed TX1

using namespace comms;

static Parser parser;
static Frame  frame;
static uint8_t seq = 1;
static unsigned long lastSend = 0;
static unsigned long lastCmdMs = 0;    // for measuring ACK latency

void setup()
{
    Serial.begin(115200);
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    Serial.println("[cmd] injector: sending $C,act=heat,val=30.0 every 3 s");
}

void loop()
{
    unsigned long now = millis();

    while (LINK.available()) {
        char c = (char)LINK.read();
        Serial.print(c);                 // raw echo: ACK frames are short ASCII
        if (parser.push(c, now, frame) && frame.error == nullptr) {
            if (frame.type == 'A' && lastCmdMs)
                Serial.printf("\n[cmd] ACK seq=%u in %lu ms\n", frame.seq, now - lastCmdMs);
            Serial.printf("[cmd] recv %c seq=%u payload=%s\n", frame.type, frame.seq,
                          frame.hasPayload ? frame.payload : "");
        } else if (parser.tick(now, frame) && frame.error) {
            Serial.printf("\n[cmd] reject: %s\n", frame.error);
        }
    }
    parser.tick(now, frame);

    if (now - lastSend >= 3000) {
        lastSend = now;
        char out[MAX_FRAME + 1];
        if (build(out, sizeof(out), 'C', seq++, "act=heat,val=30.0")) {
            LINK.print(out);
            lastCmdMs = now;
            Serial.printf("\n[cmd] sent %s", out);
        }
    }
}
