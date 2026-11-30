#!/usr/bin/env python3
"""Reference implementation of the Challenge 2 Arduino<->ESP32 frame format.

This exists so the format is pinned down by code that runs, not by a paragraph:
the team can port it, and the tests double as the spec's acceptance criteria.
Run:  python3 frame.py          (round-trip + corruption tests)
      python3 frame.py --demo   (prints example frames)

Frame:  $<TYPE><SEQ>,<key=value>[,...]*<CRC8>\\n
CRC-8/ATM: poly 0x07, init 0x00, no reflection, no final xor.
"""

from __future__ import annotations

MAX_FRAME = 96
MAX_PAIRS = 10
TYPES = "TCAEH"
# 0.5 s telemetry, 100 ms ack, 1 s heartbeat, 200 ms buffer timeout (seconds)
TELEMETRY_PERIOD, ACK_TIMEOUT, HEARTBEAT_PERIOD, BUFFER_TIMEOUT = 0.5, 0.1, 1.0, 0.2


def crc8(data: bytes) -> int:
    crc = 0x00
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def build(msg_type: str, seq: int, pairs: dict | None = None, flag: str | None = None) -> bytes:
    """Encode one frame. `pairs` is key=value payload; `flag` is the bare-word form used by acks."""
    if msg_type not in TYPES:
        raise ValueError(f"bad type {msg_type!r}")
    body = f"{msg_type}{seq & 0xFF}"
    parts = []
    if pairs:
        if len(pairs) > MAX_PAIRS:
            raise ValueError("too many key/value pairs")
        parts += [f"{k}={v}" for k, v in pairs.items()]
    if flag:
        parts.append(flag)
    payload = ",".join(parts)
    body = f"{body},{payload}" if payload else body
    frame = f"${body}*{crc8(body.encode()):02X}\n".encode()
    if len(frame) > MAX_FRAME:
        raise ValueError(f"frame {len(frame)}B exceeds {MAX_FRAME}B")
    return frame


class Parser:
    """Byte-at-a-time receiver: resyncs on '$', rejects bad CRC, times out partial frames."""

    def __init__(self):
        self.buf = bytearray()
        self.in_frame = False
        self.counters = {"ok": 0, "crc": 0, "len": 0, "timeout": 0}

    def push(self, byte: bytes, now: float = 0.0) -> dict | None:
        ch = byte.decode("latin1")
        if not self.in_frame:
            if ch == "$":
                self.in_frame, self.buf = True, bytearray()
            return None
        if ch == "\n":
            self.in_frame = False
            return self._close(now)
        self.buf += byte
        if len(self.buf) > MAX_FRAME:
            self.in_frame, self.counters["len"] = False, self.counters["len"] + 1
        return None

    def tick(self, now: float, last_byte_at: float) -> None:
        if self.in_frame and now - last_byte_at > BUFFER_TIMEOUT:
            self.in_frame = False
            self.counters["timeout"] += 1

    def _close(self, now: float) -> dict | None:
        raw = self.buf.decode("latin1")
        if "*" not in raw:
            self.counters["len"] += 1
            return None
        body, _, ck = raw.rpartition("*")
        if len(ck) != 2 or f"{crc8(body.encode()):02X}" != ck.upper():
            self.counters["crc"] += 1
            return {"type": None, "seq": None, "error": "crc"}
        msg_type, _, rest = body.partition(",")
        if not msg_type or msg_type[0] not in TYPES:
            return {"type": None, "seq": None, "error": "type"}
        seq_txt, msg_type = msg_type[1:], msg_type[0]
        seq = int(seq_txt) if seq_txt.isdigit() else None
        pairs, flag = {}, None
        for part in filter(None, rest.split(",")):
            if "=" in part:
                k, _, v = part.partition("=")
                pairs[k] = v
            else:
                flag = part
        if pairs and len(pairs) > MAX_PAIRS:
            self.counters["len"] += 1
            return {"type": msg_type, "seq": seq, "error": "len"}
        self.counters["ok"] += 1
        return {"type": msg_type, "seq": seq, "pairs": pairs, "flag": flag, "error": None}


def feed(parser: Parser, data: bytes) -> list[dict]:
    """Push a whole stream, collecting completed frames (no timeouts modelled)."""
    out = []
    for i in range(len(data)):
        frame = parser.push(data[i:i + 1])
        if frame:
            out.append(frame)
    return out


def _tests() -> int:
    fails = 0

    def check(name, cond, detail=""):
        nonlocal fails
        print(("PASS  " if cond else "FAIL  ") + name + (f"  [{detail}]" if detail and not cond else ""))
        fails += 0 if cond else 1

    # 1. round trip, all five types
    for t in "TCAEH":
        f = build(t, 7, {"temp": "36.80"} if t in "T" else None, flag="ok" if t == "A" else None)
        got = feed(Parser(), f)
        check(f"round trip {t}: {f.decode().strip()}", len(got) == 1 and got[0]["type"] == t)

    # 1b. example frames from the spec decode correctly
    for s in (b"$T17,temp=32.40,temp_sp=33.00,ph=6.82,rpm=910,rpm_sp=900,heat=1,stir=1*C2\n",
              b"$C18,act=heat,val=33.0*59\n",
              b"$A18,ok*EB\n"):
        got = feed(Parser(), s)
        check(f"spec example {s.decode().strip()}", len(got) == 1 and got[0]["error"] is None,
              str(got))

    # 2. single-bit flip in payload
    f = bytearray(build("T", 42, {"temp": "36.80", "rpm": "120.0"}))
    f[12] ^= 0x01
    p = Parser()
    got = feed(p, bytes(f))
    check("bit flip rejected as crc", len(got) == 1 and got[0]["error"] == "crc" and p.counters["crc"] == 1)

    # 3. truncated frame then a good one
    good = build("T", 43, {"temp": "37.10"})
    p = Parser()
    got = feed(p, good[:9])
    check("truncated frame yields nothing yet", got == [])
    got = feed(p, good[9:])
    check("good frame after truncation parses", len(got) == 1 and got[0]["pairs"]["temp"] == "37.10")

    # 3b. junk between frames is discarded
    p = Parser()
    got = feed(p, b"\x00\xff garbage " + good)
    check("resync past leading junk", len(got) == 1 and got[0]["pairs"]["temp"] == "37.10")

    # 4. 1000 frames, zero false rejects
    p = Parser()
    stream = b"".join(build("T", i % 256, {"temp": f"{20 + i % 20}.00"}) for i in range(1000))
    got = feed(p, stream)
    check("1000 back-to-back frames", len(got) == 1000 and p.counters["crc"] == 0,
          f"{len(got)} parsed, {p.counters}")

    # 5. unknown key is preserved, not fatal
    got = feed(Parser(), build("T", 9, {"temp": "36.00", "newthing": "1"}))
    check("unknown key passes through", got[0]["error"] is None and got[0]["pairs"]["newthing"] == "1")

    # 6. out-of-range command still parses; range check is app-level
    got = feed(Parser(), build("C", 10, {"act": "heat", "val": "95"}))
    check("out-of-range value is app-level", got[0]["pairs"]["val"] == "95")

    # 7. oversized frame is refused at build time
    try:
        build("T", 1, {f"k{i}": "1" for i in range(20)})
        check("oversized frame rejected", False)
    except ValueError:
        check("oversized frame rejected", True)

    print(f"{'ALL TESTS PASSED' if fails == 0 else f'{fails} TEST(S) FAILED'}")
    return fails


if __name__ == "__main__":
    import sys
    if "--demo" in sys.argv:
        print(build("T", 17, {"temp": "36.80", "ph": "7.02", "rpm": "120.0"}).decode().strip())
        print(build("C", 18, {"act": "heat", "val": "37.0"}).decode().strip())
        print(build("A", 18, flag="ok").decode().strip())
        print(build("H", 3).decode().strip())
    else:
        raise SystemExit(_tests())
