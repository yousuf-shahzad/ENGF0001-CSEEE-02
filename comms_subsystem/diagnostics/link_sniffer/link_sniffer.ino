// link_sniffer.ino — bench diagnostic for the communications subsystem.
//
// Listens on the UART link (Serial1, D0/D1) and echoes everything it hears to the USB serial port,
// decoded with the same parser the real firmware uses. It is the bench answer to "is the other board
// actually talking?", without a broker, WiFi or dashboard in the way.
//
// Run on the BRIDGE board, wired: controller D1 (TX) -> bridge D0 (RX), plus common ground.
// Open the USB serial at 115200 and you should see a telemetry frame every 500 ms from a healthy
// controller. Silence with the wire connected means the controller is not running its sketch.
//
// It does not transmit on the link, so it cannot disturb whatever is driving it.

#include "comms_protocol.h"

#define LINK Serial1
const unsigned long LINK_BAUD = 115200;
const int LINK_RX = 0;    // pin printed RX0 on these boards (native GPIO0)
const int LINK_TX = 1;    // pin printed TX1 on these boards (native GPIO1)

using namespace comms;

static Parser parser;
static Frame  frame;

static unsigned long lastReport = 0;
static unsigned long frames = 0, badCrc = 0, bytesIn = 0;
static unsigned long perType[128];

void setup()
{
    Serial.begin(115200);          // USB: this is the side you read
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    while (!Serial && millis() < 3000) { /* wait for the monitor, but never hang */ }
    Serial.println();
    Serial.println("link_sniffer: listening on Serial1 (D0/D1) at 115200 8N1");
    Serial.println("expect a $T telemetry frame every 500 ms from a running controller");
}

void loop()
{
    while (LINK.available()) {
        const char c = (char)LINK.read();
        bytesIn++;
        if (parser.push(c, millis(), frame)) {
            if (frame.error) {
                badCrc++;
                Serial.printf("%-8s reject: %s\n", "!", frame.error);
            } else {
                frames++;
                perType[(uint8_t)frame.type % 128]++;
                // print the frame as received, then the parsed fields for the interesting types
                Serial.printf("[%7lu ms] %c seq=%u len=%u  %s\n",
                              millis(), frame.type, frame.seq,
                              (unsigned)strlen(frame.payload), frame.payload);
                if (frame.type == 'T') {
                    char v[16];
                    if (getValue(frame, "temp", v, sizeof(v)))
                        Serial.printf("          temp=%s C\n", v);
                    if (getValue(frame, "ph", v, sizeof(v)))
                        Serial.printf("          ph=%s\n", v);
                    if (getValue(frame, "rpm", v, sizeof(v)))
                        Serial.printf("          rpm=%s\n", v);
                }
            }
        }
    }

    if (millis() - lastReport >= 5000) {
        lastReport = millis();
        Serial.printf("---- %lu bytes, %lu frames, %lu rejects | T=%lu C=%lu A=%lu H=%lu E=%lu | parser ok=%u crc=%u len=%u timeout=%u\n",
                      bytesIn, frames, badCrc,
                      perType['T'], perType['C'], perType['A'], perType['H'], perType['E'],
                      parser.ok(), parser.crc(), parser.lenErr(), parser.timeouts());
    }
}
