# Report figures — communications subsystem (CSEEE 02)

Four diagrams for the report's subsystem section, a fifth kept for the design freeze, and the script
that turns a bench log into the test figures. Nothing here is measured data: the drawings describe the
design, and the two test figures cannot exist until the boards have carried frames.

Which of these goes in the report is set out in `CAPTIONS.md` — `f5_wiring` does not; it is a sentence
about three wires in the text, and a pin table for the team.

## Files

| File | What it is |
|---|---|
| `make_figures.py` | generates the five SVGs. Edit this, not the SVGs |
| `build.sh` | runs `make_figures.py`, then rasterises every SVG to PNG at 3× with headless Chrome |
| `f1_comms_slice.svg/.png` | where the link sits in the system, with the ownership boundary |
| `f2_frame_format.svg/.png` | byte layout of a frame + a worked example |
| `f3_command_path.svg/.png` | sequence diagram, command down and ack back inside 100 ms |
| `f4_link_loss_fsm.svg/.png` | the two state machines for link loss and safe state |
| `f5_wiring.svg/.png` | the three wires between the boards — design-freeze artifact, not a report figure |
| `plot_bench.py` | bench log → test figures and the operational-test table |
| `CAPTIONS.md` | paste-ready captions and lead-in sentences for each figure |
| `sample/` | synthetic fixtures proving `plot_bench.py` runs. **Not results** — every output carries a SAMPLE watermark |

## Rebuilding

```sh
./build.sh                      # regenerate all five drawings + PNGs
```

SVG is the source of truth; PNGs are for pasting into Word at print resolution. Both are 300-odd dpi
at 16 cm width.

## The test figures

Do the bench session, save the CSVs into `bench/`, then:

```sh
python3 plot_bench.py --dir bench
```

Inputs (column names matter):

- `ack.csv` — `seq,cmd,ack_ms,ok` — one row per command you send during the command-path test
- `soak.csv` — `t_s,frames,crc_rejects,timeouts` — cumulative counters sampled during the soak
- `tests.csv` — `test,procedure,expected,result` — one row per test in the protocol's test plan

Outputs: `fig_ack_latency.svg`, `fig_soak.svg`, `tests_table.md`. With no CSVs present the script
says so and writes nothing, rather than drawing an empty frame.

`--sample` adds the diagonal watermark. Reach for it when experimenting; never when producing
something for the report.

## Two rules from the module's template that these follow

- Every figure is cited in the body text and carries a descriptive caption underneath — `CAPTIONS.md`
  has both, per figure.
- Graphs carry axis labels and units and **no title inside the image**; the caption names the figure.
  That is why nothing here has a heading except a short one-line label at the top of the drawing.
