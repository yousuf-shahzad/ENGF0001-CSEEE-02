#!/usr/bin/env python3
"""Generate the five report figures for the ENGF0001 Challenge 2 communications subsystem.

Pure standard library: emits SVG so the figures are vector-crisp at any print size and can be
edited later. Rasterise to PNG with ./build.sh.

Figures
  f1_comms_slice.svg    system context of the comms slice, with the ownership boundary
  f2_frame_format.svg   byte layout of a frame, plus a worked example
  f3_command_path.svg   sequence diagram: dashboard command down to actuator, ack back
  f4_link_loss_fsm.svg  two coupled state machines for link loss / safe state
  f5_wiring.svg         physical link between the two boards

Run: python3 make_figures.py
"""

import os

OUT = os.path.dirname(os.path.abspath(__file__))

INK = "#1a1a1a"
MUTED = "#5b6470"
RULE = "#c9ced6"
FONT = "DejaVu Sans, Liberation Sans, Arial, Helvetica, sans-serif"
MONO = "DejaVu Sans Mono, Liberation Mono, Consolas, monospace"


def esc(s):
    return (s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;"))


def svg(w, h, body):
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">
  <defs>
    <marker id="ah" viewBox="0 0 10 10" refX="9.2" refY="5" markerWidth="6.5" markerHeight="6.5"
            orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{INK}"/></marker>
    <marker id="ahg" viewBox="0 0 10 10" refX="9.2" refY="5" markerWidth="6.5" markerHeight="6.5"
            orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{MUTED}"/></marker>
  </defs>
  <rect width="100%" height="100%" fill="#ffffff"/>
  <g font-family="{FONT}" fill="{INK}">
{body}
  </g>
</svg>
'''


def txt(x, y, s, size=13, anchor="start", weight="normal", fill=INK, mono=False, style=""):
    fam = f' font-family="{MONO}"' if mono else ""
    st = f' font-style="{style}"' if style else ""
    return (f'  <text x="{x}" y="{y}" font-size="{size}" text-anchor="{anchor}" '
            f'font-weight="{weight}" fill="{fill}"{fam}{st}>{esc(s)}</text>\n')


def rect(x, y, w, h, rx=6, fill="#ffffff", stroke=INK, lw=1.6, dash=None):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    return (f'  <rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{fill}" '
            f'stroke="{stroke}" stroke-width="{lw}"{d}/>\n')


def line(x1, y1, x2, y2, stroke=INK, lw=1.5, dash=None):
    d = f' stroke-dasharray="{dash}"' if dash else ""
    return (f'  <line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{stroke}" '
            f'stroke-width="{lw}"{d}/>\n')


def path(d, stroke=INK, lw=1.5, dash=None, start=False, end=True):
    """Polyline with arrowheads. d is an SVG path 'd' string."""
    da = f' stroke-dasharray="{dash}"' if dash else ""
    marks = ""
    if end:
        marks += ' marker-end="url(#ah)"'
    if start:
        marks += ' marker-start="url(#ah)"'
    return (f'  <path d="{d}" fill="none" stroke="{stroke}" stroke-width="{lw}"{da}{marks}/>\n')


def note(x, y, s, size=10.5, fill=MUTED, anchor="start"):
    return txt(x, y, s, size=size, anchor=anchor, fill=fill, style="italic")


# --------------------------------------------------------------------------------------------
# F1 — the comms slice in context
# --------------------------------------------------------------------------------------------
def f1():
    b = []
    W, H = 1100, 470
    b.append(txt(25, 40, "Communications subsystem \u2014 where the link sits in the whole system", 15, weight="bold"))
    b.append(note(25, 60, "Solid boxes are the two boards and the wire. Everything to the right of the dashed line belongs to other owners."))

    # boxes
    b.append(rect(25, 175, 150, 110))
    b.append(txt(100, 205, "Bioreactor", 12.5, "middle", "bold"))
    b.append(txt(100, 228, "heater \u00b7 stirrer", 10.5, "middle"))
    b.append(txt(100, 244, "pH probe \u00b7 pumps", 10.5, "middle"))
    b.append(txt(100, 268, "sensors + actuators", 9.5, "middle", fill=MUTED, style="italic"))

    b.append(rect(250, 150, 190, 155))
    b.append(txt(345, 178, "Controller", 13, "middle", "bold"))
    b.append(txt(345, 196, "Arduino Nano ESP32 (A)", 10.5, "middle"))
    b.append(line(268, 208, 422, 208, RULE, 1))
    b.append(txt(345, 228, "control loops", 10.5, "middle"))
    b.append(txt(345, 246, "sensors_* / actuators_*", 10, "middle", fill=MUTED))
    b.append(txt(345, 266, "holds the heater output", 10, "middle"))
    b.append(txt(345, 288, "failsafes: 5 s link, 30 s cloud (D7)", 9.5, "middle", weight="bold"))

    b.append(rect(610, 150, 190, 155))
    b.append(txt(705, 178, "Bridge", 13, "middle", "bold"))
    b.append(txt(705, 196, "Arduino Nano ESP32 (B)", 10.5, "middle"))
    b.append(line(628, 208, 782, 208, RULE, 1))
    b.append(txt(705, 228, "frame \u2194 JSON", 10.5, "middle"))
    b.append(txt(705, 246, "MQTT client, LWT", 10, "middle", fill=MUTED))
    b.append(txt(705, 266, "no sensors, no actuators", 10, "middle"))
    b.append(txt(705, 288, "reconnect throttled to 2 s", 10.5, "middle"))

    for y, label in ((45, "MQTT broker"), (165, "Operator dashboard"), (285, "Storage / data logging")):
        b.append(rect(840, y, 165, 66))
        b.append(txt(922, y + 30, label, 11.5, "middle", "bold"))
        if label.startswith("Operator"):
            b.append(txt(922, y + 48, "watch + command", 9.5, "middle", fill=MUTED))

    # vessel -> controller
    b.append(path("M175,227 L246,227"))
    b.append(txt(210, 214, "sensors", 9.5, "middle", fill=MUTED))
    b.append(txt(210, 246, "drivers", 9.5, "middle", fill=MUTED))

    # controller <-> bridge (the UART)
    b.append(path("M440,200 L606,200", start=True))
    b.append(txt(523, 176, "UART \u00b7 115200 8N1 \u00b7 3 wires", 11.5, "middle", "bold"))
    b.append(txt(523, 192, "T, H  \u2192", 10.5, "middle", fill=MUTED))
    b.append(txt(523, 222, "\u2190  C, A, H (cloud flag)", 10.5, "middle", fill=MUTED))
    b.append(txt(523, 240, "crossed TX\u2192RX", 9.5, "middle", fill=MUTED))

    # bridge -> broker
    b.append(path("M800,190 L820,190 L820,78 L836,78"))
    b.append(txt(826, 140, "MQTT", 10.5, "start"))
    b.append(txt(826, 156, "over WiFi", 9.5, "start", fill=MUTED))

    # broker <-> dashboard
    b.append(path("M922,111 L922,161", start=True))
    b.append(txt(932, 130, "command \u2193", 9.5, "start", fill=MUTED))
    b.append(txt(932, 145, "telemetry \u2191", 9.5, "start", fill=MUTED))

    # dashboard -> storage
    b.append(path("M922,231 L922,281"))
    b.append(txt(932, 260, "store", 9.5, "start", fill=MUTED))

    # ownership boundary
    b.append(line(812, 20, 812, 400, MUTED, 1.4, dash="6 5"))
    b.append(txt(806, 32, "my section \u2190", 10.5, "end", fill=MUTED, style="italic"))
    b.append(txt(818, 32, "\u2192 Xinna \u00b7 Aminesh \u00b7 Zach", 10.5, "start", fill=MUTED, style="italic"))

    b.append(note(25, 440, "Two identical boards are told apart by USB serial, not by port: 3C8427C3E3B8 = controller, E4B063AF95A4 = bridge."))
    return svg(W, H, "".join(b))


# --------------------------------------------------------------------------------------------
# F2 — frame format
# --------------------------------------------------------------------------------------------
def f2():
    b = []
    W, H = 1000, 545
    b.append(txt(25, 40, "Frame format on the UART link", 15, weight="bold"))
    b.append(note(25, 60, "One frame per line, ASCII, no spaces. Every field the receiver needs is in the line itself \u2014 there is no session state to get out of step."))

    y, h = 100, 66
    fields = [
        (60, 44, "$", "$"),
        (104, 88, "TYPE", "T \u00b7 C \u00b7 A"),
        (192, 88, "SEQ", "0 \u2013 255"),
        (280, 34, ",", "sep"),
        (314, 372, "key=value [,key=value ]\u2026", "up to 10 pairs"),
        (686, 34, "*", "ck"),
        (720, 106, "CRC8", "2 hex digits"),
        (826, 60, "\\n", "end"),
    ]
    for x, w, name, sub in fields:
        b.append(rect(x, y, w, h, rx=4))
        b.append(txt(x + w / 2, y + 28, name, 13, "middle", "bold", mono=(name not in ("$", ",")))
                   if name not in ("$", ",", "*", "\\n") else txt(x + w / 2, y + 30, name, 16, "middle", "bold"))
        b.append(txt(x + w / 2, y + 48, sub, 9.5, "middle", fill=MUTED))

    # brace under payload
    b.append(path("M314,176 L314,186 L686,186 L686,176", MUTED, 1.2, end=False))
    b.append(txt(500, 204, "payload: measured values and setpoints, ASCII digits . \u2212 only", 10, "middle", fill=MUTED))

    # legend: one column, key then description
    rows = [
        ("$", "start of frame; anything before it is discarded \u2014 the resynchronisation rule"),
        ("TYPE", "one character: T telemetry, C command, A ack, E error, H heartbeat"),
        ("SEQ", "0\u2013255, incremented per frame and wrapped; spots loss and matches an ack to its command"),
        ("payload", "comma-separated key=value pairs; an unknown key is ignored, never fatal"),
        ("*", "checksum marker: the two hex digits that follow cover everything between $ and *"),
        ("CRC-8", "poly 0x07, init 0x00; a corrupted character rejects the frame instead of acting on it"),
        ("\\n", "end of frame; a \\r is ignored, so a terminal that appends CR still parses"),
        ("limits", "96 bytes per frame, at most 86 of them payload, 10 pairs; longer frames rejected as err=len"),
    ]
    for i, (k, v) in enumerate(rows):
        yy = 248 + i * 27
        b.append(txt(60, yy, k, 10.5, weight="bold", mono=True))
        b.append(txt(150, yy, v, 10.5, fill=MUTED))

    # worked example
    b.append(rect(60, 462, 880, 56, rx=4, fill="#f7f8fa", stroke=RULE))
    b.append(txt(76, 483, "worked example", 9.5, fill=MUTED, style="italic"))
    b.append(txt(76, 505, "$T17,temp=32.40,temp_sp=33.00,ph=6.82,rpm=910,rpm_sp=900,heat=1,stir=1*C2",
                 12.5, mono=True))
    b.append(txt(924, 483, "74 of 96 bytes, newline included", 10, "end", fill=MUTED))
    return svg(W, H, "".join(b))


# --------------------------------------------------------------------------------------------
# F3 — command path sequence
# --------------------------------------------------------------------------------------------
def f3():
    b = []
    W, H = 1000, 545
    b.append(txt(25, 40, "Command path: operator to actuator, acknowledgement back", 15, weight="bold"))
    b.append(note(25, 60, "Numbers are the order of events. The 100 ms budget runs from the command frame leaving the bridge to the ack frame arriving back."))

    lanes = [
        (110, "Operator", "dashboard"),
        (300, "MQTT broker", "Zach"),
        (490, "Bridge", "Nano ESP32 (B)"),
        (690, "Controller", "Nano ESP32 (A)"),
        (890, "Actuator", "heater / pump"),
    ]
    for x, name, sub in lanes:
        b.append(rect(x - 82, 78, 164, 44, rx=5, fill="#f7f8fa"))
        b.append(txt(x, 98, name, 11.5, "middle", "bold"))
        b.append(txt(x, 114, sub, 9, "middle", fill=MUTED))
        b.append(line(x, 122, x, 500, RULE, 1.2, dash="4 4"))

    def msg(y, x1, x2, label, dashed=False, label_above=True):
        b.append(path(f"M{x1},{y} L{x2},{y}", dash="5 4" if dashed else None))
        b.append(txt(min(x1, x2) + 10, y - 8 if label_above else y + 15, label, 10.5, "start",
                     mono=label.startswith('"'), fill=INK))

    msg(160, 110, 300, "publish  bioreactor/cseee02/cmd   {\"act\":\"heat\",\"val\":33.0}")
    msg(200, 300, 490, "message delivered to the subscriber")
    msg(240, 490, 690, "$C18,act=heat,val=33.0*59")
    msg(300, 690, 890, "heater setpoint \u2190 33.0 \u00b0C")

    # self note on controller, kept clear of the arrows
    b.append(rect(704, 254, 176, 24, rx=3, fill="#f7f8fa", stroke=RULE, lw=1.2))
    b.append(txt(792, 270, "range check 25.0\u201335.0 \u00b0C", 9.5, "middle", fill=MUTED))

    msg(370, 690, 490, "$A18,ok*EB    \u2014 echo of SEQ 18")

    # timing bracket, in the gap between the bridge and controller lifelines
    b.append(path("M528,248 L540,248 L540,356 L528,356", MUTED, 1.2, end=False))
    b.append(f'  <text x="552" y="302" font-size="10" fill="{MUTED}" text-anchor="middle" '
             f'transform="rotate(-90 552 302)">\u2264 100 ms</text>\n')

    msg(420, 490, 110, "published back: ack / actuator state reaches the dashboard", dashed=True)
    msg(470, 690, 490, "$T42,\u2026 every 500 ms \u2014 the bridge republishes it as JSON", dashed=True)

    b.append(note(25, 525, "A command that never acks is retried with the same SEQ; the controller drops the duplicate silently, so a retry cannot move an actuator twice."))
    return svg(W, H, "".join(b))


# --------------------------------------------------------------------------------------------
# F4 — link loss state machines
# --------------------------------------------------------------------------------------------
def f4():
    b = []
    W, H = 1000, 560
    b.append(txt(25, 40, "What happens when the link goes silent", 15, weight="bold"))
    b.append(note(25, 60, "Two state machines, one per board. They are separate on purpose: each board protects its own outputs without needing the other alive."))

    for px, title, owner in ((40, "Controller \u2014 board A", "holds the heater output"),
                             (540, "Bridge \u2014 board B", "holds the socket to the broker")):
        b.append(txt(px + 210, 100, title, 12.5, "middle", "bold"))
        b.append(txt(px + 210, 118, owner, 10, "middle", fill=MUTED))

    # controller panel
    b.append(rect(90, 160, 210, 86, rx=8))
    b.append(txt(195, 190, "RUN", 14, "middle", "bold"))
    b.append(txt(195, 210, "T every 500 ms", 10, "middle"))
    b.append(txt(195, 226, "H every 1 s", 10, "middle", fill=MUTED))

    b.append(rect(90, 330, 210, 86, rx=8))
    b.append(txt(195, 360, "SAFE STATE", 14, "middle", "bold"))
    b.append(txt(195, 380, "heater off", 10, "middle"))
    b.append(txt(195, 396, "stirrer at baseline", 10, "middle", fill=MUTED))

    b.append(path("M195,246 L195,326"))
    b.append(txt(205, 274, "no valid frame for \u2265 5 s", 10.5, "start", weight="bold"))
    b.append(txt(205, 288, "or cloud=0 for \u2265 30 s (D7)", 10, "start", weight="bold"))
    b.append(txt(205, 304, "wire pulled, bridge dead,", 9.5, "start", fill=MUTED))
    b.append(txt(205, 317, "or no supervisor reachable", 9.5, "start", fill=MUTED))

    b.append(path("M90,350 L60,350 L60,190 L86,190"))
    b.append(f'  <text x="52" y="270" font-size="10.5" fill="{INK}" text-anchor="middle" '
             f'transform="rotate(-90 52 270)">heat/stir command \u2192 resume</text>\n')

    # controller self-loop
    b.append(path("M300,185 L340,185 L340,220 L304,220"))
    b.append(txt(346, 206, "frames in", 9.5, "start", fill=MUTED))

    # bridge panel
    b.append(rect(590, 160, 210, 86, rx=8))
    b.append(txt(695, 190, "LINK UP", 14, "middle", "bold"))
    b.append(txt(695, 210, "MQTT connected", 10, "middle"))
    b.append(txt(695, 226, "status: retained link=up", 9.5, "middle", fill=MUTED))

    b.append(rect(590, 330, 210, 86, rx=8))
    b.append(txt(695, 360, "LINK DOWN", 14, "middle", "bold"))
    b.append(txt(695, 380, "publishes retained status", 10, "middle"))
    b.append(txt(695, 396, "{\"link\":\"down\"}", 9.5, "middle", fill=MUTED, mono=True))

    b.append(path("M695,246 L695,326"))
    b.append(txt(705, 280, "3 s with no frame on the UART", 10.5, "start", weight="bold"))
    b.append(txt(705, 296, "the dashboard learns the link died", 9.5, "start", fill=MUTED))
    b.append(txt(705, 310, "instead of reading stale data", 9.5, "start", fill=MUTED))

    b.append(path("M590,350 L560,350 L560,190 L586,190"))
    b.append(f'  <text x="552" y="270" font-size="10.5" fill="{INK}" text-anchor="middle" '
             f'transform="rotate(-90 552 270)">frame on UART \u2192 up</text>\n')

    # timeline
    b.append(line(90, 480, 950, 480, MUTED, 1.4))
    for x, lab, sub in ((90, "0 s", "last frame"),
                        (230, "1 s", "heartbeat due"),
                        (370, "3 s", "bridge declares link down"),
                        (510, "5 s", "controller fails safe")):
        b.append(line(x, 474, x, 486, MUTED, 1.4))
        b.append(txt(x, 470, lab, 10.5, "middle", weight="bold"))
        b.append(txt(x, 502, sub, 9.5, "middle", fill=MUTED))

    b.append(note(25, 540, "The two thresholds are deliberate: the bridge announces the fault early so a human sees it, while the controller waits long enough not to shut the heater off during a benign retransmission."))
    return svg(W, H, "".join(b))


# --------------------------------------------------------------------------------------------
# F5 — physical link
# --------------------------------------------------------------------------------------------
def f5():
    b = []
    W, H = 1000, 470
    b.append(txt(25, 40, "Physical link between the two boards", 15, weight="bold"))
    b.append(note(25, 60, "Three wires. Crossed transmit and receive, plus a common ground. Both boards are 3.3 V, so nothing sits between the pins."))

    b.append(txt(230, 100, "Controller \u2014 Nano ESP32 (A)", 12, "middle", "bold"))
    b.append(rect(105, 110, 250, 235, rx=10))
    b.append(txt(230, 300, "heater, stirrer, pH pumps", 10, "middle", fill=MUTED))
    b.append(txt(230, 316, "sensors, control loops", 10, "middle", fill=MUTED))

    b.append(txt(770, 100, "Bridge \u2014 Nano ESP32 (B)", 12, "middle", "bold"))
    b.append(rect(645, 110, 250, 235, rx=10))
    b.append(txt(770, 300, "no sensors, no actuators", 10, "middle", fill=MUTED))
    b.append(txt(770, 316, "MQTT client only", 10, "middle", fill=MUTED))

    # pins: name and role together, on the edge the wire leaves from
    for y, name, role in ((165, "D1", "TX"), (215, "D0", "RX"), (330, "GND", "")):
        b.append(txt(343, y + 4, (f"{name} {role}" if role else name), 10.5, "end", "bold", mono=True))
        b.append(txt(657, y + 4, (f"{name} {role}" if role else name), 10.5, "start", "bold", mono=True))

    # wires (crossed): controller D1 -> bridge D0 ; controller D0 <- bridge D1
    b.append(path("M355,165 L645,215"))
    b.append(path("M355,215 L645,165"))
    b.append(path("M355,330 L645,330"))
    b.append(txt(500, 248, "A D1 (TX) \u2192 B D0 (RX)", 9.5, "middle", fill=MUTED))
    b.append(txt(500, 266, "A D0 (RX) \u2190 B D1 (TX)", 9.5, "middle", fill=MUTED))
    b.append(txt(500, 320, "common ground", 10, "middle", fill=MUTED))

    # USB stubs
    for x in (230, 770):
        b.append(rect(x - 34, 345, 68, 26, rx=4, fill="#f7f8fa", stroke=RULE))
        b.append(txt(x, 363, "USB-C", 9.5, "middle", fill=MUTED))
        b.append(txt(x, 390, "power + Serial debug", 9, "middle", fill=MUTED))

    b.append(rect(25, 400, 950, 76, rx=6, fill="#f7f8fa", stroke=RULE))
    b.append(txt(42, 420, "3.3 V logic on both sides \u2014 no divider and no level shifter.", 10, fill=MUTED))
    b.append(txt(42, 440, "115200 8N1 compiled into both sketches; a mismatch is the commonest cause of garbage.", 10, fill=MUTED))
    b.append(txt(42, 460, "Serial1 is D0/D1 and Serial is USB-CDC, so the link and the debug console run at once. Each board is powered from its own USB and shares ground only.", 10, fill=MUTED))
    return svg(W, 490, "".join(b))


def main():
    figs = {
        "f1_comms_slice.svg": f1,
        "f2_frame_format.svg": f2,
        "f3_command_path.svg": f3,
        "f4_link_loss_fsm.svg": f4,
        "f5_wiring.svg": f5,
    }
    for name, fn in figs.items():
        p = os.path.join(OUT, name)
        with open(p, "w", encoding="utf-8") as fh:
            fh.write(fn())
        print("wrote", p)


if __name__ == "__main__":
    main()
