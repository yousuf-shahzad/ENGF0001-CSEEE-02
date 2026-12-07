> **Repo copy note:** credentials, UCL ID and local bench IP addresses are placeholders.
> Fill them in locally (or in a mode-600 `secrets.h`) before flashing; the bench broker config
> is intentionally not committed. Existing group files are untouched — this is an additive handover.

# challenge2/comms — Nano ESP32 ↔ Nano ESP32 link

Working area for the **Arduino to ESP32 communication leader** role (Task 5.3, team CSEEE 02).
Architecture: **Nano ESP32 = local controller, Nano ESP32 = bridge / MQTT client**, joined by UART —
as built on 22 Nov 2026. The DevKitC in early drafts was never in the kit.

**Live status:** both directions of the wire are proven on real hardware — 43 frames with zero CRC
rejects one-way, five commands ACKed in 3 ms each round-trip. See `PROTOCOL.md` §2
and `figures/bench/`.

| File | What it is |
|---|---|
| `PROTOCOL.md` | The interface contract: link, frame format, message catalogue, MQTT seam, receiver rules, test plan |
| `reference/frame.py` | Executable reference implementation + acceptance tests (`python3 frame.py`) |
| `firmware/comms_protocol.h` | The same format in plain C++, no Arduino deps — included unchanged by both sketches |
| `firmware/host_test.cpp` | Laptop tests for the header (`g++ -std=c++17 -o host_test host_test.cpp && ./host_test`) |
| `firmware/nano_side.ino` | Controller glue: telemetry timer, command dispatch + ack, heartbeat, failsafe, subsystem hooks |
| `firmware/devkit_bridge.ino` | Bridge glue: UART → MQTT JSON, command subscription → `C` frames, retry, LWT/status (local bench broker, plain TCP) |
| `firmware/cloud/devkit_bridge/` | **Demo build** of the bridge: same UART side, TLS to the team's EMQX broker, `bridge` login, pinned CA, MAC client ID. `secrets.h` is a template |
| `firmware/wifi_join.h` | One place deciding PSK vs eduroam, shared by both bridge builds |
| `bench-wiring.md` | Measured pin map and wiring notes for both boards |
| `diagnostics/` | Small sketches for isolating UART, RX/TX and command-path faults |
| `figures/` | Report-ready diagrams, measurement plots and their generators |
| `handover/xinna/` | Sanitized bridge reference handed to the bridge/dashboard lead |

Both test suites pass (11 cases in Python, 16 in C++), and both sketches compile with `g++` against a
stub Arduino shim — so the frame layer is not the thing that breaks at integration.

## What still needs a human decision

1. Telemetry rate: 2 Hz enough for the anomaly-detection work, or 10 Hz bursts?
2. The MQTT seam: topic names, JSON keys, retained status/LWT — who owns it (bridge or dashboard)?
3. Command set confirmation against the block-diagram spec: 25–35 °C, 500–1500 rpm, `ph_cal`, `all_off`.
4. Does the Nano keep a ring buffer so a 60 s broker outage loses nothing?

Settled and **measured**: both boards present; UART 115200 8N1; `Serial1` on both ends using the pins
printed **RX0 = GPIO0** and **TX1 = GPIO1** (not the GPIO44/43 in Arduino's official pinout PDF);
crossed TX→RX plus GND; debug on each board's own USB `Serial`.

## Local bench broker

`podman start cseee02-broker` starts the Mosquitto container (config kept on the bench, not committed;
anonymous access, persistence off). It listens on `BENCH_BROKER_IP:1883`, which is the `MQTT_HOST` in
`firmware/devkit_bridge.ino`. Subscribe with
`podman exec cseee02-broker mosquitto_sub -h localhost -t 'bioreactor/cseee02/#' -v`.
Do not publish this bench config outside the local network.

## First bench session (45 minutes, both boards + a laptop)

1. Wire **both data directions**: controller `TX1` → bridge `RX0`, bridge `TX1` → controller `RX0`,
   plus `GND ↔ GND`. Power each board from its own USB; share ground only.
2. Flash both sketches with the subsystem hooks stubbed and the broker address pointing at the laptop
   — you should see `$T…` frames on both USB monitors every 500 ms.
3. Send `$C1,act=heat,val=33.0*59` by hand from the bridge's monitor; expect `$A1,ok*…` and the value
   showing up as `temp_sp` in the next telemetry frame.
4. Corrupt one character in a frame: expect a `crc` rejection, not a crash.
5. Pull the UART ground mid-run: the Nano must stop heating within 5 s, and the bridge must publish
   `link=down`.
6. Stop the broker for 60 s: UART telemetry must carry on unchanged.
7. Record all six results — that table is the "testing" subsection of the report.
