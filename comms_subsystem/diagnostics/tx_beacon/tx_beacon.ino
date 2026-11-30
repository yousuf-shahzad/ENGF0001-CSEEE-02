// tx_beacon.ino — transmit a marker continuously on GPIO1, the pin that proved
// electrically usable in txpin_probe. RX pin is unused; only TX matters here.
#include <Arduino.h>
#define LINK Serial1
void setup()
{
    Serial.begin(115200);
    LINK.begin(115200, SERIAL_8N1, 44, 1);   // RX=44 (unused), TX=GPIO1
    Serial.println("[beacon] transmitting on GPIO1");
}
void loop()
{
    LINK.print("$BEACON\n");
    delay(100);
}
