// uartloop.ino — proves the UART itself, with no wires at all.
//
// Turns on the ESP32's internal loopback for UART1: whatever the peripheral transmits is fed straight
// back into its own receiver by the chip, without touching any pin. That separates two failures that
// otherwise look identical:
//
//   * bytes come back  -> the UART, the pins and this sketch are fine, so a dead external link is the
//                         wire, the header contact, or the other board
//   * bytes do not come -> the peripheral or the way this sketch configures it is at fault, and no
//                         amount of rewiring will help
//
// Run it on either board; the USB serial shows TX and RX side by side.

#include <Arduino.h>
#include "driver/uart.h"

const unsigned long LINK_BAUD = 115200;
const int LINK_RX = 5;   // D2
const int LINK_TX = 6;   // D3

static unsigned long n = 0, rxBytes = 0, lastTx = 0, lastReport = 0;
static char buf[64];
static size_t len = 0;

void setup()
{
    Serial.begin(115200);
    Serial1.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    while (!Serial && millis() < 3000) { }
    delay(100);
    const esp_err_t err = uart_set_loop_back(UART_NUM_1, true);
    Serial.printf("\nuartloop: internal loopback on UART1 -> %s (0 = OK)\n", esp_err_to_name(err));
    Serial.printf("pins configured D2(5)=RX, D3(6)=TX, %lu baud; no wires required for this test\n",
                  LINK_BAUD);
}

void loop()
{
    const unsigned long now = millis();

    if (now - lastTx >= 1000) {
        lastTx = now;
        char line[48];
        const int k = snprintf(line, sizeof(line), "LOOPBACK PAIR %lu\n", ++n);
        Serial1.write(line, k);
        Serial.printf("TX %s", line);
    }

    while (Serial1.available()) {
        const char c = (char)Serial1.read();
        rxBytes++;
        if (c == '\n') { buf[len] = '\0'; Serial.printf("RX %s  <-- came back\n", buf); len = 0; }
        else if (len + 1 < sizeof(buf)) buf[len++] = (c >= 32 && c < 127) ? c : '.';
    }

    if (now - lastReport >= 5000) {
        lastReport = now;
        Serial.printf("[5s] sent=%lu received=%lu bytes  %s\n", n, rxBytes,
                      rxBytes ? "(UART OK)" : "(nothing came back)");
    }
}
