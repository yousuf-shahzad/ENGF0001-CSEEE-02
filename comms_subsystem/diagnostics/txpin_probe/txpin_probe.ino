// txpin_probe.ino — identify which GPIO can actually carry our UART link.
// For each candidate pin, bind Serial1 RX and TX to that SAME pin, transmit a
// distinctive burst, and see if it echoes back. A pin that echoes is electrically
// usable for the link; silence means that pin is not driven by this UART.
// No external wires are needed — this is a self-loopback through the pin itself.

#include <Arduino.h>

#define LINK Serial1
const unsigned long BAUD = 115200;

static const int CANDIDATES[] = {43, 44, 17, 18, 1, 0, 5, 6, 8, 9};
static const size_t N = sizeof(CANDIDATES) / sizeof(CANDIDATES[0]);

void setup()
{
    Serial.begin(115200);
    Serial.println("[txpin] self-loopback probe — no wires needed");
}

void loop()
{
    for (size_t i = 0; i < N; i++) {
        int pin = CANDIDATES[i];
        LINK.end();
        LINK.begin(BAUD, SERIAL_8N1, pin, pin);  // RX and TX on the same physical pin
        delay(20);

        char msg[32];
        snprintf(msg, sizeof(msg), "P%d#1234567890\n", pin);
        LINK.print(msg);
        LINK.flush();
        delay(30);

        unsigned long count = 0;
        char got[64] = {0};
        size_t n = 0;
        unsigned long start = millis();
        while (millis() - start < 300) {
            while (LINK.available()) {
                char c = LINK.read();
                if (n < sizeof(got) - 1) got[n++] = c;
                count++;
            }
        }
        got[n] = '\0';

        if (count > 0)
            Serial.printf("[txpin] GPIO%-2d ECHO %lu bytes: %s", pin, count, got);
        else
            Serial.printf("[txpin] GPIO%-2d silent\n", pin);

        LINK.end();
        delay(100);
    }
    Serial.println("---- pass complete ----");
    delay(2000);
}
