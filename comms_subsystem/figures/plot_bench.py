#!/usr/bin/env python3
"""Turn a bench test log into the report's testing figures and table.

Standard library only (no matplotlib on this machine), emitting SVG so the figures stay sharp in
print and can be edited afterwards. Rasterise with ./build.sh or paste the SVG into Word directly.

The point of this script is that the report's numbers come from the log file, not from anyone's
memory: you run the bench session, save the CSVs, run this, and paste the output. If the log is
empty the script says so and writes nothing.

Inputs (default directory: bench/)
  ack.csv    seq,cmd,ack_ms,ok        one row per command issued during the command-path test
  soak.csv   t_s,frames,crc_rejects,timeouts    cumulative counters sampled during the soak run
  tests.csv  test,procedure,expected,result     one row per test in the protocol's test plan

Outputs (written beside the inputs)
  fig_ack_latency.svg   ack latency per command, against the 100 ms specification
  fig_soak.svg          cumulative CRC rejects and timeouts over the soak
  tests_table.md        the operational-test table, ready to paste

Usage
  python3 plot_bench.py --dir bench
  python3 plot_bench.py --dir sample --sample     # draws a SAMPLE watermark; never use these in the report
"""

import argparse
import csv
import math
import os
import sys

INK = "#1a1a1a"
MUTED = "#5b6470"
GRID = "#dfe3e8"
SPEC = "#b3261e"
FONT = "DejaVu Sans, Liberation Sans, Arial, Helvetica, sans-serif"

W, H = 780, 470
LEFT, RIGHT, TOP, BOTTOM = 85, 30, 34, 78
PX0, PX1 = LEFT, W - RIGHT
PY0, PY1 = TOP, H - BOTTOM


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def nice_scale(vmax, n=5):
    """Clean tick step and axis top, so count axes never get duplicate labels."""
    if vmax <= 0:
        vmax = 1.0
    raw = vmax / n
    mag = 10 ** math.floor(math.log10(raw))
    step = 10 * mag
    for m in (1, 1.5, 2, 2.5, 3, 4, 5, 7.5, 10):
        if m * mag >= raw:
            step = m * mag
            break
    top = step * math.ceil(vmax / step)
    ticks, t = [], 0.0
    while t <= top + 1e-9:
        ticks.append(t)
        t += step
    return top, ticks


def fmtnum(v):
    return str(int(round(v))) if abs(v - round(v)) < 1e-9 else f"{v:.1f}"


def frame(body, sample=False):
    wm = ""
    if sample:
        wm = (f'  <text x="{W/2}" y="{H/2}" font-size="46" fill="#b3261e" fill-opacity="0.28" '
              f'text-anchor="middle" font-weight="bold" transform="rotate(-24 {W/2} {H/2})">'
              f'SAMPLE \u2014 NOT BENCH DATA</text>\n')
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">
  <rect width="100%" height="100%" fill="#ffffff"/>
  <g font-family="{FONT}" fill="{INK}">
{body}{wm}  </g>
</svg>
'''


def axes(xlab, ylab, xmax, ymax, xticks, yticks):
    """Plot frame with grid, ticks and axis titles. Returns (svg, x->px, y->px)."""
    s = []
    for yv in yticks:
        y = PY1 - (yv / ymax) * (PY1 - PY0)
        s.append(f'  <line x1="{PX0}" y1="{y:.1f}" x2="{PX1}" y2="{y:.1f}" stroke="{GRID}" stroke-width="1"/>\n')
        s.append(f'  <text x="{PX0-10}" y="{y+4:.1f}" font-size="11" text-anchor="end" fill="{MUTED}">{fmtnum(yv)}</text>\n')
    for xv in xticks:
        x = PX0 + (xv / xmax) * (PX1 - PX0)
        s.append(f'  <line x1="{x:.1f}" y1="{PY1}" x2="{x:.1f}" y2="{PY1+5}" stroke="{INK}" stroke-width="1.2"/>\n')
        s.append(f'  <text x="{x:.1f}" y="{PY1+20}" font-size="11" text-anchor="middle" fill="{MUTED}">{fmtnum(xv)}</text>\n')
    s.append(f'  <line x1="{PX0}" y1="{PY1}" x2="{PX1}" y2="{PY1}" stroke="{INK}" stroke-width="1.4"/>\n')
    s.append(f'  <line x1="{PX0}" y1="{PY0}" x2="{PX0}" y2="{PY1}" stroke="{INK}" stroke-width="1.4"/>\n')
    s.append(f'  <text x="{(PX0+PX1)/2}" y="{H-30}" font-size="12" text-anchor="middle">{esc(xlab)}</text>\n')
    s.append(f'  <text x="22" y="{(PY0+PY1)/2}" font-size="12" text-anchor="middle" '
             f'transform="rotate(-90 22 {(PY0+PY1)/2})">{esc(ylab)}</text>\n')
    return "".join(s)


def fx(v, xmax):
    return PX0 + (v / xmax) * (PX1 - PX0)


def fy(v, ymax):
    return PY1 - (v / ymax) * (PY1 - PY0)


def read_csv(path):
    if not os.path.exists(path):
        return None
    with open(path, newline="", encoding="utf-8") as fh:
        return [r for r in csv.DictReader(fh) if any((v or "").strip() for v in r.values())]


def ack_figure(rows, sample):
    lat = [(i + 1, float(r["ack_ms"]), (r.get("ok") or "").strip().lower() in ("1", "true", "yes", "ok"))
           for i, r in enumerate(rows)]
    if not lat:
        return None
    xmax = float(len(lat)) + 0.5
    ymax, yticks = nice_scale(max(120.0, max(v for _, v, _ in lat) * 1.15))
    xtick_step = max(1, int(xmax / 8))
    xticks = list(range(0, int(xmax) + 1, xtick_step))
    body = [axes("Command number (in the order the bridge sent them)", "Acknowledgement latency (ms)",
                 xmax, ymax, xticks, yticks)]
    # spec line at 100 ms
    ys = fy(100, ymax)
    body.append(f'  <line x1="{PX0}" y1="{ys:.1f}" x2="{PX1}" y2="{ys:.1f}" stroke="{SPEC}" '
                f'stroke-width="1.4" stroke-dasharray="7 5"/>\n')
    body.append(f'  <text x="{PX1-6}" y="{ys-8:.1f}" font-size="11" text-anchor="end" fill="{SPEC}">'
                f'100 ms specification</text>\n')
    for i, v, ok in lat:
        cx, cy = fx(i, xmax), fy(v, ymax)
        if ok and v <= 100:
            body.append(f'  <circle cx="{cx:.1f}" cy="{cy:.1f}" r="4" fill="{INK}"/>\n')
        else:
            body.append(f'  <circle cx="{cx:.1f}" cy="{cy:.1f}" r="4.5" fill="#ffffff" '
                        f'stroke="{SPEC}" stroke-width="1.8"/>\n')
    body.append(f'  <text x="{PX0+8}" y="{PY0+16}" font-size="11" fill="{MUTED}">'
                f'filled = acked inside spec; open = missed spec or not acked (n={len(lat)})</text>\n')
    return frame("".join(body), sample)


def soak_figure(rows, sample):
    pts = [(float(r["t_s"]) / 60.0, float(r["crc_rejects"]), float(r.get("timeouts") or 0))
           for r in rows]
    if not pts:
        return None
    xmax, _ = nice_scale(max(t for t, _, _ in pts), n=6)
    ymax, yticks = nice_scale(max(1.0, max(max(c, t) for _, c, t in pts) * 1.2))
    xtick_step = max(1, int(xmax / 8)) or 1
    xticks = list(range(0, int(xmax) + 1, xtick_step))
    body = [axes("Elapsed soak time (min)", "Cumulative count since the soak started",
                 xmax, ymax, xticks, yticks)]
    for idx, (key, label) in enumerate(((1, "CRC rejects"), (2, "buffer timeouts"))):
        poly = " ".join(f"{fx(t, xmax):.1f},{fy(v, ymax):.1f}" for t, v in ((p[0], p[key]) for p in pts))
        dash = ' stroke-dasharray="6 4"' if idx == 1 else ""
        body.append(f'  <polyline points="{poly}" fill="none" stroke="{INK}" stroke-width="1.8"{dash}/>\n')
        lx, ly = fx(pts[-1][0], xmax), fy(pts[-1][key], ymax)
        body.append(f'  <text x="{lx-8:.1f}" y="{ly-8:.1f}" font-size="11" text-anchor="end">'
                    f'{label}: {int(pts[-1][key])}</text>\n')
    body.append(f'  <text x="{PX0+8}" y="{PY0+16}" font-size="11" fill="{MUTED}">'
                f'zero rejects and zero timeouts is the pass condition</text>\n')
    return frame("".join(body), sample)


def test_table(rows):
    if not rows:
        return None
    out = ["| Test | Procedure | Expected | Result |", "|---|---|---|---|"]
    for r in rows:
        out.append("| {} | {} | {} | {} |".format(
            (r.get("test") or "").strip(), (r.get("procedure") or "").strip(),
            (r.get("expected") or "").strip(), (r.get("result") or "").strip()))
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", default="bench", help="directory holding ack.csv, soak.csv, tests.csv")
    ap.add_argument("--sample", action="store_true", help="watermark the output as sample data")
    a = ap.parse_args()

    d = a.dir
    made = []

    ack = read_csv(os.path.join(d, "ack.csv"))
    if ack:
        svg = ack_figure(ack, a.sample)
        p = os.path.join(d, "fig_ack_latency.svg")
        open(p, "w", encoding="utf-8").write(svg)
        made.append(p)
    elif ack is not None:
        print("ack.csv found but empty \u2014 nothing written", file=sys.stderr)

    soak = read_csv(os.path.join(d, "soak.csv"))
    if soak:
        svg = soak_figure(soak, a.sample)
        p = os.path.join(d, "fig_soak.svg")
        open(p, "w", encoding="utf-8").write(svg)
        made.append(p)

    tests = read_csv(os.path.join(d, "tests.csv"))
    if tests:
        p = os.path.join(d, "tests_table.md")
        open(p, "w", encoding="utf-8").write(test_table(tests))
        made.append(p)

    if not made:
        print(f"no input CSVs in {d!r} \u2014 run the bench session first, then point --dir at the log", file=sys.stderr)
        return 1
    for p in made:
        print("wrote", p)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
