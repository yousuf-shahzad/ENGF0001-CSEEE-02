# Controller board pin allocation — proposal (unconfirmed)

Board: Arduino **Nano ESP32**, controller (`3C8427C3E3B8`). This is the board that runs
`comms_subsystem/firmware/nano_side.ino` and holds the local control loops.

Status: **settled for wiring.** Comms rows are measured. The stirring, pH and pin-reallocation rows
were decided by Wasay on 7 Dec 2026 so the team can wire before the demo; David still owns the
board-wide allocation and can revise anything here.

| Pin (silkscreen) | GPIO | Owner | Signal | Source | Status |
|---|---|---|---|---|---|
| RX0 | GPIO0 | comms | UART link RX (from bridge) | `nano_side.ino` `LINK_RX = 0` | **measured 22 Nov** |
| TX1 | GPIO1 | comms | UART link TX (to bridge) | `nano_side.ino` `LINK_TX = 1` | **measured 22 Nov** |
| D2 | GPIO5 | stirring | hall-effect RPM sensor, `INPUT_PULLUP`, RISING ISR | `stirring_control.ino` `hallPin = 2` | sketch; verify wiring |
| D6 | GPIO9 | heating | heater MOSFET gate (IRLB8748 via 100 ohm, 10k gate to GND), 20 kHz PWM | `nano_side.ino` `HEAT_PIN = D6` | **assigned 9 Dec**, verify wiring |
| D8 | GPIO17 | pH | alkali pump | pH code `AlkaliPump = 8`; `nano_side.ino` `PH_ALKALI_PIN = D8` | **9 Dec: D8 per the pH code** (was proposed D5); verify wiring |
| D9 | — | pH | acid pump | `PH sensor.ino` `AcidPump = 9` | **decided 7 Dec: pH keeps D9** |
| D10 | GPIO21 | stirring | MOSFET gate, stirrer motor, PWM | `stirring_control.ino` `motorPin = 10` | **decided 7 Dec: released from pH to stirring** |
| A0 | — | pH | SEN0161 analog output | `PH sensor.ino` `SensorPin A0` | confirmed 7 Dec: not the link TX |
| A1 | GPIO2 | heating | thermistor divider: 10k from 3V3, 10k NTC to GND | `nano_side.ino` `THERM_PIN = A1` | **assigned 9 Dec**, verify wiring |
| D3, D4, D5, D7, D11, D12 | — | — | unassigned | — | free, nothing in the repo uses them |

The heater was tested on an ESP32-WROVER DevKitC (GPIO26 gate, GPIO32 thermistor), pins the Nano ESP32
does not have. On 9 Dec it moved into `nano_side.ino` on **D6** (gate) and **A1** (thermistor); A2 was
avoided because it is a strapping pin (GPIO3). Leonardo/David can still move either.

## Why this table exists

`stirring_control.ino` and `PH sensor.ino` both claimed **D10** — the stirrer's MOSFET gate and the
alkali pump respectively. Two outputs on one pin is a short through whichever driver is active, not a
software bug. The 7 Dec decision gives D10 to stirring and leaves pH on D9.

## Open items

1. **Alkali pump moved to D5** (7 Dec). `PH sensor.ino` now has `AcidPump = 9`, `AlkaliPump = 5`.
   Nothing else in the repo claims D5. If Tony's build is measurement-only after all, D5 frees up again
   and the pump code can be deleted.
2. **Both sketches are Uno-era.** `PH sensor.ino` is headed `Arduino: Uno / Kora328` and
   `stirring_control.ino` talks text over `Serial` expecting "the other Arduino". Their D-numbers are
   AVR pin numbers; on the Nano ESP32 only the silkscreen labels coincide. Porting into
   `nano_side.ino`'s hooks is where that gets resolved, not by rewiring.

## Consequences for firmware

- `nano_side.ino`'s subsystem hooks are still stubs (`sensors_rpm()` returns `NAN`,
  `control_setStir()` empty), so none of the rows above are driven today. Wiring them changes nothing
  until the loops are ported in.
- Failsafe is 5 s of heartbeat silence → `control_allOff(); safeState = true`. What "off" means for the
  stirrer (0 rpm, or a low baseline so the vessel does not stratify) is open decision D7.
