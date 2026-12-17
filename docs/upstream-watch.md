# Upstream ESPHome work to watch

Internal notes on upstream changes that could replace one of our local components. Nothing here is
scheduled. Check each entry at every ESPHome upgrade, alongside the `captive_portal` and `sgp4x`
re-diffs.

## Storage and filesystem (would replace `sd_spi_card`)

Noted 2026-12-18. Upstream is building the SD-card stack we wrote ourselves in
`components/sd_spi_card`, as a series of PRs:

| PR | Adds | State |
|---|---|---|
| [esphome#23407](https://github.com/esphome/esphome/pull/23407) | `storage`: a `BlockDevice` base for drivers, with range and alignment checks, watchdog feeding during long transfers, a media-change counter, `storage.has_media`, and the `ram_disk` platform | Merged 2026-11-28 |
| [esphome#23430](https://github.com/esphome/esphome/pull/23430) | `filesystem`: a platform base that mounts in `setup()`, remounts when the media changes, and hands out `File` and `Dir` handles from fixed pools sized at build time | Merged 2026-12-02 |
| (follow-ups) | `fatfs`, `sd_spi` and `file` platforms; a `vfs_path` option for use from other tasks | Not merged when this was written |

With `filesystem` alone nothing can mount yet. The first platform, `fatfs`, comes in a later PR. The
`require_fatfs()` helper in the esp32 component (esphome#23374, in 2026.12) belongs to the same
series. It sets FatFs defaults, but `sdkconfig_options` overrides them, and our `CONFIG_FATFS_LFN_*`
settings were kept in the 2026.12.1 build.

Why it is worth moving to eventually:

- **Media changes are handled by the framework.** A media-generation counter makes open handles
  fail with `FS_ERROR_CLOSED` after a card swap. Today `sd.yaml` does that work by hand: the
  `on_mount` `sd_logfile` check, the 5min `sdmmc_get_status` presence check, and the remount after
  two failed writes.
- **No allocation on open.** Handles come from pools sized at build time (32 files, 8 directories
  at most). That fits the no-heap-after-`setup()` rule.
- **Handles are closed in `on_shutdown()`**, so buffered data reaches the card before a restart.
- **We would stop maintaining** the ESP-IDF calls in `sd_spi_card` (`esp_vfs_fat`, `sdmmc_cmd`,
  SPI host setup). The move to ESP-IDF 6 already broke it once (`HSPI_HOST`, removed in 6.x).

Do not move until all of these hold:

1. `fatfs` and `sd_spi` are merged and have shipped in at least one release with no breaking
   follow-up.
2. It can do everything `sd_spi_card` does for us: `create_file`, `append_file`, `file_exists`,
   long filenames, the `sd_erase` action behind the deploy gate, and the reads behind
   `sd_file_server` (directory listing and streamed downloads to the home app, docs/home-sync.md).
   `sd_file_server` serves from the HTTP server task, so it needs the `vfs_path` option or another
   way to call from a task other than the main loop.
3. It keeps the failure behaviour in CLAUDE.md "SD Card": no empty log per boot, and no headerless
   recreated log after an erase or a card swap.
4. A bench soak covers card removal and reinsertion, a full card, and the `samba deploy` erase.

## ADS1115 rewrite (2026.12, esphome#22399 and #22895)

Not a replacement candidate. Recorded here because it changed the read path behind globe
temperature and air speed.

- **Our YAML is unchanged** (no keys or options changed), and so is the `adc.yaml` retry:
  `setup()` still marks the hub failed when its one config write fails (`setup_check`), so the
  30s `reset_to_construction_state()` retry is still needed. It now has one setup transaction to
  lose instead of two, since the probe read of the conversion register is gone.
- **Fixes a wrong-channel reading.** Up to 2026.11 a *failed* read of the config register during
  the ready poll left the loop as if the conversion had finished. The component then read the
  conversion register, which still held the previous result, often from another multiplexer input
  (as1, as2 or the NTC). That value was published as a good reading and stamped `ads_*_last_ok`. It
  now returns NaN and publishes nothing. On `bus_a`, where the K30 costs reads regularly, this was
  a real source of occasional cross-channel samples in air speed and globe temperature, partly
  hidden by the median filters.
- **Expect slightly more staleness counted.** Those failures used to look like fresh reads. Now they
  count towards `ads_error_count` and `ads_unhealthy`. They are single, spread-out losses, far below
  the restart thresholds.
- **The timeout log changed** from `Reading ADS1115 timed out` to `Conversion timed out`. It still
  means the chip answers but never reports the conversion done within 100ms. A failed bus read is
  now a comm warning (`status_comm_check`), cleared after the next good conversion read.
- Conversion delays come from a formula that the PR checked against every value in the old tables,
  so they are unchanged. For our rates, 64 SPS (air speed) is 17ms and 16 SPS (NTC) is 63ms.
