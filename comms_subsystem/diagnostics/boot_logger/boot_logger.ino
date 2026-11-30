// boot_logger.ino — bench diagnostic for the communications subsystem.
//
// Two jobs in one sketch, because the wire under test carries both:
//   1. RAW ECHO — every byte received on the link is echoed to USB as text, so the ESP-IDF boot
//      banner and reset reason are visible (the second-stage bootloader prints to UART0 TX on every
//      reset). Non-printable bytes show as '.'.
//   2. FRAME DECODE — anything that parses as one of our frames is decoded with the same parser the
//      real firmware uses, so you can tell "the app is running and talking" from "the board printed
//      a boot banner and then died".
//
// Run on the BRIDGE board (known good), wired: sick board D1 (TX) -> bridge D0 (RX), plus common
// ground. Open the USB serial at 115200. It never transmits on the link, so it cannot disturb whatever
// is driving it.

#include "comms_protocol.h"

#define LINK Serial1
const unsigned long LINK_BAUD = 115200;
const int LINK_RX = 0;    // pin printed RX0 on these boards (native GPIO0)
const int LINK_TX = 1;    // pin printed TX1 on these boards (native GPIO1)

using namespace comms;

static Parser parser;
static Frame  frame;

static unsigned long lastReport = 0, lastRaw = 0;
static unsigned long frames = 0, rejects = 0, bytesIn = 0;
static unsigned long perType[128];
static bool atLineStart = true;

void setup()
{
    Serial.begin(115200);            // USB: the side you read
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    while (!Serial && millis() < 3000) { /* wait for the monitor, never hang */ }
    Serial.println();
    Serial.println("boot_logger: raw echo + frame decode on Serial1 (D0/D1), 115200 8N1");
    Serial.println("a running controller shows a $T frame every 500 ms; a boot banner with no");
    Serial.println("frames means the app is not starting. '---' marks a 500 ms gap in traffic.");
    lastRaw = millis();
}

void loop()
{
    while (LINK.available()) {
        const char c = (char)LINK.read();
        bytesIn++;

        // ---- raw echo, so boot-banner text survives intact
        if (millis() - lastRaw > 500) {
            Serial.println();
            Serial.print("--- ");
            lastRaw = millis();
        }
        if (c == '\r' || c == '\n') {
            Serial.println();
            atLineStart = true;
        } else if (c >= 32 && c < 127) {
            Serial.write(c);
            atLineStart = false;
        } else {
            if (atLineStart) { Serial.print("  "); atLineStart = false; }
            Serial.write('.');
        }

        // ---- frame decode alongside the raw stream
        if (parser.push(c, millis(), frame)) {
            if (frame.error) rejects++;
            else { frames++; perType[(uint8_t)frame.type % 128]++; }
        }
    }

    if (millis() - lastReport >= 5000) {
        lastReport = millis();
        Serial.printf("\n[stats] %lu bytes | frames T=%lu C=%lu A=%lu H=%lu E=%lu | parser: ok=%u crc=%u len=%u timeout=%u\n",
                      bytesIn, perType['T'], perType['C'], perType['A'], perType['H'], perType['E'],
                      parser.ok(), parser.crc(), parser.lenErr(), parser.timeouts());
    }
}
