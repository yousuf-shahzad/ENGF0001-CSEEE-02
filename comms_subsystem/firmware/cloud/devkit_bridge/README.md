# Cloud bridge build (EMQX over TLS)

The bridge firmware that actually runs in the demo: same UART side as the bench sketch in
`../../devkit_bridge.ino`, but the network side is TLS to the team's EMQX Serverless broker.

| | bench build (`firmware/devkit_bridge.ino`) | this build |
|---|---|---|
| broker | local Mosquitto, `BENCH_BROKER_IP:1883` | `sf6fce64.ala.eu-central-1.emqxsl.com:8883` |
| transport | plain TCP | TLS, EMQX root pinned via `emqxsl_ca.h` |
| auth | anonymous | username/password, `bridge` role |
| status key | `last_error` | `reason` (same key as the retained LWT) |
| client ID | fixed | `cseee02-bridge-<6 hex>` from `ESP.getEfuseMac()` |

Everything the dashboard depends on is in this build: 2 Hz telemetry JSON, `{"act":…,"val":…}` on
`…/cmd`, retained `{"link":"up|down","reason":…}` on `…/status`, and the LWT
`{"link":"down","reason":"bridge_offline"}`.

## Build and flash

```bash
cp secrets.h  ~/cloud-bridge-build/secrets.h      # or edit in place, see below
arduino-cli compile --fqbn esp32:esp32:nano_nora .
arduino-cli upload  --fqbn esp32:esp32:nano_nora -p /dev/ttyACM0 .
```

Compiles at **1,058,489 bytes (33%) of flash, 80,140 bytes (24%) of RAM** with the placeholder
secrets checked in here.

## `secrets.h`

The copy in this repo is a **template**: every value is a placeholder, and the build compiles with it
but will not connect. Fill a local copy and keep it out of any commit you push.

- `SECRET_WIFI_MODE_EDUROAM 0` → home / lab router, uses `SECRET_WIFI_SSID` + `SECRET_WIFI_PASS`.
- `SECRET_WIFI_MODE_EDUROAM 1` → UCL eduroam, uses `SECRET_EAP_*`. The outer identity is
  `anonymous@ucl.ac.uk`; the inner one is your UCL ID. `SECRET_EAP_CA` is optional but without it the
  RADIUS server is not validated and the sketch says so on serial.
- `SECRET_MQTT_USER` / `SECRET_MQTT_PASS` → the EMQX `bridge` login from the team's MQTT admin.

## Checking it on the board

Read the sketch's own USB serial. It prints its state every 5 s:

```
[wifi] status=3 ip=10.x.x.x mqtt=1 rssi=-70 clock=1796654007
[mqtt] connected as cseee02-bridge-63B0E4
```

`status=3` is associated, `mqtt=1` is a broker CONNACK, `clock=` must be a real Unix time or mbedTLS
rejects the server certificate. On the broker side, subscribe to `bioreactor/cseee02/telemetry` as the
`dashboard` or `logger` login and confirm JSON at 2 Hz.

## Timing constraints in here, and why

- The controller safe-states after **5 s** of silence from this board, so every blocking call has a
  bound: TLS handshake 2 s, socket 2 s, MQTT keepalive 15 s. Do not raise these without re-checking the
  peer's failsafe.
- The clock gate means the first connect attempt can be skipped for a few seconds after association.
  That is deliberate: waiting on NTP inside `setup()` would stall the heartbeat and trip the failsafe.
- `net.stop()` after a failed TLS connect, or the next attempt inherits a half-open socket.
