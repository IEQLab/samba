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
- [ ] Monday 04:00 UTC: the update check fires (ESP-IDF 6 has no libc timezone parser, so this proves `Etc/GMT` still resolves). With `manifest_v2.json` at 2.0.1 it should find nothing to install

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
committing. Capture the same length (at least 2h) on each build, one after the other, on this unit:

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
than the copies that disappeared. No ADS1115 setup failures and no `ads_error_warning`.

## Results
