# Controller board pin allocation — proposal (unconfirmed)

Board: Arduino **Nano ESP32**, controller (`3C8427C3E3B8`). This is the board that runs
`comms_subsystem/firmware/nano_side.ino` and holds the local control loops.

Status: **proposal.** Only the comms rows are measured and proven. Every other row is a claim
taken from a subsystem sketch and still needs David (sensors/actuators, who owns the board-wide
allocation) to confirm. Where a row says *verify*, it has not been checked against the physical board.

| Pin (silkscreen) | GPIO | Owner | Signal | Source | Status |
|---|---|---|---|---|---|
| RX0 | GPIO0 | comms | UART link RX (from bridge) | `nano_side.ino` `LINK_RX = 0` | **measured 22 Nov** |
| TX1 | GPIO1 | comms | UART link TX (to bridge) | `nano_side.ino` `LINK_TX = 1` | **measured 22 Nov** |
| D2 | GPIO5 | stirring | hall-effect RPM sensor, `INPUT_PULLUP`, RISING ISR | `stirring_control.ino` `hallPin = 2` | sketch; verify wiring |
| D9 | — | pH | pH pump output (acid pump in the sketch) | `PH sensor.ino` `AcidPump = 9` | **decided 7 Dec: pH keeps D9** |
| D10 | GPIO21 | stirring | MOSFET gate, stirrer motor, PWM | `stirring_control.ino` `motorPin = 10` | **decided 7 Dec: released from pH to stirring** |
| A0 | GPIO1? | pH | SEN0161 analog output | `PH sensor.ino` `SensorPin A0` | **blocked — see below** |
| D3–D8, D11, D12 | — | — | unassigned | — | free, nothing in the repo uses them |

There is **no heater assignment** here. No heater code is committed anywhere in this repo, so the
heater MOSFET/relay pin is Leonardo's to give; it belongs in `control_setHeat()` / `control_allOff()`.

## Why this table exists

`stirring_control.ino` and `PH sensor.ino` both claimed **D10** — the stirrer's MOSFET gate and the
alkali pump respectively. Two outputs on one pin is a short through whichever driver is active, not a
software bug. The 7 Dec decision gives D10 to stirring and leaves pH on D9.

## Open items

1. **The alkali pump lost its pin.** `PH sensor.ino` drives two pumps — `AcidPump = 9`,
   `AlkaliPump = 10` — for two-way pH correction. With D10 released, one of these is true and needs
   saying out loud:
   - pH is **measurement-only** in this build (the design brief only requires a pH range of 3–7), in
     which case delete the pump outputs and D9 is spare; or
   - pH **doses both ways**, in which case the alkali pump moves to one of D3–D8 and Tony owns that edit.
2. **`A0` may not be usable.** On a stock Nano ESP32 the analog pin `A0` is **GPIO1** — the same
   silicon pin this kit's boards use for the link's TX1. If that holds for these boards, the pH input
   cannot sit on A0 while the UART link is up, and it should move to A1/A2. Check with a meter or a
   test sketch before wiring the sensor.
3. **Both sketches are Uno-era.** `PH sensor.ino` is headed `Arduino: Uno / Kora328` and
   `stirring_control.ino` talks text over `Serial` expecting "the other Arduino". Their D-numbers are
   AVR pin numbers; on the Nano ESP32 only the silkscreen labels coincide. Porting into
   `nano_side.ino`'s hooks is where that gets resolved, not by rewiring.

## Consequences for firmware

- `nano_side.ino`'s subsystem hooks are still stubs (`sensors_rpm()` returns `NAN`,
  `control_setStir()` empty), so none of the rows above are driven today. Wiring them changes nothing
  until the loops are ported in.
- Failsafe is 5 s of heartbeat silence → `control_allOff(); safeState = true`. What "off" means for the
  stirrer (0 rpm, or a low baseline so the vessel does not stratify) is open decision D7.
