| Test | Procedure | Expected | Result |
|---|---|---|---|
| One-way telemetry | Controller nano_side.ino to bridge link_sniffer, 14 s capture | T every 500 ms + H every 1 s; CRC clean | PASS - 43 frames, T=28 H=15, 0 CRC rejects |
| Command round trip | cmd_injector sends $C act=heat val=30.0 every 3 s; controller replies $A | ACK within 100 ms echoing SEQ | PASS - seq 4..8 acked in 3 ms each |
| Failsafe release | Watch controller status while commands arrive | rx age small, safe=0 | PASS - rx age 552 ms, safe=0, rx ok=28 |
