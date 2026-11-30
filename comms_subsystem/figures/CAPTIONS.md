# Figure captions and in-text references — communications subsystem

Paste-ready. The module template requires every figure to be **cited in the body text** and to carry a
**descriptive caption below it** (graphs: axis labels and units, no title inside the image — the
caption does that job).

**Four figures belong in the report, not five.** In a 1.2-page subsection inside a nine-page report, the
wiring diagram is three straight lines and reads as padding — it is a sentence ("three wires: D1→D0,
D0←D1, common ground, 115200 8N1") and a pin list, not a figure. `f5_wiring` stays in this folder as the
design-freeze artifact that David wires against.

**Renumber before you paste.** In the assembled report the whole-system diagram in the Introduction is
Figure 1, so these four land as Figures 2–5 in whatever order the section uses them. Word will not do
this for you if you paste the file, so fix the numbers once the section order is settled.

| File | In the report? | Suggested number | Suggested place |
|---|---|---|---|
| `f1_comms_slice.svg/.png` | yes | Figure 2 | start of §2.x, after the one-sentence statement of what the subsystem does |
| `f2_frame_format.svg/.png` | yes | Figure 3 | §2.x, frame format |
| `f3_command_path.svg/.png` | yes | Figure 4 | §2.x, command path / acknowledgement |
| `f4_link_loss_fsm.svg/.png` | yes | Figure 5 | §2.x, failure behaviour and safe state |
| `f5_wiring.svg/.png` | **no** — one sentence instead | — | design-freeze pin table for the team, not a report figure |

---

## Figure 2 — `f1_comms_slice`

> **Figure 2.** Position of the communications subsystem within the bioreactor control system. The
> controller board holds the sensors, drivers and heater output, runs the local control loops and
> enforces both failsafe thresholds; the bridge board converts between text frames on the UART link and
> JSON published over MQTT. The dashed line marks the boundary of this subsystem.

Lead-in sentence: *"The subsystem occupies one link in the chain between the vessel and the operator,
and its responsibility is bounded on both sides (Figure 2)."*

## Not a report figure — `f5_wiring`

Kept for the design freeze and for David, who wires against it. The report says, in one sentence:
*"The link is three wires — each board's transmit to the other's receive, plus a common ground — at
115200 baud, 8N1, with no level shifting because both boards are 3.3 V."*

## Figure 3 — `f2_frame_format`

> **Figure 3.** Structure of a single frame. Each frame is self-delimiting: it begins with a start
> character, carries a sequence number and comma-separated key/value pairs, and ends with a CRC-8
> checksum covering every byte between the start character and the checksum marker.

Lead-in sentence: *"Every message on the link has the same shape, which is what allows one parser to
serve all five message types (Figure 3)."*

## Figure 4 — `f3_command_path`

> **Figure 4.** Path taken by a single operator command, from the dashboard through the broker and the
> bridge to the actuator, with the controller acknowledging within 100 ms. The acknowledgement echoes
> the command's sequence number so a retry can be matched to its original request.

Lead-in sentence: *"A command crosses four interfaces before an actuator moves, and the return path
carries evidence of each one (Figure 4)."*

## Figure 5 — `f4_link_loss_fsm`

> **Figure 5.** Failure behaviour of each board when the link goes silent. The bridge declares the link
> down after 3 s without a frame, so the operator sees the fault before anything trips; the controller
> independently de-energises the heater after 5 s of silence, and also after 30 s of a cloud outage
> while frames are still arriving (the recommended cloud-outage policy, open decision D7). Once in the
> safe state the controller needs an explicit heat or stir command to resume — a heartbeat or a
> reconnection alone leaves the heater off.

Lead-in sentence: *"The two boards treat silence differently on purpose, and the difference is the
design decision worth defending in the viva (Figure 5)."*

---

## Figures 6 and 7 — the test results (not yet drawable)

These two are generated from the bench log by `plot_bench.py`; there are no numbers in this folder
until the bench session has actually been run. Do not paste a placeholder.

> **Figure 6.** Acknowledgement latency for each command issued during the command-path test, against
> the 100 ms specification. Filled markers acknowledged inside specification; open markers missed it or
> were not acknowledged.

> **Figure 7.** Cumulative CRC rejections and buffer timeouts during the one-hour soak test. The
> subsystem passes its acceptance criterion if both counts remain zero.

And the operational tests go in a **table**, not a graph — the template's own guidance says tables are
the right form for system-operation tests. `plot_bench.py` writes `tests_table.md` from the same log.
