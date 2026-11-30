# Bench card — two Nano ESP32s, wired and tested

Supersedes the earlier Uno + single-Nano card. The build is the submitted block diagram: **one Nano
ESP32 as local controller, one Nano ESP32 as bridge / MQTT client.**

Verified attached on this laptop (`lsusb`, `arduino-cli board list`): Nano ESP32 as
`2341:0070` / `/dev/ttyACM1`, FQBN `arduino:esp32:nano_nora`. A second Nano enumerates as another
`/dev/ttyACM*`, so check which port is which before flashing.

## Wire list

| From | To | Notes |
|---|---|---|
| Controller **TX1 / GPIO1** | Bridge **RX0 / GPIO0** | crossed — a TX always goes to the other board's RX; measured on these boards 22 Nov |
| **GND** | **GND** | always, or you get nothing on either monitor |
| USB-C | USB-C | one per board; never power one board from the other's `3V3` pin |

No divider, no level shifting: both boards are 3.3 V ESP32-S3.

## Link parameters

- **115200, 8N1**, on `Serial1` at both ends. **Pins must be bound explicitly:**
  `LINK.begin(115200, SERIAL_8N1, 0, 1)` — RX is the pin printed **RX0 (GPIO0)** and TX the pin
  printed **TX1 (GPIO1)**. The official Arduino pinout PDF says GPIO44/43; that is *not* what these
  two boards use. See `PROTOCOL.md` §2 and `HANDOFF.md` §13.
- `Serial` on each board is USB CDC, so **USB debug and the link run simultaneously** on both.
- `LINK_BAUD` must match in both sketches. Garbled text on both monitors is a baud mismatch far more
  often than broken hardware — check that first, don't start re-soldering.

## What to flash

| Board | Sketch | Role |
|---|---|---|
| Controller | `firmware/nano_side.ino` | subsystem hooks, telemetry timer, command dispatch, failsafe |
| Bridge | `firmware/devkit_bridge.ino` | UART→MQTT JSON, command subscription, retry, LWT |

`devkit_bridge.ino` keeps its filename from the DevKitC draft; its contents are now correct for a Nano
ESP32 (`Serial1` on GPIO0/1 with explicit pin binding). Renaming it `bridge_side.ino` is cosmetic and safe.

## Bench session, in this order

1. Wire per the table. Check continuity on TX1/RX0 with a multimeter **before** powering.
2. Flash both sketches with subsystem hooks stubbed. Both USB monitors should show `$T…` frames every
   500 ms, flowing controller → bridge.
3. Hand-send `$C1,act=heat,val=33.0*59` from the bridge's monitor; expect `$A1,ok*…` and `temp_sp=33.0`
   in the next telemetry frame.
4. Corrupt one character in a frame: expect a `crc` rejection, not a crash.
5. Pull the **bridge's** USB mid-run: the controller must de-energise the heater within 5 s on
   heartbeat timeout, and recover on reconnect without a reflash.
6. Pull the **controller's** USB: the bridge must publish retained `link=down`, so the dashboard shows
   the failure instead of stale numbers.
7. Stop the broker for 60 s: UART telemetry must carry on unchanged.
8. Record every result — that table is the report's testing subsection, and the soak test (4 Dec)
   cites it.
