# CSEEE 02 MQTT broker setup

The ESP32 bridge sends telemetry to the team's EMQX Cloud broker. Node-RED reads the telemetry and sends operator commands through the same broker. The data logger subscribes to telemetry and records it with UTC receipt times.

## Connection settings

| Setting | Value |
|---|---|
| Hostname | `sf6fce64.ala.eu-central-1.emqxsl.com` |
| Port | `8883` |
| Transport | MQTT over TLS with server certificate verification enabled |
| MQTT version | `3.1.1` |
| CA certificate | [emqxsl-ca.crt](emqxsl-ca.crt), the public DigiCert Global Root G2 certificate |
| Username | `bridge`, `dashboard`, or `logger`, depending on your task |

Ask the team's EMQX administrator for the MQTT login for your task through a private channel. Keep MQTT and Wi-Fi passwords out of Git, exported flows and screenshots. Use a unique client ID for each connection. The bridge firmware already uses `cseee02-bridge`, so choose something else for MQTTX and Node-RED.

## Topics

| Topic | Behaviour |
|---|---|
| `bioreactor/cseee02/telemetry` | The bridge publishes JSON readings at 2 Hz. `ts` is bridge uptime in milliseconds. An unavailable reading may be `null`. |
| `bioreactor/cseee02/status` | The bridge publishes retained UART link status. Its retained MQTT Last Will reports `{"link":"down","reason":"bridge_offline"}` after an unexpected disconnect. |
| `bioreactor/cseee02/cmd` | The dashboard publishes commands such as `{"act":"heat","val":31}` or `{"act":"stir","val":900}`. Use **Retain off** so an old setpoint cannot replay on reconnect. |

## Test with MQTTX

1. With the physical bridge disconnected, create two MQTTX connections using the hostname, port and CA above. Enable TLS and server verification. Use `bridge` for one connection and `dashboard` for the other.
2. Subscribe to `bioreactor/cseee02/telemetry` as `dashboard`. Publish the sample below to that topic as `bridge`, with **Retain off**, and confirm it arrives.
3. Subscribe to `bioreactor/cseee02/cmd` as `bridge`. Publish `{"act":"heat","val":31}` to that topic as `dashboard`, with **Retain off**, and confirm it arrives.
4. Connect as `logger`, subscribe to `bioreactor/cseee02/telemetry`, and repeat the telemetry test. Check that the `logger` login cannot publish to the command topic while the physical bridge is still disconnected.

```json
{"seq":1,"ts":1000,"temp":30.5,"temp_sp":31,"ph":5.8,"rpm":850,"rpm_sp":900,"heat":0,"stir":1}
```

[MQTTX connection guide](https://docs.emqx.com/en/cloud/latest/connect_to_deployments/mqttx.html)

## Connect Node-RED and the data logger

1. Install `@flowfuse/node-red-dashboard` in Node-RED via **Manage palette**. Import the [team dashboard flow](../../virtual_subsystem/bioreactor_dashboard.json).
2. Add an `mqtt in` node for `bioreactor/cseee02/telemetry` and configure its broker with the `dashboard` login, TLS and the CA above. Enable server certificate verification. Set the node's output to a parsed JSON object and connect a `debug` node to confirm receipt.
3. Disable the simulation inject before switching to live readings. Feed `temp`, `rpm` and `ph` to their gauges and charts as numeric `msg.payload` values. Skip `null` readings. Subscribe separately to `bioreactor/cseee02/status` and use the MQTT connection state and reading age to indicate stale data.
4. Connect the confirmed **Set temperature** and **Set stirring speed** paths to an `mqtt out` node on `bioreactor/cseee02/cmd`. Send JSON with `act` and numeric `val` and keep **Retain off**. The current controller sketch supports heat and stir setpoints. Its pH calibration placeholder needs a separate pH setpoint implementation for live dashboard control.
5. For logging, use the `logger` login and a separate MQTT connection. Subscribe to `bioreactor/cseee02/telemetry` and append records to a local file or database. Keep the bridge's `ts` and add `received_at` with the UTC time the logger received the message.

[FlowFuse dashboard installation](https://dashboard.flowfuse.com/getting-started) · [Node-RED MQTT configuration](https://cookbook.nodered.org/mqtt/connect-to-broker)

## Connect the ESP32 bridge

There are two bridge builds, and the one to flash for the demo is committed:

- [cloud build](../firmware/cloud/devkit_bridge/) — TLS to this broker on 8883, `bridge` login, pinned
  CA, MAC-derived client ID. Fill `secrets.h` from the template and flash. This is the demo build.
- [bench build](../firmware/devkit_bridge.ino) — plain TCP to a local Mosquitto on 1883, anonymous.
  Useful when there is no network at all; it cannot reach this broker.

Neither carries credentials: Wi-Fi and MQTT passwords live in an untracked `secrets.h`.

To check the cloud build on hardware, read its USB serial: `mqtt=1` and a real `clock=` value mean it
reached the broker, live telemetry in Node-RED confirms the publish path, and an unexpected bridge
disconnect should leave a retained `{"link":"down","reason":"bridge_offline"}` on `…/status`.

[ESP32 example for EMQX over TLS](https://docs.emqx.com/en/cloud/latest/connect_to_deployments/esp32.html)

## For the EMQX administrator

Use a **Serverless** deployment and leave **Spend Limit** at `0` to stay within the free quota. Under **Access Control → Client Authentication**, create the three MQTT users with separate passwords. Under **Client Authorization → Username**, add an **Allow** rule for each operation below on each exact topic.

| Username | Publish | Subscribe |
|---|---|---|
| `bridge` | `bioreactor/cseee02/telemetry` and `bioreactor/cseee02/status` | `bioreactor/cseee02/cmd` |
| `dashboard` | `bioreactor/cseee02/cmd` | `bioreactor/cseee02/telemetry` and `bioreactor/cseee02/status` |
| `logger` | None | `bioreactor/cseee02/telemetry` |

Under **All Users**, add a fallback **Deny** rule for **Publish & Subscribe** on `#`. EMQX evaluates username rules before this fallback. Monitor traffic under **Overview** during soak testing. The deployment pauses if the free quota runs out.

[Serverless setup](https://docs.emqx.com/en/cloud/latest/create/serverless.html) · [Topic authorization](https://docs.emqx.com/en/cloud/latest/deployments/default_authz.html)
