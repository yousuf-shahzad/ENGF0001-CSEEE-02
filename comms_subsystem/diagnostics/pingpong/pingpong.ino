// pingpong.ino — wiring and link tester for the two-board UART link.
//
// Every second this board transmits a short counter line on Serial1 (D1, the TX pin) and prints what
// it transmits. Anything it receives on Serial1 (D0, the RX pin) is echoed raw and parsed.
//
// Flash it on BOTH boards. With the wires crossed (A D1 -> B D0, A D0 <- B D1, GND common), each
// board's USB serial shows its own TX lines and the other board's lines arriving. What the output
// tells you:
//   * own TX lines only, nothing received  -> that board's RX wire (or the other board's TX) is wrong
//   * nothing received on either board     -> the data wire between them is not on D0/D1, or no GND
//   * lines arriving but garbled           -> baud mismatch or a marginal jumper
//
// It deliberately does not use comms_protocol.h: this is a wire test, not a protocol test.

#define LINK Serial1
const unsigned long LINK_BAUD = 115200;

// The esp32 core does NOT define PIN_SERIAL1_TX/RX, and HardwareSerial::begin() falls back to
// whatever pin it last stored for UART1 — which on a fresh boot can be unassigned, so the UART
// transmits into nowhere. Bind it to the header pins explicitly: D0 = GPIO44 (RX), D1 = GPIO43 (TX).
const int LINK_RX = 0;    // pin printed RX0 on these boards (native GPIO0)
const int LINK_TX = 1;    // pin printed TX1 on these boards (native GPIO1)

static unsigned long txCount = 0, rxBytes = 0, lastTx = 0, lastReport = 0;
static char rxLine[96];
static size_t rxLen = 0;

void setup()
{
    Serial.begin(115200);
    LINK.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    while (!Serial && millis() < 3000) { }
    Serial.println();
    Serial.println("pingpong: transmitting on D1 (GPIO43), listening on D0 (GPIO44), 115200 8N1");
    Serial.printf("board serial tail: %012llX\n", (unsigned long long)(ESP.getEfuseMac() & 0xFFFFFFFFFFFFULL));
}

void loop()
{
    const unsigned long now = millis();

    if (now - lastTx >= 1000) {
        lastTx = now;
        char line[64];
        const int n = snprintf(line, sizeof(line), "PING %lu #%lu\n", now, ++txCount);
        LINK.write(line, n);
        Serial.printf("TX -> %s", line);
    }

    while (LINK.available()) {
        const char c = (char)LINK.read();
        rxBytes++;
        if (c == '\n') {
            rxLine[rxLen] = '\0';
            Serial.printf("RX <- %s\n", rxLine);
            rxLen = 0;
        } else if (rxLen + 1 < sizeof(rxLine)) {
            rxLine[rxLen++] = (c >= 32 && c < 127) ? c : '.';
        }
    }

    if (now - lastReport >= 5000) {
        lastReport = now;
        Serial.printf("[5s] sent=%lu received=%lu bytes\n", txCount, rxBytes);
    }
}
