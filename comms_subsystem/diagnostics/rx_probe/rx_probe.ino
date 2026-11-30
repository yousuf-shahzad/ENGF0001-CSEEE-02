// rx_probe.ino — find which GPIO the controller's TX wire actually arrives on.
// Cycles candidate RX pins, listens 2.5 s on each, echoes raw bytes in hex to USB.
// Controller is transmitting continuously, so the winning pin will show a run of
// 24 54 ... (the '$T' start of a telemetry frame) and 24 48 ... ('$H' heartbeat).

#include <Arduino.h>

#define LINK Serial1
const unsigned long BAUD = 115200;

// Physical Nano ESP32 header pins worth trying. GPIO44 = the pin printed RX0 on the
// official diagram; GPIO17 = the pin printed TX1 there; GPIO18 = RX1; the rest are
// cheap to test while the probe is running.
static const int CANDIDATES[] = {0, 1, 43, 44, 17, 18, 5, 6, 8, 9};
static const size_t N = sizeof(CANDIDATES) / sizeof(CANDIDATES[0]);

void setup()
{
    Serial.begin(115200);
    Serial.println("[probe] RX pin scanner — controller should be transmitting");
}

void loop()
{
    for (size_t i = 0; i < N; i++) {
        int pin = CANDIDATES[i];
        LINK.end();
        LINK.begin(BAUD, SERIAL_8N1, pin, 48);   // pin 48 as TX park: -1 leaves the old TX driving and corrupts the scan
        Serial.printf("\n[probe] listening GPIO%d ...\n", pin);

        unsigned long start = millis();
        unsigned long count = 0;
        while (millis() - start < 2500) {
            while (LINK.available()) {
                int c = LINK.read();
                Serial.printf("%02X ", (unsigned char)c);
                count++;
            }
            delay(1);
        }
        Serial.printf("... (%lu bytes)\n", count);
    }
}
