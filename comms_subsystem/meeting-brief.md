# CSEEE 02 — implementation plan input (communications workstream)

For the team meeting, **Fri 6 Nov 2026**. Owner: Arduino↔ESP32 communication leader.
Architecture: Nano ESP32 = local controller, DevKitC = ESP32 Bridge / MQTT client (team block diagram).
Read time: 3 minutes. Gantt rows are in `gantt-comms.csv`, importable as-is.

---

## 1. What is settled, and what the plan still needs

D1–D3 are answered by the block diagram: **both boards are on the testbed**, Nano ESP32 controls,
DevKitC bridges to MQTT over UART. That removes the two biggest unknowns — there is no Uno, so no
single-UART contention, no SoftwareSerial, and no level shifting (both boards are 3.3 V).

| # | Decision | Status | Needed by |
|---|---|---|---|
| D1 | Which boards are on the testbed | **settled** — two Nano ESP32s: controller `3C8427C3E3B8`, bridge `E4B063AF95A4` | — |
| D2 | Link method | **settled + bench-tested** — UART 115200 8N1, `Serial1` on pins printed RX0/GPIO0 and TX1/GPIO1 on both boards; two crossed wires + GND | — |
| D3 | pH probe bus | **released** — I2C is free either way, so it no longer constrains the link | — |
| D4 | **Telemetry rate**: 2 Hz continuous, or 10 Hz bursts | open | by Wed 18 Nov |
| D5 | **The MQTT seam**: topic names, JSON keys, retained status/LWT | open — my §6 proposal needs one owner | by Wed 18 Nov |
| D6 | **Command set and limits**: heater 25–35 °C, stirrer 500–1500 rpm, `ph_cal`, `all_off` | open — confirm against the block-diagram spec | by Wed 18 Nov |

D4–D6 all freeze with spec v1.0 on Wed 18 Nov. My recommendations are in `PROTOCOL.md` §4 and §6.

## 2. What I hand the team, and when

- **Spec v0.2** — already written, matches the block diagram. Read it before the meeting if you are
  wiring anything.
- **Spec v1.0 frozen** — Wed 18 Nov. After that, changes are additive only (unknown keys are ignored
  by an old receiver, which is designed in).
- **Nano API** — `control_setHeat()` / `control_setStir()` / `control_allOff()` and the `sensors_*`
  hooks, so the stirring, heating and pH leads never touch frame code.
- **Bridge API** — MQTT topics + JSON shape for the dashboard and storage leads.
- **Test harness + results table** — the bench tests in `README.md`; this is the evidence for the
  report's Communication section.

## 3. What I need from other leads

| From | What | When |
|---|---|---|
| Stirring / heating / pH leads | Sensor reading: units, valid range, update rate, blocking or not | by Wed 11 Nov |
| Same | What a setpoint means in their subsystem, and the safe bounds | by Wed 11 Nov |
| Bridge/MQTT lead (co-owner) | Broker host, dashboard's expected JSON, who writes the LWT/status topic | by Wed 18 Nov |
| Dashboard lead | The exact command list a user can issue, and the labels they expect | by Wed 18 Nov |
| All | **Nobody talks to the UART directly.** Use the API | from tomorrow |
| Someone | Who physically holds the loan kit over reading week | tomorrow |

## 4. Workstream plan

Reading week 9–15 Nov has no sessions; week 6 starts Mon 16 Nov; demo Mon 14 Dec; report Fri 18 Dec 14:00.

| When | What | Done means |
|---|---|---|
| Fri 6 Nov | Spec v0.2 circulated; D4–D6 assigned owners | Team has the contract; nothing ambiguous in it |
| 9–15 Nov (reading) | Bench spike: wire both boards, telemetry, ack, corrupt frame, failsafe, broker-offline | Bench tests pass; numbers written down |
| 16–22 Nov (wk 6) | Real sensors in telemetry; spec v1.0 frozen | Teammates code against the API without asking me |
| 23–29 Nov (wk 7) | Command path dashboard → broker → bridge → Nano → actuator → ack, with retry | A dashboard button moves a real actuator |
| 30 Nov–6 Dec (wk 8) | Full integration; soak test starts (1 h continuous) | Zero unhandled CRC/timeout events over an hour |
| 7–13 Dec (wk 9) | Report Communication section drafted; demo script + canned-telemetry fallback | Draft in the template; fallback rehearsed |
| 14 Dec | Demo | Link survives the viva; failures explained, not hidden |
| 18 Dec | Final report | Section in; numbers consistent with the test log |

## 5. Risks in this workstream (for the team risk register)

| Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|
| Baud/pin mismatch found on the day | medium | high | Both are `#define`s in one shared header; bench test proves them first |
| Wrong DevKitC UART (`Serial1` is tied to flash there) | medium | high | Use `Serial2` on GPIO16/17; pin map checked before wiring |
| Broker down during a demo | medium | **10% of the module** | UART keeps running regardless of MQTT; canned telemetry fallback rehearsed in week 9 |
| Two boards powered from one source / ground loop | low | medium | Separate USB per board, ground wire only |
| Dashboard assumes a different payload | medium | medium | D5 + D6 frozen 18 Nov; the spec is the single source |
| Robot noise corrupts frames | medium | low | CRC + counters; soak test quantifies it instead of guessing |
| Kit unavailable in reading week | medium | high | Name a holder tomorrow |

## 6. Ask for tomorrow, in one line each

1. **Pin map is measured, not assumed** — printed RX0/GPIO0 and TX1/GPIO1 on both boards; see PROTOCOL.md §2.
2. **Assign D4–D6 owners** so they land by 18 Nov; I will draft, they decide.
3. Put the comms rows in the Gantt as **one workstream**, with week 7's "dashboard moves a real
   actuator" as a hard milestone.
4. Agree the frame spec freezes 18 Nov, additive changes after.
5. Confirm **who owns the Nano firmware** — the subsystem loops live in my skeleton, and I should not
   be the only person who can edit it.
6. Name one person for the weekly meeting record — 6 of 7 needed or the whole team is penalised.

---

*Supporting files: `PROTOCOL.md` (the contract, v0.2), `reference/frame.py` and
`firmware/host_test.cpp` (executable tests, all passing), `README.md` (bench session),
`gantt-comms.csv` (the rows).*
