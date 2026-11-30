| Test | Procedure | Expected | Result |
|---|---|---|---|
| Round trip | all 5 frame types encoded and decoded | re-encoded frame matches byte for byte |  |
| Single-bit flip | invert one payload character before receipt | rejected as crc and counted |  |
| Truncated frame | cut a frame in half then send a good one | bad one discarded; good one parses within 200 ms |  |
| Back-to-back burst | 1000 telemetry frames with no gap | zero false rejects; no buffer overflow |  |
| Out-of-range command | heat=95 then stir=200 | err=range and the setpoint is unchanged |  |
| Bridge unplugged | pull the bridge USB mid-run | controller safe-states within 5 s; resumes without reflash |  |
| Controller unplugged | pull the controller USB mid-run | bridge publishes retained link=down |  |
| Broker offline | stop the broker for 60 s | UART telemetry unchanged; dashboard recovers on reconnect |  |
