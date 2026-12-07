### 1. All Crucial Missing Readings (Mapped by Fault Type)

Comparing your live payload (`{"seq":189,"ts":1030940,"temp":null,"temp_sp":null,"ph":null,"rpm":0,"rpm_sp":0,"heat":0,"stir":0}`) against [signals.py](file:///Users/beriaru/Documents/ENGF0001-2026-Group2/data_analysis/source/refactored_model/signals.py#L8-L16) and [model.py](file:///Users/beriaru/Documents/ENGF0001-2026-Group2/data_analysis/source/refactored_model/model.py#L46-L153), **5 readings are missing** (only **1** requires new hardware; the other **4** are firmware-only):

| Fault | Required Readings | Currently Present? | Missing / Action Needed | Needs New Hardware? |
|---|---|---|---|---|
| **`therm_voltage_bias`** | `temp`, `heat`, `temp_sp` | Yes (`temp`, `temp_sp` currently `null`) | Ensure `temp`/`temp_sp` are populated in °C and `heat` is average duty in `0.0–1.0` | **No** |
| **`heater_power_loss`** | `heat_wh` (measured electrical energy in Wh), `win_n` (sample count or window duration `win_s`), `heat` | `heat` only | **Missing `heat_wh` and `win_n`/`win_s`** — needed for `eff = heat_wh / (heat * win_n)` ([signals.py:48](file:///Users/beriaru/Documents/ENGF0001-2026-Group2/data_analysis/source/refactored_model/signals.py#L48)) | **Yes** (must be *measured* power/current, not calculated from `heat` PWM) |
| **`ph_offset_bias`** | `ph`, `ph_sp`, `acid` (`acid_pwm`), `base` (`base_pwm`) | `ph` only (currently `null`) | **Missing `acid`, `base`, and `ph_sp`** — needed for `net_pwm = base - acid` ARX, `onset_gate`, acid-rebound rejection, and `PhLatch` clear guards ([model.py:105-122](file:///Users/beriaru/Documents/ENGF0001-2026-Group2/data_analysis/source/refactored_model/model.py#L105-L122), [alarms.py:46-84](file:///Users/beriaru/Documents/ENGF0001-2026-Group2/data_analysis/source/refactored_model/alarms.py#L46-L84)) | **No** (already exist inside the pH control firmware) |

> **Why `heat_wh` cannot be estimated in software from `heat`:** If firmware computes `heat_wh = P_rated * heat * dt`, then `eff = heat_wh / (heat * dt)` becomes a constant `P_rated` even when the heater fails — making `heater_power_loss` undetectable. It must come from an independent electrical measurement.

---

### 2. Implementation Plan for the Hardware & Firmware

#### Phase 1 — Hardware Addition (Only for `heater_power_loss`)
1. **Add an I2C voltage/current power monitor** on the heater supply rail:
   - **Recommended:** **INA219** (up to 26 V / 3.2 A) or **INA226** (up to 36 V, external shunt for higher current) wired inline on the **high side** of the heater power rail and connected to the MCU's I2C bus (`SDA`, `SCL`, `VCC`, `GND`).
   - **Alternative:** Low-side shunt resistor + current-sense amplifier + RC low-pass filter into an MCU ADC pin, multiplied by measured/known supply voltage `V_bus`.
2. **Prevent PWM aliasing:** Because the heater is PWM-switched, instantaneous current jumps between `0 A` and `I_max`. Either:
   - Enable the INA219/INA226's built-in **multi-sample hardware averaging** (e.g., 128-sample mode, ~68 ms conversion), or
   - Place the shunt upstream of the MOSFET behind a bulk smoothing capacitor / add an RC low-pass filter on the sense input.
3. **Verify electrical ratings:** Confirm max heater voltage, current, and shunt power dissipation ($I^2 R$) stay safely within sensor limits.

#### Phase 2 — Firmware 1-Second Window Accumulator (Exposes All 5 Missing Readings)
Match the ~1 s summary cadence of `nofaults_large.csv` (`window.seconds ≈ 1`, `window.samples ≈ 10–11`):

1. **Sample inside your ~10 Hz (100 ms) control loop** and accumulate over each 1-second window:
   - `win_n += 1`
   - Running sums of `temp`, `ph`, `rpm`, and normalized `0.0–1.0` duties: `heat`, `stir`, `acid`, `base`.
     - *(If acid/base pumps are bang-bang/timed on-off rather than hardware PWM, compute `acid = acid_on_ms / window_ms` and `base = base_on_ms / window_ms` — mathematically identical to average PWM duty!)*
   - Running measured heater energy:
     $$\text{heat\_wh} \mathrel{+}= (V_{\text{bus}} \times I_{\text{heater}}) \times \frac{\Delta t_{\text{ms}}}{3{,}600{,}000}$$
2. **Publish one summary JSON packet every ~1 s**, then reset accumulators:
   ```json
   {
     "seq": 190,
     "ts": 1031940,
     "win_s": 1.0,
     "win_n": 10,
     "temp": 30.01,
     "temp_sp": 30.0,
     "ph": 5.02,
     "ph_sp": 5.0,
     "rpm": 1001.2,
     "rpm_sp": 1000.0,
     "heat": 0.463,
     "stir": 0.850,
     "acid": 0.002,
     "base": 0.000,
     "heat_wh": 0.0181
   }
   ```
   - Keep keys concise (~210 bytes total; if using Arduino/ESP32 `PubSubClient`, raise `MQTT_MAX_PACKET_SIZE` from 256 to 512 bytes for headroom).

#### Phase 3 — Sensor `null` Handling & Units Standardization
- Track valid-sample counts per sensor (`temp_n`, `ph_n`) so a single failed read doesn't poison the 1 s window mean; emit `null` only if zero valid reads occurred in that window.
- Ensure `temp_sp`, `ph_sp`, and `rpm_sp` always emit numeric targets once a run is active.
- Standardize **all** actuator duties (`heat`, `stir`, `acid`, `base`) to `0.0–1.0` floats (divide by `100.0` or `255.0` in firmware if internal PWM uses percentages or 8-bit integers).

#### Phase 4 — Bench Calibration & Model Hookup
1. **Heater power-loss bench check:** Run `heat` at `0.0`, `0.25`, `0.5`, `1.0` and verify `heat_wh / (heat * win_n)` stays flat across `0.25–1.0` and reads `0.0` at `heat = 0.0`. Induce a partial power loss (lower supply voltage or add a series resistor) and confirm `eff` drops sharply.
2. **pH dosing sign check:** Pulse the acid pump and confirm `acid > 0` while `ph` drops; pulse the base pump and confirm `base > 0` while `ph` rises (verifying `net_pwm = base - acid` matches the sign convention in [signals.py:52](file:///Users/beriaru/Documents/ENGF0001-2026-Group2/data_analysis/source/refactored_model/signals.py#L52)).
3. **Verify live EMQX stream:** Run `./env/bin/python source/show_stream.py --pretty` to confirm all 15 keys arrive non-null at ~1 Hz with monotonic `seq`.
4. **Connect to `refactored_model`:** Add a lightweight key-alias mapping in [signals.py](file:///Users/beriaru/Documents/ENGF0001-2026-Group2/data_analysis/source/refactored_model/signals.py#L8-L16) (`temp` → `COL_TEMP`, `heat` → `COL_DUTY`, `heat_wh` → `COL_ENERGY`, `win_n` → `COL_SAMPLES`, `temp_sp` → `COL_TEMP_SP`, `ph` → `COL_PH`, `acid` → `COL_ACID_PWM`, `base` → `COL_BASE_PWM`, `ph_sp` → `COL_PH_SP`), then record 10–30 min of healthy hardware operation to retrain `learn()` — all three fault detectors will then work with zero algorithmic degradation.
