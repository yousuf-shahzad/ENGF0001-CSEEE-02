# Handoff briefing: UCL ENGF0001 Challenge 2 — communications subsystem

Written 16 Nov 2026 for an AI assistant with **no prior knowledge** of this project. Everything needed
to help is here; nothing assumes context. Written by the student's assistant at his request, so treat
the student as the authority where anything looks inconsistent.

---

## 1. Who I am, in one paragraph

First-year Computer Science undergraduate at University College London (Level 4), on the BSc CS
programme. I am 19-equivalent coursework-load, based in London. One of my first-term modules is
**ENGF0001 Engineering Challenges**, an interdisciplinary group module where mixed teams of Computer
Science and Electronic & Electrical Engineering students build a working system together. My team is
building a **bioreactor control system**. My assigned role inside the team is **"Arduino to ESP32
communication leader"** — I own the wire and the message protocol between two microcontrollers, not the
heater, stirrer, pH or dashboard code. I am not a hardware expert and I have been learning the jargon
as I go, so explain things concretely rather than assuming electronic-engineering fluency.

---

## 2. The assignment, exactly

**Module:** ENGF0001 Engineering Challenges (UCL, Term 1 2026/27).

**The brief (Challenge 2, "CS-EEE" stream):** UCL supplies a bioreactor rig — a vessel with a heater, a
magnetic stirrer and a pH probe — with its sensors, drivers and actuators already built and wired. What
is missing is the **intelligence and the connectivity**. Teams must:

1. Read the sensors and drive the three actuators (heat, stir, pH) with local control loops.
2. Connect that local system to the internet so an operator can watch it and command it remotely.
3. Store the data for analysis.

The module's own design specification (Task 4.5, *Bioreactor design specification*, slides 12–13) puts
the connectivity requirement like this:

> "An ESP32 (microcontroller development board) — needs to be programmed in software to provide
> connectivity with the outside world. Two-way communication between the Arduino Uno and the ESP32."

> "Two-way communication between the ESP32 and a server where the data can be stored, processed and
> displayed to a user… The operator may need to send commands back to the bioreactor."

Performance targets fixed by the brief: **temperature held 25–35 °C within ±0.5 °C**, **stirring
500–1500 rpm within ±20 rpm**, **pH range 3–7**.

**Assessment split (module total 100% for Challenge 2):**

| Component | Weight | Due |
|---|---|---|
| Individual video presentation | 30% | Deferred to the next assessment opportunity (approved Extenuating Circumstances) |
| Social Impact Report (individual, 1,200 words) | 10% | Fri 4 Dec 2026, 14:00 |
| Team proposal presentation | 10% | Submitted Tue 3 Nov 2026 — done |
| Team demonstration (35 min: 10 setup / 20 viva / 5 pack) | 10% | Mon 14 Dec 2026, room MPEB 6.02 |
| Team final report (10-page body) | 30% | Slides say 1pm 17 Dec; my notes say Fri 18 Dec 14:00 — **unresolved, must confirm** |
| Individual contribution to teamwork | 10% | Assessed continuously; weekly meeting records matter |

**Team process constraint:** the team must submit **at least 6 of 7** weekly meeting-record forms (filled
in during the first 5–10 minutes of each face-to-face workshop, submitted within 48 hours) or the whole
team is penalised. This is separate from the engineering.

**Internal team schedule (agreed in an online meeting):** design freeze 14 Nov → subsystems built by
4 Dec → integration 4–10 Dec → full system working **10 Dec at the latest** → refine and document
10–16 Dec → proofread 16–18 Dec. So there are roughly three weeks left and integration starts in 18 days.

---

## 3. The team: nine people, one subsystem each

Team code **CSEEE 02**. Five CS, four EEE. Roles as of 16 Nov 2026:

| Member | Owns |
|---|---|
| Leonardo | Heating subsystem (sensor, relay/heater drive, control loop) |
| Nevir | Stirring subsystem (motor, RPM measurement, control loop) |
| Tony | pH subsystem (probe, pumps/valves, calibration) |
| **Me (Wasay)** | **Arduino↔ESP32 communications: the wire, the message protocol, the firmware on both ends** |
| Xinna | The second ESP32 / bridge — MQTT client, network connection |
| Aminesh | Operator dashboard (the UI an assessor will look at) |
| Zach | Software / data side — broker, storage, analysis |
| David | Sensors and actuators — the physical wiring of everything to the boards |
| Yousuf | Integration — joins the subsystems together, owns the assembly schedule |

Two role facts that cause real friction and that I care about: **the board-wide pin allocation has no
named owner on paper** (David is the natural owner but it was never written down), and **I must not
become the only person who can flash the controller board** — a second person needs to be able to.

---

## 4. The system we are actually building

Original plan, as drawn in our submitted block diagram:

```
Bioreactor ──> Sensors & Interfaces ──> Nano ESP32 ──UART?──> ESP32 Bridge ──MQTT?──> MQTT Broker
   ^                                     (Local controller)   (MQTT client)              │
   │                                            ▲                                        ├──> Operator Dashboard
   └──── Drivers & Actuators <──────────────────┘                                        └──> Storage / Data Logger
         (motors, heater, pumps)
```

The links were literally annotated "UART?" and "MQTT?" — the protocols were undecided in the proposal.

**As built (16 Nov 2026): two Arduino Nano ESP32 boards, no other network hardware.**

- **Board A — "controller"**: holds the sensors and the drivers/actuators, runs the local control loops.
- **Board B — "bridge"**: no sensors, no actuators. Its only job is to relay: read frames off the wire
  from Board A and publish them to an MQTT broker over WiFi; subscribe to commands from the broker and
  write them back down the wire to Board A.
- **Link between them**: a **UART** at **115200 baud, 8N1, two signal wires plus common ground.** Both
  boards are ESP32-S3 (Arduino Nano ESP32) and 3.3 V, so **no level shifting and no resistor divider** is
  needed. Wiring is crossed: A's TX → B's RX, A's RX ← B's TX, plus GND.
- **Above the bridge**: MQTT broker and dashboard belong to Xinna, Zach and Aminesh, not me.

### Hardware in hand (verified by USB enumeration)

| Device | USB VID:PID | Note |
|---|---|---|
| Arduino Nano ESP32, serial `3C8427C3E3B8` | `2341:0070` | Designated **controller** |
| Arduino Nano ESP32, serial `E4B063AF95A4` | `2341:0070` | Designated **bridge** (Espressif-badged "ARDUINO NANO NORA") |
| Arduino Uno R3 | `2341:0043` | Present in the kit, **not used in the current build** |

Two identical boards are told apart by serial, not port number. Stable paths:
`/dev/serial/by-id/usb-Arduino_Nano_ESP32_3C8427C3E3B8-if01` and
`/dev/serial/by-id/usb-Espressif_Systems_ARDUINO_NANO_NORA_E4B063AF95A4-if01`.

### A specification discrepancy worth knowing about

The brief names an **Arduino Uno** as the board that has no networking; our submitted diagram shows
**two ESP32s and no Uno at all**. The build is therefore spec-compliant in *shape* (a control board
talking to an ESP32 over UART) but not in *part name*, and both boards have WiFi, which weakens the
brief's premise. I have a question out to a tutor: whether an Arduino Nano ESP32 is acceptable as the
"Arduino" side. If the answer is no, the fallback is Uno + one Nano ESP32, which changes the physical
layer (see §7). This is unresolved as of writing.

---

## 5. My actual deliverable: the message protocol

I wrote an interface contract for the link (`PROTOCOL.md`, currently v0.4). Design decisions:

**Text frames, not JSON, on the wire.** JSON is right for MQTT but wasteful and hard to resynchronise on
a short UART. The bridge does the JSON translation once, at one place.

**Frame format:**

```
$<TYPE><SEQ>,<key=value>[,<key=value>...]*<CRC8>\n

$T17,temp=32.40,temp_sp=33.00,ph=6.82,rpm=910,rpm_sp=900,heat=1,stir=1*C2
$C18,act=heat,val=33.0*59
$A18,ok*EB
```

- `$` starts a frame; anything before it is discarded (resynchronisation).
- `TYPE` is one character: `T` telemetry, `C` command, `A` ack, `E` error, `H` heartbeat.
- `SEQ` is 0–255 and wraps; it detects loss and matches acknowledgements to commands.
- `*CK` is a **CRC-8** checksum (polynomial `0x07`, initial value `0x00`) over everything between `$`
  and `*`, two uppercase hex digits. **CRC** = a short numeric fingerprint of the data; if the wire
  corrupts a character, the fingerprint no longer matches and the frame is rejected instead of acted on.
  This matters because motor and pump switching injects electrical noise onto breadboard wiring.
- Limits: **96 bytes per frame, 10 key/value pairs** (the fullest telemetry frame is 73 bytes).

**Directory of message types:** telemetry `T` every 500 ms carrying measured *and* setpoint values;
command `C` with `heat` (25.0–35.0 °C), `stir` (500–1500 rpm), `ph_cal` (4.00/7.00/10.00), `all_off`;
ack `A` within 100 ms echoing the command's sequence number, with error codes `crc`, `len`, `type`,
`range`, `busy`, `unsupported`; heartbeat `H` every 1 s in both directions.

**Failsafe (important):** after **5 seconds of silence** the **controller** board must shut the heater
off by itself — "a bioreactor that cannot be commanded must not keep heating". This must live on the
controller, because that is the board physically holding the heater output. Pulling the bridge's cable
must not be able to leave the heater energised.

**MQTT seam (not mine to dictate, but it has to be written down or two people invent it):**

| Direction | Topic | Payload |
|---|---|---|
| Controller → cloud | `bioreactor/cseee02/telemetry` | JSON with the telemetry keys plus `ts` (ISO 8601) and `seq` |
| Cloud → controller | `bioreactor/cseee02/cmd` | `{"act":"heat","val":33.0}` |
| Bridge health | `bioreactor/cseee02/status` | retained `{"link":"up|down","last_error":"…"}` |
| Bridge last-will (LWT) | `bioreactor/cseee02/status` | retained `{"link":"down","reason":"bridge_offline"}` |

Also required of the bridge: publishing must never block the serial read loop, so a dead broker cannot
stall the link.

### Glossary for the terms above

- **UART**: a two-wire serial link. Sends one bit at a time; the two ends are wired TX→RX, RX→TX with a
  shared ground. No addressing, no clock line. "115200 8N1" = 115,200 bits per second, 8 data bits, no
  parity, 1 stop bit — both ends must be set identically or you get garbage.
- **MQTT**: a small publish/subscribe message protocol for machine data. A "broker" is a server that
  receives published messages and forwards them to anyone subscribed to that "topic" (a string like a
  file path). A "last will and testament" (LWT) is a message the broker publishes automatically if a
  client disconnects unexpectedly — that is how the dashboard learns a board died.
- **Telemetry**: sensor readings sent back up the chain.
- **Firmware**: the program that runs on the microcontroller itself.
- **FQBN**: "fully qualified board name", Arduino's identifier for a board+core pair, e.g.
  `esp32:esp32:nano_nora`.
- **DFU**: "device firmware upgrade", the bootloader mode a board sits in when waiting to be flashed.
- **ESP32-S3**: the microcontroller chip inside the Nano ESP32. 3.3 V logic. **Its pins are not 5 V
  tolerant** — feeding 5 V into a 3.3 V input can destroy it.

---

## 6. Code and files that already exist

Everything lives in `~/Documents/Education/ucl/code/ENGF0001/challenge2/`.

| File | What it is | State |
|---|---|---|
| `PROTOCOL.md` | The interface contract (v0.4): physical link, frame format, message catalogue, receiver rules, MQTT seam, test plan, open decisions | Written |
| `reference/frame.py` | Reference implementation of the frame format plus executable acceptance tests | **11 tests, all pass** |
| `firmware/comms_protocol.h` | The same frame format in dependency-free C++, included unchanged by both sketches | Written |
| `firmware/host_test.cpp` | Laptop tests for that header | **21 checks, all pass** (`g++ -std=c++17`) |
| `firmware/nano_side.ino` | **Controller** firmware: telemetry timer, command dispatch, ack, heartbeat, failsafe, and stub hooks (`sensors_*`, `control_*`) that subsystem owners fill in | Compiles (373 KB, 11% of flash) |
| `firmware/devkit_bridge.ino` | **Bridge** firmware: UART→MQTT JSON, command subscription, retry, LWT, reconnect throttled to 2 s. Filename is a leftover from an earlier draft in which the bridge was a different board | Compiles (952 KB, 30%) |
| `bench-wiring.md` | One-page bench card: wire list, link parameters, which sketch goes on which board, 8-step test sequence | Written |
| `meeting-brief.md`, `what-i-own.md`, `gantt-comms.csv` | Planning artefacts: the team-facing plan, my scope, and the workstream Gantt rows | Written |

**Nobody has yet completed a bench test.** The frame layer is proven on a laptop; the physical link has
never carried a frame. That first successful round trip is the evidence my whole report section rests on.

---

## 7. The physical layer — current exact state, including the blocker

**Desired wiring (3 wires):**

```
Controller TX1 (GPIO1) ──▶ Bridge RX0 (GPIO0)
Controller RX0 (GPIO0) ◀── Bridge TX1 (GPIO1)
GND ────────────────────── GND
```

`Serial1` must be bound explicitly; on these boards the printed pins are RX0 = GPIO0 and TX1 = GPIO1,
and `Serial` is USB-CDC, so USB debug and the link run simultaneously. No divider: both are 3.3 V.
The pin numbers in the diagram above are the silkscreen names; the measured GPIO numbers are in §13.

**Toolchain:** `arduino-cli` 1.5.1 at `~/.local/bin/arduino-cli`; cores installed: `arduino:avr` 1.8.8,
`arduino:esp32` 2.0.18, `esp32:esp32` 3.3.12. Library `PubSubClient` 2.8.0 installed for the bridge sketch.

**Three gotchas already discovered, all resolved except the last:**

1. **Use `esp32:esp32:nano_nora`, not `arduino:esp32:nano_nora`.** The Arduino-branded core compiles and
   then dies at the post-build step with `ModuleNotFoundError: No module named 'serial'` because its
   bundled esptool 4.5.1 expects `pyserial` and the system python does not have it (and has no `pip`).
2. **`arduino-cli` requires the sketch directory to match the `.ino` name** — `<dir>/nano_side/nano_side.ino`.
   Sketches are copied to `~/.hermes/profiles/uni/cache/scratch/{nano_side,devkit_bridge}/` before
   compiling, with `comms_protocol.h` beside them.
3. **DFU access needed a udev rule.** Being in the `dialout` group gets you `/dev/ttyACM*` but flashing
   goes through DFU, and `/dev/bus/usb/...` was `root:root`. Fixed by installing
   `/etc/udev/rules.d/99-arduino.rules` containing
   `SUBSYSTEM=="usb", ATTR{idVendor}=="2341", MODE="0666", GROUP="dialout"`, then
   `sudo udevadm control --reload-rules && sudo udevadm trigger --subsystem-match=usb`.

**THE CURRENT BLOCKER — flashing fails:**

`arduino-cli upload` runs `dfu-util` with the pattern
`dfu-util --device 2341:0070 -D <sketch>.bin -Q` (from
`~/.arduino15/packages/esp32/hardware/esp32/3.3.12/platform.txt`). It fails identically for both boards:

```
Device DFU version 0101
Claiming USB DFU Interface...
Setting Alternate Interface #0 ...
Determining device status...
dfu-util: error get_status: LIBUSB_ERROR_PIPE
```

Also seen, when both boards are connected: `dfu-util: More than one DFU capable USB device found!`
(The upload pattern matches on VID:PID only, with no serial number, so two identical boards are
ambiguous to it. `dfu-util -l` does show both, with serials, under `name="Arduino DFU"`.)

Things tried and their results:

- `arduino-cli upload -p /dev/ttyACM1` and `-p /dev/ttyACM0` → `LIBUSB_ERROR_PIPE`.
- Addressing one board explicitly by serial: `dfu-util -d 2341:0070 -S 3C8427C3E3B8 -D <bin> -Q` → same
  `LIBUSB_ERROR_PIPE`.
- Addressing by USB path: `dfu-util -d 2341:0070 -p 1-4 -D <bin> -Q` → same.
- Adding `-R` → dfu-util prints its help (flag misuse).
- `esptool` 5.6.0 installed in a scratch venv (`scratch/esp_tool/`); `esptool --chip esp32s3 -p
  /dev/ttyACM1 flash-id` hangs at "Connecting..." — it cannot reach the ROM bootloader while the Arduino
  DFU bootloader holds the device.
- **Not yet tried:** power-cycling the boards (unplug/replug) and flashing with only **one** board
  connected at a time; and double-tapping the Nano ESP32's RESET button to re-enter the bootloader
  cleanly. That is the next intended step.

Both `.bin` files are already built and waiting:
`~/.hermes/profiles/uni/cache/scratch/out_controller/nano_side.ino.bin` (373,200 bytes) and
`~/.hermes/profiles/uni/cache/scratch/out_bridge/devkit_bridge.ino.bin` (952,000 bytes). Merged 16 MB
images and partition tables are in the same directories.

**Fallback physical design if the Uno must be used** (only if a tutor rules that the brief's "Arduino
Uno" is literal): Uno `AltSoftSerial` on **D8 (RX) / D9 (TX)** — never D0/D1, which belong to the Uno's
own USB chip — at **19200 8N1**, with a **1 kΩ series / 2 kΩ to ground divider** on the Uno's TX line to
bring 5 V down to ≈3.3 V. That variant is documented in `PROTOCOL.md` §2.

---

## 8. What I need help with, in priority order

1. **Get both Nano ESP32s flashed.** This is blocking everything else. The exact failure is in §7. I need
   a reliable way to flash two identical Arduino Nano ESP32 boards from a Linux command line, given that
   `dfu-util` returns `LIBUSB_ERROR_PIPE` on `get_status`.
2. **Sanity-check the protocol design** in `PROTOCOL.md` — frame format, CRC choice, error codes,
   sequence-number handling, failsafe timing, and the MQTT seam. I am a first-year CS student, not an
   embedded engineer; tell me if something is naïve or will break at integration.
3. **Help write the report section** "Communication between Arduino Uno, ESP32 and Cloud" for the 30%
   team final report: specification, design rationale, implementation, testing, evaluation. The test log
   from §9 is the evidence base.
4. **Prepare viva answers** for the 20-minute assessment demo: why UART and not I2C; what happens when
   the link or the broker dies; how the safe state is enforced and on which side; why text frames rather
   than JSON on the wire; what was rejected and why.

---

## 9. Bench test plan (the numbers this report needs)

Not yet executed. Each line becomes a row in the testing subsection:

| Test | Pass condition |
|---|---|
| Round trip, all 5 frame types | re-encoded frame matches byte for byte |
| Single-bit flip in payload | rejected as `crc`, counter increments, link keeps working |
| Frame cut in half, then a good one | bad frame discarded, good one parses within 200 ms |
| 1000 back-to-back telemetry frames | zero false rejects, no buffer overflow |
| Command outside range (`heat=95`, `stir=200`) | `err=range`, setpoint unchanged |
| Pull the bridge's USB mid-run | controller safe-states within 5 s on heartbeat timeout; recovers on reconnect without a reflash |
| Pull the controller's USB mid-run | bridge publishes retained `link=down`; dashboard shows failure rather than stale data |
| Broker offline for 60 s | UART telemetry unchanged; dashboard recovers on reconnect |

---

## 10. Open decisions I still have to close

- Telemetry rate: is 2 Hz continuous enough for the anomaly-detection work, or is 10 Hz burst needed?
- Who owns the MQTT JSON shape — the bridge lead or the dashboard lead? (My recommendation: bridge.)
- Does the controller need a ring buffer so a 60-second broker outage loses no telemetry?
- Does the dashboard need an explicit `ph_cal` flow, or is calibration bench-only?
- Does the tutor accept an Arduino Nano ESP32 as the brief's "Arduino Uno" side?
- **Confirm the final report deadline**: 1pm 17 Dec (Moodle slides) or 14:00 18 Dec (my notes).

---

## 11. Changelog after this was written (17 Nov 2026)

Three changes since the sections above, so anything they contradict is out of date:

1. **Payload ceiling 72 → 86 bytes** (`comms_protocol.h`), with a `static_assert` so the constant cannot
   drift from the frame arithmetic again. The worst-case telemetry payload is 75 characters; at 72
   `snprintf` truncated it silently and the CRC was then computed over the truncated text, so the frame
   verified while carrying wrong numbers. Both sketches recompiled after the change
   (controller 373,142 B / 11%; bridge 951,889 B / 30%), and host test 11 now pins the worst case.
2. **The heartbeat carries the uplink state**: bridge → controller `$H<seq>,cloud=<0|1>*CK`. Silence
   now means the wire died; `cloud=0` means the wire is fine but the broker is gone. The controller
   tracks the transition and calls `cloud_changed(up, outageMs)`; whether that should stop the plant
   is open decision **D7** in `PROTOCOL.md` §4. A bare `$H<seq>*CK` stays legal.
3. **Report figures exist**: `figures/` holds five vector diagrams plus `plot_bench.py`, which turns
   the bench log into the two test figures and the operational-test table. No measured data exists yet
   — the test figures stay empty until frames cross the wire.

4. **D7 is now a three-option decision**, not two: hold indefinitely, trip immediately, or the
   recommended bounded grace (hold 30 s, then safe-state with the stirrer left at a baseline). The
   discussion in `PROTOCOL.md` §4 also records a gap bigger than the policy: there is no
   over-temperature cutout anywhere that is independent of the link, and the heating subsystem needs
   one whatever D7 decides.
5. **The ASCII-over-binary case was rewritten.** 1.42% utilisation only removes the counter-argument;
   the positive reasons are deterministic allocation-free parsing, schema evolution across nine people,
   and observability with no decoder. The cost is quantified: 74 bytes is 6.4 ms on the wire against
   1.7 ms for a packed 20-byte struct, versus a 100 ms deadline.
6. **Four bench tests added to §9's list**: no-gap frame resync, full-duplex under live WiFi load,
   asymmetric reboot (boot-time chatter may appear on the link), and a
   five-command burst for FIFO backpressure.

The `dfu-util` blocker described in §7 was resolved on 22 Nov — see §12. The physical link still has
never carried a frame.

---

## 12. Flashing blocker RESOLVED (22 Nov 2026)

The `LIBUSB_ERROR_PIPE` was a two-board / bad-DFU-state problem, not a tool or driver problem. With
**one board connected at a time**, the standard Arduino flow works unchanged:

```
mkdir -p <scratch>/nano_side
cp firmware/nano_side.ino firmware/comms_protocol.h <scratch>/nano_side/
~/.local/bin/arduino-cli compile --fqbn esp32:esp32:nano_nora <scratch>/nano_side
~/.local/bin/arduino-cli upload  --fqbn esp32:esp32:nano_nora -p /dev/ttyACM0 <scratch>/nano_side
```

Recompiled 373,142 B (11%), uploaded 373,296 B: `dfu-util` reported `dfuIDLE`, a clean 100% download,
`dfuMANIFEST`, `Done!`, and `New upload port: /dev/ttyACM0 (serial)`. Nothing else was changed — no new
udev rule, no esptool, no double-tap reset.

**Status now:** controller (serial `3C8427C3E3B8`) is flashed with `nano_side.ino`. The bridge board
(`E4B063AF95A4`) is not flashed and is currently unplugged. Next bench step: flash `diagnostics/link_sniffer`
on the bridge board, wire controller D1 (TX) → bridge D0 (RX) plus GND, and watch the bridge's USB serial
for `$T…` and `$H…` frames. Note that sensor stubs currently return `NAN`, so telemetry payloads carry
`temp=nan` until the subsystem leads implement them; the frame layer itself is unaffected.

The `dfu-util` binary lives at
`~/.arduino15/packages/arduino/tools/dfu-util/0.11.0-arduino5/dfu-util` — it is not on `PATH`, but
`arduino-cli upload` invokes it automatically.

**Second fix, same day — the pin binding.** All four link sketches (`nano_side.ino`,
`devkit_bridge.ino`, `diagnostics/link_sniffer`, `diagnostics/boot_logger`) called
`LINK.begin(BAUD)` with no pins. The esp32 core does not bind `Serial1` to D0/D1 by itself; they are
now explicit: `LINK.begin(115200, SERIAL_8N1, 44 /*D0*/, 43 /*D1*/)` (`pingpong.ino` already had it).
Without this the wire would have stayed silent even though the flash succeeded.

**The controller is now proven to be running its app.** `nano_side.ino` prints a `[comms] …` line to
its own USB every 2 s; captured output after reflashing:
`[comms] alive 4s, rx age 3066ms, safe=1, rx ok/crc/len/timeout=0/0/0/0` (and at 6/8/10 s). The rising
`rx age` and `safe=1` are correct with no bridge connected: no heartbeats arriving, failsafe latched.
The TX side is still unproven — no frame has crossed the wire.

Official pinout checked (Arduino ABX00083 full pinout PDF,
`https://docs.arduino.cc/resources/pinouts/ABX00083-full-pinout.pdf`): `D0/RX0 = GPIO44`,
`D1/TX0 = GPIO43`. **That document is wrong for the two boards in this kit** — see §13.

---

## 13. Measured pin map and FIRST FRAMES (22 Nov 2026)

Both boards are silkscreened `RX0` and `TX1` at the header end beside `RESET` (photos supplied by
Wasay), and are electrically **RX0 = GPIO0, TX1 = GPIO1** — native ESP32 numbering, not the 44/43 in
the official PDF. Evidence, in order:

1. Controller status line with a TX counter proved it was sending (`tx` rising 41 → 59, ~3 frames/s)
   while the bridge saw nothing — so the firmware was fine and the pin assumption was not.
2. `diagnostics/txpin_probe/txpin_probe.ino` bound RX and TX to the same pin in turn: **GPIO1 echoed a
   full message**, GPIO43 echoed only one garbage byte.
3. `diagnostics/tx_beacon` transmitted `$BEACON\n` continuously on GPIO1; `diagnostics/rx_probe` on
   the bridge scanned GPIOs and found 200 bytes of clean beacon on **GPIO0**, none anywhere else.

All link sketches are now bound `LINK.begin(115200, SERIAL_8N1, 0, 1)` (RX0/GPIO0, TX1/GPIO1),
including both firmware sketches, `link_sniffer`, `boot_logger` and `pingpong`. The controller runs
its real `nano_side.ino`; the bridge runs `link_sniffer`.

**First frames received** (14 s capture on the bridge's USB, 22 Nov):

```
[   8974 ms] H seq=31 len=0
[   9369 ms] T seq=32 len=56  temp=nan,temp_sp=nan,ph=nan,rpm=0,rpm_sp=0,heat=0,stir=0
---- 1937 bytes, 43 frames, 0 rejects | T=28 C=0 A=0 H=15 E=0 | parser ok=43 crc=0 len=0 timeout=0
```

43 frames, **0 CRC rejects, 0 length errors, 0 timeouts**. `temp=nan` is expected: the sensor hooks
are still stubs (`sensors_tempC()` returns `NAN`), so the frame layer is proven but the measured values
are not. The HEARTBEAT frames are clean.

Two process notes for the report: each board has **two app partitions at 0x10000 and 0x310000**;
writing only app0 left the old sketch running, so every `esptool write-flash` below was repeated at
both offsets. And after an `esptool` hard reset the boards stayed in ROM downloader until a physical
physical RESET tap — a software reset is not sufficient here.

---

## 14. Command round trip and first measurements (22 Nov 2026)

The link is **full duplex** and needs **two data wires**: controller TX1 → bridge RX0 (telemetry) and
bridge TX1 → controller RX0 (commands), plus GND. With only the first fitted, commands went out but the
controller's `rx ok` stayed at zero. With the second wire fitted:

```
[cmd] sent $C7,act=heat,val=30.0*8A
$A7,ok*F8
[cmd] ACK seq=7 in 3 ms
... seq 4..8 all acked in 3 ms each
controller: [comms] alive 160s, tx=479, rx age 552ms, safe=0, rx ok=28
```

**Five consecutive commands acked in 3 ms each** against the 100 ms specification; every ACK echoes
the command's SEQ. The controller's failsafe released (`safe=0`) once commands started arriving.

Measured data is in `figures/bench/` (`ack.csv`, `soak.csv`, `tests.csv`); `python3
plot_bench.py --dir bench` generated `fig_ack_latency.svg`, `fig_soak.svg` and `tests_table.md` from
it. The table is ready to paste into the report's testing subsection. Figures are only as complete as
the log: the soak has three sampled points, and the remaining rows of PROTOCOL.md §7 (single-bit CRC
flip, truncated frame, 1000-frame soak, out-of-range command, broker outage, asymmetric reboot) are
still unrun.

---

## 15. MQTT end-to-end, local broker (22 Nov 2026)

- `WIFI_PASS` is filled for `YOUR_WIFI_SSID` (NOT eduroam, so plain `WiFi.begin(ssid, pass)` is correct;
  the EAP identity line is commented out). Bridge associated first try: `[wifi] status=3 ip=BENCH_BOARD_IP`.
- No broker existed, so a rootless Podman container `cseee02-broker` was started from
  `eclipse-mosquitto:2` with `broker/mosquitto.conf` (`allow_anonymous true`, persistence off) copied
  in with `podman cp` — mounting the host file directly failed under rootless Podman. It listens on
  `0.0.0.0:1883` on this laptop (`BENCH_BROKER_IP`). Start it later with `podman start cseee02-broker`.
- `MQTT_HOST` changed from the unreachable `OLD_BROKER_IP` to `BENCH_BROKER_IP`; bridge reports `mqtt=1`.
- **Bug found and fixed:** the first published telemetry was invalid JSON — unquoted keys and bare
  `nan` values. `publishTelemetry()` now quotes keys and emits `null` for non-numeric values (sensor
  stubs). Verified with `mosquitto_sub` and `json.loads`: **11/11 valid**. Example:
  `{"seq":202,"ts":11736,"temp":null,"temp_sp":null,"ph":null,"rpm":0,"rpm_sp":0,"heat":0,"stir":0}`
- Cloud → board verified: three `mosquitto_pub` commands on `bioreactor/cseee02/cmd` raised the
  controller's `rx ok` from 457 to 468 and cleared `safe` from 1 to 0.
- The bridge keeps the UART link alive with the broker down, as specified.
- **Security:** the repo copy is sanitized — Wi-Fi, UCL ID and bench addresses are placeholders.
  Keep real credentials in a mode-600 `secrets.h` on the bench, out of git.
