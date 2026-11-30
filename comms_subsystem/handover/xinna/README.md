# Reference bridge — handover to Xinna (ESP32 bridge / MQTT seam)

Sanitized copy of the bridge firmware built and bench-tested on 22 Nov 2026 by Wasay (comms lead).
**No Wi-Fi password is included.** Fill in `WIFI_SSID`, `WIFI_PASS` and `MQTT_HOST` at the top of
`devkit_bridge.ino` for your own setup.

## What this is

A working reference implementation of the bridge half of the protocol, not the final deployment:

- `devkit_bridge.ino` — UART → MQTT JSON, command subscription → `C` frames, retry, retained
  status/LWT, reconnect throttled to 2 s. Added a 5 s `[wifi]` status line for bench debugging.
- `comms_protocol.h` — shared frame format (do not edit separately; both sketches include it).
- `PROTOCOL.md` — the full interface contract. **Read §2 (measured pins), §6 (MQTT seam), §7 (tests).**
- `tests_table.md`, `fig_ack_latency.svg`, `fig_soak.svg` — measured results from the bench log.
- `mosquitto.conf` — the local test broker config (anonymous access, bench network only).

## Measured hardware facts — do not use the official pinout numbers

Both Nano ESP32 boards in this kit are silkscreened `RX0` / `TX1` and are electrically
**RX0 = GPIO0, TX1 = GPIO1** — not the GPIO44/43 in Arduino's ABX00083 pinout PDF. Every link
sketch binds `LINK.begin(115200, SERIAL_8N1, 0, 1)`. Two data wires are required:

```
controller TX1 (GPIO1) ──▶ bridge RX0 (GPIO0)
controller RX0 (GPIO0) ◀── bridge TX1 (GPIO1)
GND ───────────────────────── GND
```

## What was verified

- 43 frames one-way, 0 CRC rejects; 5 commands ACKed in 3–4 ms each.
- WiFi associated (`status=3`), MQTT connected, 11/11 telemetry messages parsed as valid JSON.
- Cloud → board commands from `mosquitto_pub` reached the controller and cleared its failsafe.
- The first telemetry encoder produced **invalid JSON** (unquoted keys, bare `nan`); the copy here
  has the fix — quoted keys and `null` for non-numeric values.

## Two things you still own

1. **Deployment** — UCL network/EAP credentials, the broker Zach runs, and the bridge that ships on
   demo day. This reference used a broker on a laptop at `BENCH_BROKER_IP:1883`.
2. **Flashing** — these boards have **two app partitions** (`0x10000` and `0x310000`). Writing only
   the first leaves the old sketch running; write both. After an `esptool` hard reset the boards stay
   in ROM downloader until a **physical RESET tap**.

`ts` in the telemetry payload is currently `millis()` (uptime), not ISO 8601 as PROTOCOL.md originally
proposed — settle the format with Zach and Aminesh before the report is final.

Questions: ask in the team channel; the full bench history is in `HANDOFF.md` §§13–15 in Wasay's folder.
