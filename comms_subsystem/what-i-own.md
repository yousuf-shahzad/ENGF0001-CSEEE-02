# What I actually own — Challenge 2 (CSEEE 02)

One page, because the honest answer to "what am I supposed to do" is: **you own the pipe, not the
machine.** The heating loop, the stirrer, the pH pumps and the dashboard belong to other leads. Your job
is that commands get from the dashboard down to the actuator and readings get back up, reliably, with a
defined failure behaviour — plus the report section and viva answers that go with that.

## The slice

| Thing | Owner | Mine? |
|---|---|---|
| Pin assignments + circuit diagrams | shared — I publish the pin table the others wire to | **partly** |
| Message format, protocol, error codes | me | **yes** |
| Nano ESP32 firmware skeleton (`sensors_*`, `actuators_*` hooks) | me — but needs a second owner | **yes** |
| DevKitC bridge firmware (UART → MQTT) | me below the UART; JSON seam shared with bridge/dashboard lead | **shared** |
| Heating loop, stirring loop, pH pumps, calibration | subsystem leads | no |
| Dashboard UI, storage, analysis | dashboard/data leads | no |

## State of play (verified 13 Nov)

- `PROTOCOL.md` v0.2 — link, frame format, message catalogue, limits, receiver rules, MQTT seam, test plan.
- Reference implementation + acceptance tests: `reference/frame.py` **all passing**.
- Shared C++ header + laptop tests: `firmware/host_test.cpp` **all passing** (`g++`).
- Both sketches exist: `firmware/nano_side.ino`, `firmware/devkit_bridge.ino`.
- Re-dated plan: `gantt-comms.csv` (mapped onto the team's agreed 14 Nov / 4 Dec / 10 Dec / 16 Dec stages).

Physical proof achieved 22 Nov: frames in both directions on real hardware; see HANDOFF.md §§13–14.

## Next actions, in order

1. **Pin map — measured and wired 22 Nov.** `Serial1` on both Nano ESP32s uses the pins printed
   **RX0 (GPIO0)** and **TX1 (GPIO1)**, crossed both ways (A TX1 → B RX0, B TX1 → A RX0) plus GND.
   115200 8N1, no divider. The official pinout PDF's GPIO44/43 does not match these boards.
2. **Answer the four open decisions** and put them in the team channel: telemetry rate (2 Hz vs 10 Hz
   bursts), who owns the MQTT JSON shape, confirm the command set + limits (25–35 °C, 500–1500 rpm,
   `ph_cal`, `all_off`), and **D7** — what the plant does when the broker dies but the wire is alive
   (`PROTOCOL.md` §4). They freeze with the design.
3. **Send protocol v1.0 + the pin table** to the team today/tomorrow — that is the 14 Nov design-freeze
   deliverable, and everyone else is designing against it.
4. **Book one 45-minute bench session** with one of each board (script: `README.md`). Six recorded results
   become the report's testing subsection.
5. **Get a second owner on the Nano firmware.** Being the only person who can flash the controller is what
   turns a fortnight of work into a demo-day outage.
6. **Propose a comms acceptance criterion** (the team's "done" test), since the notes only define ones for
   heating, stirring and pH: *a dashboard command changes the actuator and is acked within 100 ms; a
   one-hour soak produces zero unhandled CRC or timeout events; pulling the link safe-states the heaters
   within 5 s and the link recovers on reconnect without a reflash.*

## What the viva will ask, whoever it is aimed at

1. Why UART and not I2C? 2. What happens when the link or the broker dies? 3. How is the safe state
   enforced, and on which side? Answer from `PROTOCOL.md` §2, §5, §6 — each choice already carries its
   rejected alternative, which is where those marks sit.
