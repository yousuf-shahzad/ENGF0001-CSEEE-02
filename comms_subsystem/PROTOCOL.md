# Challenge 2 — Nano ESP32 → Nano ESP32 message protocol (v0.5, as-built)

Owner: **Arduino to ESP32 communication leader** (CSEEE 02)
Architecture: **Nano ESP32 (local controller) → Nano ESP32 (bridge / MQTT client)**, joined by UART.
This is the arrangement in the team's Whole System Block Diagram submitted 3 Nov, and it is what the
team holds hardware for: two Nano ESP32 boards.

Document history, because the report needs it: `v0.1` assumed an Arduino Uno; `v0.2` moved to
Nano + DevKitC; `v0.3` recorded an Uno + single Nano bench that turned out to be a provisional
lashing-up rather than the build; `v0.4` restores the submitted design with the bridge board corrected
from "DevKitC" to **Nano ESP32**. `v0.5` changes no bytes on the wire except the new `cloud=` field in
the heartbeat (§4), and raises the payload ceiling from 72 to 88 after a worst-case measurement showed
72 could truncate a telemetry frame silently (§3). The frame format itself never changed across any
version — only §2, the physical layer, and these two details.

## 1. What this document is

The interface contract for the **UART link between the two boards**. Below the arrow is mine; above it
(MQTT broker, dashboard, storage) belongs to the bridge and dashboard leads — §6 only fixes the seam so
neither side has to guess.

**Two boards, two sketches, one wire.** The controller Nano runs the subsystem loops and holds the
sensors and actuators; the bridge Nano runs the MQTT client. The boundary between them is a physical
UART, which is why the two firmware halves are separate files and can be owned by different people:
the link side (parse/encode, ack, failsafe) is mine, the publish/subscribe side is Xinna's.

It is also the evidence base for the report section **"Communication between Arduino Uno, ESP32 and
Cloud"** and for demo-viva questions, so each choice carries its reason.

> **Specification note.** The module brief names an **Arduino Uno** as the board without networking
> ("the Arduino Uno has no network capabilities… establish connectivity between the Arduino Uno and the
> ESP32"). The build uses an **Arduino Nano ESP32** as the controller instead. Functionally the shape
> the brief asks for still exists — a non-networking control board talking to an ESP32 over UART — but
> the part name differs, and the Nano ESP32 *does* have WiFi, so the brief's premise is weaker than it
> reads. Say that plainly in the viva rather than hoping nobody notices; §2 keeps the Uno variant on
> record so the alternative is documented rather than lost.

## 2. Physical link

**UART, 115200 baud, 8N1, two signal wires plus common ground.** Both boards are 3.3 V, both are
ESP32-S3, so there is **no level shifting and no divider** — a straight crossed connection.

| Board | Link object | Pins | Notes |
|---|---|---|---|
| Nano ESP32 — local controller | `Serial1` | pin printed **RX0 = GPIO0** (RX), **TX1 = GPIO1** (TX) | bound explicitly: `LINK.begin(115200, SERIAL_8N1, 0, 1)`; `Serial` is USB CDC, so USB debug and the link coexist |
| Nano ESP32 — bridge / MQTT | `Serial1` | pin printed **RX0 = GPIO0** (RX), **TX1 = GPIO1** (TX) | same explicit binding; `Serial2` is unnecessary and unused |

**Pin mapping was measured on the actual boards on 22 Nov, not assumed from the official diagram.**
Arduino's ABX00083 pinout PDF prints D0/RX0 = GPIO44 and D1/TX0 = GPIO43, but *these two boards*
are silkscreened `RX0` / `TX1` and electrically use **GPIO0 / GPIO1** — the native ESP32 numbering.
The controller was transmitting on GPIO43 and the bridge listening on GPIO44 and saw nothing; a
self-loopback probe showed GPIO1 echoing a full message, and a scan on the bridge found the beacon
on GPIO0. With `LINK.begin(115200, SERIAL_8N1, 0, 1)` on both ends, frames crossed immediately.
Report this as a measured hardware difference, not a design change.

```
Controller D1 (TX) ──────▶ Bridge D0 (RX)
Controller D0 (RX) ◀────── Bridge D1 (TX)
GND ────────────────────── GND
```

**Cross the wires.** Each board's transmit goes to the other's receive. If you wire TX→TX you get
nothing on either monitor and it looks like dead firmware.

Power each board from its own USB and share ground only. Do not power one board from the other's
`3V3` pin — two USB supplies plus a shared ground is the arrangement that has already been bench-tested.

**Baud is 115200 on both sides.** It is one `#define` compiled by both sketches; a mismatch is the most
common cause of "garbled nonsense" and costs an hour to find.

### Why not the Uno variant (kept on record)

If the controller ever has to be an **Arduino Uno** — for example if the tutor rules that the brief's
"Arduino Uno" is literal — the link becomes: `AltSoftSerial` on Uno **D8 (RX) / D9 (TX)** (D0/D1 belong
to the Uno's USB chip and must not be used), baud **19200** (a 16 MHz AVR soft serial will not hold
115200), and a **1 kΩ / 2 kΩ divider** on the Uno's TX line because 5 V into an ESP32-S3 pin is out of
spec. That is a half-day change, not a redesign, and it is worth being able to say so in the viva.

### Why not a DevKitC (a note on the earlier draft)

`v0.2` named an ESP32-DevKitC as the bridge. That board is not in the build. It was the technically
tidier split — the radio on a chip that is not also running the control loop — and its `Serial1`
default pins (GPIO9/10) are tied to flash, hence `Serial2` there. Two Nano ESP32s delivers the same
separation of concerns with boards the team actually has, and gives a simpler link: same voltage,
same UART, no adapter.

### Why UART and not I2C

I2C is a reasonable candidate in principle (the Connectivity deck says as much), but a UART link needs
no addressing, no bus arbitration and no clock-line pull-ups, and it leaves both boards' I2C buses free
for the pH probe and for whatever David adds. Two ESP32s also make UART the obvious choice: it is
point-to-point hardware on both sides, with nothing to configure and nothing to share.

### Why text frames on the wire, JSON only above it

JSON is right for MQTT; on a 20 cm UART it costs bytes, nesting and an escaping rule, and a
truncated JSON object is harder to resync than a line ending in `\n`. Text `key=value` frames are
readable in a serial monitor and re-sendable by hand during the demo. The bridge owns the JSON
translation, once, in one place.

### The alternatives, side by side

Four decisions define this subsystem, and each one had a defensible alternative. The marks for design
live in knowing why the alternative lost, not in the diagram of the winner.

| Decision | Alternative rejected | Why it lost here | What choosing it would have cost |
|---|---|---|---|
| **UART**, three wires, 115200 8N1 | **I2C** | Open-drain bus with pull-ups, shared with the pH probe and whatever the sensors lead adds. One slave that clock-stretches or resets mid-transaction hangs the bus, and a single corrupted bit desynchronises every following byte in that transaction | A bus failure taking down the pH probe and the link together; firmware to recover a hung bus |
| | **SPI** | Needs four wires plus a chip-select and a clock, gives no message boundaries of its own, and buys bandwidth this link never uses | Framing still written by hand, with more pins and no isolation benefit |
| **ASCII `key=value` frames** | **JSON on the wire** | Parsing needs a dynamic-allocation library (`ArduinoJson` / `malloc`), which fragments the heap over a multi-hour run on a board that also runs control loops; a full telemetry object is roughly 140 bytes against 74 | Heap monitoring as a new failure mode, and twice the bytes on the wire for no gain |
| | **Binary, COBS-framed struct** | Saves about 40 bytes per frame on a link running at 1.4% utilisation, and nothing at the bench is readable without a decoder — during a demo, the link cannot be inspected with a serial monitor | Every field change rebuilt in lockstep on both boards; no hand-testable frames |
| **96-byte frame, 86-byte payload** | **Unbounded line length** | A receiver with no ceiling has to guess how much memory a stranger's frame may take, and a long line is the commonest way a UART parser dies | A parser that can be overrun by noise |

**Why ASCII, in the order the arguments actually hold.** Steady state is two telemetry frames and one
heartbeat per second: `2 × 74 + 16 = 164` bytes/s against 11,520 bytes/s at 115200 8N1 — **1.42%**,
under 250 bytes/s even with a command being retried. That settles *bandwidth* and nothing else: "we had
room" is not a reason, it only removes the counter-argument. The reasons are:

1. **The parse is deterministic and allocation-free.** A fixed 89-byte stack buffer, one pass of
   `strchr`/`strtol`/`strtof`, no `malloc`, no `String`, no `std::string`. A packed binary struct would
   need either `reinterpret_cast` over unaligned struct fields — fragile across compiler padding and
   endianness — or a serialisation library, which is code to trust plus heap to fragment. On a board
   also running control loops, "no heap" is a safety property, not an optimisation.
2. **Schema evolution across nine people.** If the pH lead adds `ph_cal_state` in week 9, an ASCII key
   is appended and every existing key keeps its meaning. With a positional struct both firmwares must
   be rebuilt and reflashed in lockstep, or the fields silently shift and the values are plausible and
   wrong. Nine people, one fortnight, no shared CI: that is the failure mode to design out.
3. **Observability with no tooling.** Anyone on the team — including the EEE half, who do not read C —
   can clip a USB-UART adapter across the two wires and read live frames during integration, or send a
   frame by hand from a serial monitor. With a binary format both of those need a decoder.
4. **And only then, cost.** ASCII is roughly four times the wire time of a packed struct: 74 bytes is
   6.4 ms at 115200 8N1 where a 20-byte binary frame would be 1.7 ms, against a tightest deadline of
   100 ms. The efficiency is given up in exchange for the three properties above, and the trade is
   quantified rather than hidden.

## 3. Frame format

```
$<TYPE><SEQ>,<key=value>[,<key=value>...]*<CRC8>\n

$T17,temp=32.40,temp_sp=33.00,ph=6.82,rpm=910,rpm_sp=900,heat=1,stir=1*C2
$C18,act=heat,val=33.0*59
$A18,ok*EB
```

| Part | Rule |
|---|---|
| `$` | start of frame; anything before it is discarded (resync) |
| `TYPE` | one char: `T` telemetry, `C` command, `A` ack, `E` error, `H` heartbeat |
| `SEQ` | 0–255, incremented per frame, wraps; lets the receiver spot loss and match acks |
| payload | comma-separated `key=value`; ASCII digits/`.`/`-` only; no spaces |
| `*CK` | CRC-8 (poly `0x07`, init `0x00`) over everything between `$` and `*`, 2 uppercase hex chars |
| `\n` | end of frame; `\r` ignored |

Limits: **96 bytes per frame**, of which **at most 86 may be payload**, and **10 key/value pairs**. The
fullest telemetry above is 74 bytes including its start character and newline. Longer frames are
rejected as `err=len`.

The 86 is arithmetic, not a guess: `MAX_FRAME` (96) minus the widest header (`$T255,` = 6 bytes) minus
the trailer (`*FF\n` = 4 bytes) leaves 86. A `static_assert` in the header now enforces it, because an
earlier draft of this paragraph said 88 — which does not fit, and would have been refused at send time
rather than truncated, but would still have been a stated ceiling the code disagreed with.

Why it matters at all: the widest plausible telemetry payload is 75 characters
(`temp=-127.00,temp_sp=100.00,ph=-14.00,rpm=-30000,rpm_sp=30000,heat=1,stir=1`, a disconnected probe at
full negative scale). The earlier 72-byte buffer was three bytes short of that, and because `snprintf`
truncates silently the frame would have gone out with a *correct* CRC over *truncated* text — a fault a
checksum cannot catch and a bench test with nominal values never shows. Host test 11 pins the case.

### Why a CRC when the wire is 10 cm

Line noise on a breadboard is real (motor switching, pump kickback), and a checksum turns silent
corruption into a detectable, countable event — which is also the evidence for the report's testing
section.

## 4. Message catalogue

### Telemetry `T` — controller → bridge, every 500 ms

```
$T<seq>,temp=<°C>,temp_sp=<°C>,ph=<pH>,rpm=<rpm>,rpm_sp=<rpm>,heat=<0|1>,stir=<0|1>*CK
```

| Key | Unit / precision | Source |
|---|---|---|
| `temp` | °C, 0.1 (spec 25–35 °C, ±0.5) | heating subsystem |
| `temp_sp` | °C, 0.1 — current setpoint | local loop |
| `ph` | pH, 0.01 (spec 3–7) | pH subsystem |
| `rpm` | rpm, integer (spec 500–1500, ±20) | stirring subsystem |
| `rpm_sp` | rpm, integer | local loop |
| `heat` / `stir` | 0/1 — actuator actually energised | drivers |

Measured **and** setpoint together is deliberate: the dashboard can show tracking error rather than a
number with no context, and the data-analysis lead gets both series for anomaly detection without a
second message type. Unknown keys are ignored by the receiver, never fatal — that is what lets
subsystem owners add fields without breaking the link.

### Command `C` — bridge → controller

```
$C<seq>,act=<heat|stir|ph_cal|ph|all_off>,val=<numeric>*CK
```

| `act` | `val` | Accepted | Effect |
|---|---|---|---|
| `heat` | target °C | **25.0 – 35.0** | heater setpoint; local PI loop drives it |
| `stir` | target rpm | **500 – 1500** | stirrer setpoint |
| `ph_cal` (or `ph`) | target pH | **3.0 – 7.0** | pH setpoint; arms the dosing pumps (the dashboard sends its pH target under this name; no buffer calibration is implemented) |
| `all_off` | `0` | — | safe state, used on heartbeat loss and at the end of the demo |

`val` outside range ⇒ `err=range`, previous setpoint held. Bounds live in one `#define` block so the
dashboard and the controller cannot disagree about what is legal.

### Ack `A` — controller → bridge, within 100 ms

`$A<seq>,ok` or `$A<seq>,err=<crc|len|type|range|busy|unsupported>`. Echo the command's `SEQ` — that
is how the bridge knows *which* command failed, and the retry logic keys on it.

### Heartbeat `H` — both directions, every 1 s

```
controller → bridge   $H<seq>*CK                     proves the controller is alive
bridge → controller   $H<seq>,cloud=<0|1>*CK         proves the UART is alive AND whether the bridge has a broker
```

Two faults, one frame. Silence on the wire means the link died. A frame arriving with `cloud=0` means
the link is fine but the bridge has lost its uplink — the UART keeps running, the dashboard cannot see
or command the plant, and nothing on the local side is aware unless this field says so. A bare
`$H<seq>*CK` (no `cloud=` key) stays legal, so an older bridge cannot break a newer controller; absent
means unknown.

**Failsafe thresholds are deliberately unequal, and the gap is the design:**

| Threshold | Who acts | What happens | Why this number |
|---|---|---|---|
| 3 s with no frame | bridge | publishes retained `link=down`; sends `all_off` best-effort | early warning, so a human sees the fault before hardware does |
| 5 s of silence | controller | `control_allOff()`, `safeState = true` | the board holding the heater output protects it without needing the other board alive |
| safe state until | controller | an explicit `heat` or `stir` command clears it | a heartbeat or a reconnection must **not** silently re-arm a heater that tripped |

The two-second gap is what makes the pair useful: the dashboard learns the link is down while the
controller is still inside its own timeout, so a spurious trip can be attributed to a real fault
rather than discovered after the fact. **A bioreactor that cannot be commanded must not keep heating**
— and that is why the failsafe lives on the controller, not on the board with the network.

**Cloud outage is a separate policy from link loss, and it is not a binary choice.** A dead broker is
not a dead plant: the local loops are still closed and still holding setpoint, so the controller does
*not* enter the safe state on `cloud=0` at zero delay. It records the transition
(`cloud_changed(up, outageMs)` in `nano_side.ino`) and leaves the threshold to the heating lead.

> **Open decision D7 (heating lead + software lead) — three options, and the middle one is the
> recommendation:**
>
> 1. **Hold indefinitely.** Cheapest, and wrong once stated plainly: with the dashboard blind, the only
>    thing standing between a stuck heater and a boiled vessel is an operator who can no longer see the
>    plant. A thermistor that fails *in range* — detached, reading ambient forever while the heater is
>    pinned at full duty — produces exactly the reading the controller is trying to achieve, and no
>    local check notices.
> 2. **Trip immediately** (gate the heartbeat on `mqtt.connected()`). Any WiFi hiccup stops the plant;
>    process availability loses to a two-second blip.
> 3. **Recommended — bounded grace.** Hold setpoint for `CLOUD_GRACE_MS` (proposed 30 s), then
>    `control_allOff()` and `safeState = true`, with the stirrer left at a low baseline so the vessel
>    does not stratify. Thirty seconds comfortably covers a broker reconnect — the bridge retries every
>    2 s — while capping how long the plant can run unsupervised and uncommandable.
>
> All three need the same mechanism, which is already in place: the hook receives the outage length,
> so the policy is a few lines in one function and the threshold is a `#define` rather than a redesign.
>
> **The gap this exposes, and it is bigger than the policy:** there is no over-temperature cutout
> independent of the link anywhere in the design. Every option above assumes a runaway is either
> visible on the dashboard or caught by software running on the same board it is protecting. The
> heating subsystem needs one regardless — a hardware thermostat, or a firmware guard that trips above
> the permitted setpoint range and does not depend on the link, the bridge or the broker.

## 5. Rules the receiver must obey

1. Drop bytes until `$` — never parse mid-frame.
2. Bad CRC ⇒ reject, count it, **do not** ack.
3. **200 ms buffer timeout:** an incomplete frame is discarded and the buffer reset; a truncated
   frame must never block the next one.
4. Duplicate `SEQ` for the same `TYPE` within 1 s ⇒ already handled, drop silently (retries expected).
5. Never block. Send and return; let the 100 ms ack timer do the waiting.
6. Unknown `key` or `act` ⇒ ack `unsupported`, keep running.

## 6. The seam to MQTT (bridge + dashboard leads)

Not mine to dictate, but it must be written down or two people invent it. **Measured 22 Nov:** the
bridge publishes valid JSON (quoted keys; `null` for non-numeric values such as unimplemented sensor
readings) to `bioreactor/cseee02/telemetry`; `mosquitto_sub` + `json.loads` parsed 11/11 messages.
The `ts` field is `millis()` on the bridge, not ISO 8601 as the original proposal said — settle that
with the dashboard lead before the report is final.

| Direction | Topic | Payload |
|---|---|---|
| Controller → cloud | `bioreactor/cseee02/telemetry` | JSON object with the `T` keys plus `ts` (ISO 8601) and `seq` |
| Cloud → controller | `bioreactor/cseee02/cmd` | `{"act":"heat","val":33.0}` — same keys as the `C` frame |
| Bridge health | `bioreactor/cseee02/status` | retained `{"link":"up|down","last_error":"…"}` |
| Bridge LWT | `bioreactor/cseee02/status` | retained `{"link":"down","reason":"bridge_offline"}` |

Two practical notes for the bridge implementation. PubSubClient's default buffer is 256 bytes and a
`T` frame is 73, so one JSON copy fits — but raise `setBufferSize()` before adding long keys. And
publish **off the ack-free path**: if the broker is unreachable the UART link must keep running, so
a failed publish must never block the read loop.

## 7. Test plan (feeds the report's testing section)

| Test | Pass condition |
|---|---|
| Round trip, all 5 frame types | re-encoded frame matches byte for byte |
| Single-bit flip in payload | rejected as `crc`, counter increments, link keeps working |
| Frame cut in half, then a good one | bad one discarded, good one parses within 200 ms |
| 1000 back-to-back telemetry frames | zero false rejects, no buffer overflow |
| Command outside range (`heat=95`, `stir=200`) | `err=range`, setpoint unchanged |
| Pull the **bridge's** USB mid-run (link loss) | **controller** safe-states within 5 s on heartbeat timeout, heater de-energised; link resumes on reconnect without a reflash |
| Pull the **controller's** USB mid-run | bridge publishes `link=down` retained; dashboard shows it rather than stale data |
| Broker offline for 60 s | UART telemetry unchanged and never stalls; bridge starts sending `cloud=0` within 1 s; controller **stays in RUN** (safe state is for a dead wire, not a dead broker) unless D7 is decided the other way; dashboard shows the outage rather than stale data |
| Worst-case telemetry value | a disconnected probe reporting full negative scale still produces one intact frame |
| No-gap frames | a `C` frame sent with 0 ms gap after a `T`, and a truncated frame with no `\n` followed immediately by a valid `$C…` | the good frame still parses with no character eaten; the `$` resync recovers and the bad fragment is counted |
| Full-duplex under load | 10 commands/s in while the controller sends `T` at 2 Hz and `H` at 1 Hz, with WiFi and MQTT genuinely connected and publishing | p99 ack latency inside 100 ms; no command dropped or executed twice |
| Asymmetric reboot | power-cycle the controller with the bridge running, then the bridge with the controller in safe state | boot-ROM chatter on the link is counted as rejections, not parsed into a stuck state; the bridge never reports `link=up` while the controller sits in safe state |
| Command burst | five `C` frames inside 10 ms, as if an operator dragged a slider | each gets its own ack — `ok` or `busy` — echoing its SEQ; none silently dropped when the RX FIFO fills |

**One consequence of the measured pin choice.** RX0 is GPIO0, a boot-strapping pin: held LOW at reset
it drops the board into ROM download mode. The link drives the *other* board's GPIO1 (idle HIGH), so
normal operation is safe, but the asymmetric-reboot row above is the test that proves it — a fresh
boot may put non-frame text on the wire, and rule 1 (drop bytes until `$`) is what deals with it.

## 8. Open decisions (needed before firmware)

- [x] Pin map **measured** — printed RX0/GPIO0 and TX1/GPIO1 on both Nano ESP32s, crossed TX/RX, 115200 8N1, no divider; first frames received 22 Nov.
- [ ] Telemetry rate: 2 Hz continuous enough for the anomaly work, or 10 Hz bursts on demand?
- [ ] Does the dashboard need an explicit `act=ph_cal` flow, or is calibration bench-only?
- [ ] Who owns the JSON shape in §6 — bridge lead or dashboard lead? (Recommendation: bridge.)
- [ ] Does the controller keep a short ring buffer so a 60 s broker outage does not lose telemetry?
- [ ] Does the tutor accept an **Arduino Nano ESP32** as the brief's "Arduino Uno" side? (See §1 note.)
- [ ] **D7 — cloud-outage policy.** Recommendation: hold setpoint, alarm, operator re-arm on reconnect; rejected: gate the heartbeat on the uplink so a broker outage trips the failsafe. Heating lead + software lead to decide (see §4). The mechanism ships either way: `cloud=` in `H`, `cloud_changed()` on the controller.
- [x] Payload ceiling raised 72 → 86 (the honest arithmetic) so a worst-case telemetry frame cannot be
      silently truncated (§3). Pinned by host test 11 and a `static_assert`; both sketches recompiled.

---

Reference implementation and firmware: `reference/frame.py` (executable tests) and `firmware/`
(`comms_protocol.h`, `nano_side.ino` = controller, `devkit_bridge.ino` = bridge — the filename is a
leftover from the DevKitC draft). Ranges and precisions come from the team's Whole System Block
Diagram; if that changes, change it here first.
