# Bench: ESPHome 2026.12.1 upgrade, release 2.0.2 (branch `esphome-2026.12`)

A soak on the bench unit before this branch goes anywhere near `main`. Neither manifest is touched
on the branch, so nothing here can reach the fleet.

What changed, and what each check below is for:

| Change | Why it needs the bench |
|---|---|
| ESPHome 2026.11.0 to 2026.12.1, ESP-IDF 5.5.6 to 6.1.1 (GCC 15, new libc, ESP-IDF's own timezone parser removed) | All runtime. Config and compile were clean after the fixes below |
| Values of 8 bytes or less move to a new NVS format (esphome#22127), converted the next time each is written. That covers every restored global and the 8-byte `sgp4x` VOC baseline | Calibration must survive the OTA. A downgrade to 2026.11 or older resets converted values to their defaults |
| `sd_spi_card`: `SPI2_HOST` replaces `HSPI_HOST`, which ESP-IDF 6 removed (same peripheral) | SD mount, logs and long filenames on ESP-IDF 6's FatFs |
| `sound_level_meter`: esp-dsp 1.7.0 to 1.8.2 (1.7.0 does not build with GCC 15); the peak uses `std::fabs` | SPL filter library changed |
| `ads1115` rewritten upstream (esphome#22399, #22895); see "ADC" below | A read whose ready check fails used to publish the previous conversion, often another channel's |
| `web_server` digest auth checks the uri against the request target (esphome#24426, the reason for the 2026.12.1 floor) | Home-app sync with a pairing password |
| `captive_portal` and `sgp4x` re-diffed against 2026.12.1 | Upstream changes were validators and tidy-ups |

## Build and flash

Download ESP-IDF 6.1.1 through Zscaler with `truststore` in the ESPHome venv and
`UV_SYSTEM_CERTS=1`. Python 3.13+ rejects Zscaler's CA otherwise. Run the safe-mode audit from
CLAUDE.md after compiling. Flash over the air from 2.0.1: that path keeps the old bootloader and
the NVS contents, as every field unit will.

## Done 2026-12-18 (build 732c367, OTA from 2.0.1 at ~09:18)

- [x] Test coefficients set on 2.0.1 and survived a 2.0.1 reboot: CO2 1.02/23, lux 6.7/1.5, Ta 1.04/-6.7, Tg 1.02/-3.1, K -6.5/-6.75
- [x] OTA over an encrypted session, build verified, no rollback after 60s
- [x] All 10 coefficients read back exactly on 2026.12.1; API key, OTA password and InfluxDB token fingerprints unchanged
- [x] First sample (09:25): `HTTP 204` in 1986 ms, 15 fields, 419 bytes. Heap before the POST: free 144272, largest block 61440, against 118048 / 45056 on 2026.11 night 1
- [x] SD: created `/F8B3B7C7C418_261217_2225.txt` (long filename on ESP-IDF 6 FatFs), header plus the first row
- [x] Safe mode (10:15): the "Restart SAMBA (Safe Mode)" button put it in safe mode within ~20s (API 6053 closed, OTA 3232 open). An encrypted OTA of the same image in safe mode (`--no-verify --require-encryption --building wilkinson`) succeeded, and it booted normally with the coefficients and fingerprints intact
- [x] Home-app sync with a pairing password works (checked by Tom; covers the digest-auth change)
- Skipped: SD card removal and reinsertion. A card is very unlikely to be pulled from a running unit in the field
- Deferred: SPL against a reference. Proper SPL calibration is planned separately, and it covers the esp-dsp change

## Soak

- [ ] Uploads: every sample `HTTP 204`, all 15 fields present
- [ ] No reboots: `sys_uptime` continuous in InfluxDB
- [ ] Heap: the `heap free` / `largest block` pair logged before each POST stays flat (§9.5 in `docs/v2-bench-checklist.md`)
- [ ] `bus_a`: timeouts per minute and the longest run of losses, against night 1 of 2026.11 (13.8/min, longest run ~8s)
- [ ] K30 and SGP4x failure and recovery counts in line with the 2026.11 night
- [ ] SD: a new log with its long filename, one row per sample
- [ ] SPL: no `ring buffer overrun` (accuracy is left to the SPL calibration)
- [ ] VOC/NOx up ~90s after boot, index sensible
- Monday 04:00 UTC (15:00 AEDT): auto-update is on, so the soak ends there with an install of whatever `manifest_v2.json` names
- [ ] VOC baseline in the new NVS format, Monday morning before 15:00 (a downgrade to 2.0.1 resets it): restart and check the index carries on rather than relearning from 100

## ADC (ADS1115 on the satellite board)

**What changed.** Up to 2026.11, a failed read of the config register during the ready poll
(`while (read_byte_16(...) && not ready)`) left the loop as if the conversion had finished. The
component then read the conversion register, which still held the previous result, often from
another multiplexer input (as1, as2 or the NTC). That value was published as a good reading and
stamped `ads_*_last_ok`. Since 2026.12 the read returns NaN and publishes nothing. Our YAML is
unchanged. `setup()` still marks the hub failed if its one config write fails, so the 30s
`reset_to_construction_state()` retry in `config/adc.yaml` stays. The timeout log now reads
`Conversion timed out` instead of `Reading ADS1115 timed out`. The conversion delays are
unchanged: 17ms at 64 SPS (air speed), 63ms at 16 SPS (NTC).

**What to expect.** No cross-channel readings. Slightly fewer published reads per channel, because
lost reads are now dropped instead of filled with a stale value, so a little more staleness counts
towards `ads_error_count` and `ads_unhealthy`, still far below the restart thresholds. The 60s
median filters on air speed hid most bad samples, so the 5-min values in InfluxDB may barely move.
The raw reads are where it shows.

**How to measure.** Use a bench-only build with `ads1115.sensor: DEBUG` (and `ads1115: DEBUG`)
in `samba.yaml`, which logs every raw read as `'<name>': Got Voltage=<V>V`. Revert it before
committing. Capture on each build, one after the other, on this unit (planned 2h each; run as 55 and 37 min on 2026-12-18):

1. **2.0.1 baseline.** Flash 2.0.1 plus the DEBUG logger. This is also the rollback test: expect
   the coefficients converted under 2026.12 to come back as firmware defaults. Record what comes
   back, then set the test coefficients again
2. **2.0.2.** OTA the 2.0.2 build plus the DEBUG logger, the same length

For each capture, count:

- [ ] Reads published per channel per hour, against the schedule (as1 1572/h, as2 1524/h, NTC 156/h). The shortfall is the read loss
- [ ] **Cross-channel copies:** reads whose value exactly equals the hub's previous read on a *different* channel. On 2.0.1 these include the stale conversions. On 2.0.2 only chance matches remain (mostly as1 against as2, whose voltages sit close), so 2.0.2's count is the baseline for chance
- [ ] Isolated spikes: a single read more than a few LSB (187.5µV each at gain 6.144) away from both neighbours on its own channel
- [ ] `Conversion timed out` and ADS1115 comm warnings per hour
- [ ] Air speed and globe temperature in InfluxDB over the same windows: spread and outliers

**Pass.** Cross-channel copies on 2.0.2 fall to the chance level. Published reads drop by no more
than the copies that disappeared. No ADS1115 setup failures and no `ads_error_warning`. Result: see
"ADC, 2026-12-18" below.

## Results

### ADC, 2026-12-18 (bench unit C4:18, raw reads at DEBUG, analysis `adc_eval.py`)

Logs and script in `~/samba-bench/2026.12/`. 2.0.1 is the v2.0.1 release source (00dc12e) on
2026.11.0. 2.0.2 is 178ea78 on 2026.12.1. Both had only the logger changed, and both were flashed
over the air back to back.

| | 2.0.1, 10:22–11:17 (55 min) | 2.0.2, 11:18–11:56 (37 min) |
|---|---|---|
| as1 reads / expected (loss) | 1309 / 1439 (9.1%) | 887 / 978 (9.3%) |
| as2 reads / expected (loss) | 1262 / 1395 (9.6%) | 857 / 948 (9.6%) |
| NTC reads / expected (loss) | 140 / 143 (2.0%) | 94 / 97 (3.1%) |
| Cross-channel exact copies | 0 | 0 |
| as1 / as2 SD | 95 / 86 mV | 119 / 113 mV |
| as1 isolated spikes > 50 mV | 32 (5.8 per 10 min) | 40 (10.7 per 10 min) |
| ADS1115 warnings or timeouts logged | none | none |
| `bus_a` timeouts logged | not logged on 2026.11 | 344 (9.2/min) |

- **No measurable change, either way.** Read loss is the same, about 9–10% on each anemometer.
  The NTC difference is 3 reads in 97 against 3 in 143, which is noise. Dropping reads whose
  ready check failed has not cost anything visible.
- **The old bug did not show on this unit.** There were no cross-channel copies on 2.0.1. The old
  code waits the full conversion time (17ms at 64 SPS) before polling the ready bit, so when that
  poll's read fails, the conversion register usually already holds the new result. The stale
  value it read was the right one.
- **The spike rate follows the air, not the firmware.** The anemometer spread was higher during
  the 2.0.2 window (SD 119 against 95 mV, medians up ~0.15 V on both channels together), and the
  spike rate rose with it. as1 is consistently noisier than as2 on both builds, so that is the tip.
- On 2.0.2 a lost read sets a status warning without a log line, so lost reads can only be counted
  from the shortfall against the schedule.

Pass: no regression. The rewrite is accepted for 2.0.2 on correctness grounds (no stale reads can
be published), with no performance change to expect in the field.

### Downgrade (rollback) test, 2026-12-18

- 2.0.2 (2026.12.1) to the 2.0.1-based ADC build (2026.11.0) at 10:22: all 10 test coefficients
  survived. None had been written under 2026.12, so all were still in the old format
- On 2.0.2 at 11:19, CO2 offset set from 23 to 24, so it was written in the new format. At 11:56 the
  unit was downgraded over the air to the release `firmware/samba_v2.0.1.bin` (md5 matches
  `manifest_v2.json`). **CO2 offset came back as its default, 20.0. The nine coefficients not
  rewritten survived.** This matches esphome#22127: values convert lazily on write, and a converted
  value reads as missing on 2026.11
- For the fleet: once 2.0.2 is out, any coefficient written by `samba deploy` or the UI is in the new
  format. Never put a 2.0.1 binary back in `manifest_v2.json` after that, and recalibrate any unit
  that is downgraded by hand

## Weekend soak, started 2026-12-18 14:46 AEDT

Bench unit C4:18 runs the rebased branch at 5fc3da3, built with `version: "2.0.2-soak"` (not committed)
and OTA-flashed over encryption: `samba_5fc3da3_soak_ota.bin`, md5 25579acb1a1bb0cb1bcbb197f669c000,
ESPHome 2026.12.1, built 2026-12-18 12:04:20. Automatic Updates is **on**: the soak runs until the
Monday 15:00 AEDT window, which installs whatever `manifest_v2.json` names then (2.0.1, or 2.0.2 if it
has been released by that time). First upload `HTTP 204` at 14:51. Coefficients
are at firmware defaults. Tags, InfluxDB token, API key and OTA password are unchanged.

Monday morning: evaluate from InfluxDB or the SD card, and do the VOC restart check before 15:00.

### Weekend soak result, 2026-12-21

Evaluated from InfluxDB (`raw`, device `f8b3b7c7c418`), Fri 14:50 to Mon 15:05 AEDT on 2.0.2-soak:

- Uptime continuous to 72.3 h: no reboot
- 868 of 868 expected 5min samples, no gap over 7min; all 15 fields in every sample
- Ranges plausible: Ta 23.2-24.9, RH 58-66, CO2 419-604, PM2.5 2.4-3.2, TVOC 41-343 (mean 64), NOx 1-2,
  air speed 0.06-0.25, LAeq 41-74, WiFi 88-100
- Monday window: restart between 15:05 and 15:15, then `samba info` showed release 2.0.1 / ESPHome 2026.11.0,
  so the timer fired and the HTTPS download and OTA ran on ESP-IDF 6
- Not evaluated from logs: `bus_a` timeout rate, heap, SPL overruns (no serial or API log over the weekend)

### New NVS format reads back what it wrote, 2026-12-21

The VOC restart check could not be done (the Monday update came first), so it was replaced by the same
path on a coefficient: every value of 8 bytes or less, the 8-byte VOC baseline included, goes through it.

The soak image was rebuilt from cd112f1 (CI-only change since 5fc3da3; same md5, 25579acb…) and OTA'd onto
2.0.1. On boot, `CO2 offset [b]` read **24.0**: the value written under 2.0.2 on 2026-12-18 during the
downgrade test, which 2.0.1 had read as 20.0. So the new-format record survived two OTAs and a weekend on
2.0.1, and 2.0.2 reads it back. Set to 24, restarted (`Restart SAMBA`), read back 24.0: pass. Reset to 20.

Consequence for downgrade-then-upgrade only: 2.0.1 neither sees nor deletes the new-format record, so on
returning to 2.0.2 a unit gets the value last written under 2.0.2, not any written under 2.0.1 in between.
The fleet never downgrades, so this matters only on the bench.

Unit left on 2.0.2-soak, coefficients at firmware defaults, auto-update on. Next Monday window installs
whatever `manifest_v2.json` names.

### Release v2.0.2, 2026-12-21

`firmware/samba_v2.0.2.bin` (md5 6c796d8eb4d692995a93abda438c35db, built 17:45:23 from the branch rebased on
main 25eb3c0, tree identical to the soaked one) OTA'd to C4:18 and verified as 2.0.2 / ESPHome 2026.12.1.
Safe-mode check: `Restart SAMBA (Safe Mode)`, API closed and OTA open, the same binary pushed encrypted
with `--building wilkinson`, normal boot afterwards. Safe-mode audit and manifest gate pass.
