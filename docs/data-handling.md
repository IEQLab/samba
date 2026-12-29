# SAMBA data handling: what is recorded, where it goes, who can see it

*Drafted 2026-12-18 against main at 478a898 (firmware 2.0.1, ESPHome 2026.11.0) and samba_home
as checked out that day. It covers the device and the app. Server-side hosting, access and
retention for the lab's own deployment are documented for lab members in the lab guide, not here. Written to answer ethics and data
agreement questions about SAMBA in occupied spaces, homes and bedrooms included. Every claim
cites the file and line it rests on. Anything the code does not settle is in section 11 and is
not stated as fact anywhere else. Re-check the citations whenever `config/spl.yaml`,
`components/sound_level_meter/`, `config/sample.yaml`, `config/sd.yaml`, `config/influx.yaml` or
`config/fileserver.yaml` changes.*

The plain-language version for ethics applications, with paste-ready Protocol and PIS wording,
is the lab guide page *SAMBA in Human Research* (`lab_guide/docs/operations/samba_human_research.md`).

## 1. Version

| Item | Value | Evidence |
|---|---|---|
| Firmware | 2.0.2, the version the 2.x fleet updates to | `samba.yaml:15`; `firmware/manifest_v2.json:3` |
| Framework | ESPHome 2026.12.1 minimum, ESP-IDF | `samba.yaml:12`; `CLAUDE.md:5,8` |
| Hardware | "SAMBA v2": ESP32-WROOM-32E (16 MB flash, no PSRAM), a main board and a remote board joined by an RJ45 lead | `README.md:3`; `CLAUDE.md:5`; `README.md:74-81`; `pcb/main`, `pcb/remote` |
| PCB revision | Not recorded in the repo | UNKNOWN (section 11) |

The line numbers cited below are those of 2.0.1. Version 2.0.2 updated ESPHome and changed how the VOC
baseline is kept.

## 2. What is measured and what is stored per sample

A cron task on the RTC runs `sensor_sample` at every fifth minute, on the minute
(`config/rtc.yaml:18-22`). Nothing is published in the first 2 minutes after boot
(`config/sample.yaml:15-18`). Each sample writes one row to the SD card
(`config/sample.yaml:78-103`) and one InfluxDB upload (`config/sample.yaml:111-115`).

| Field (SD / InfluxDB) | Measurand | Sensor | Poll rate | Evidence |
|---|---|---|---|---|
| `ta` / `air_temp` | Air temperature, °C | SHT40 | 30 s | `README.md:61,95` |
| `rh` / `rel_humidity` | Relative humidity, % | SHT40 | 30 s | `README.md:61,96` |
| `tg` / `globe_temp` | Globe temperature, °C | NTC thermistor | 23 s | `README.md:62,97` |
| `as` / `air_speed` | Air speed, m/s | 2 thermal anemometers | 2.3 s | `README.md:63,98` |
| `mrt` / `rad_temp` | Mean radiant temperature, °C (derived) | — | — | `config/sample.yaml:94`; `config/influx.yaml:30` |
| `co2` / `co2` | CO2, ppm | SenseAir K30 (NDIR) | 27 s | `README.md:64,99`; `config/co2.yaml:15` |
| `pm25` / `pm25` | PM2.5, µg/m³ | Plantower PMS5003T | ~1 s (continuous) | `README.md:65,100` |
| `tvoc`, `nox` | VOC and NOx index | Sensirion SGP41 | 30 s (1 Hz internally) | `README.md:66,101-102`; `CLAUDE.md:153` |
| `lux` / `illuminance` | Illuminance, lux | TI OPT3001 | 20 s | `README.md:67,103` |
| `laeq`, `la90`, `la10` | A-weighted sound levels, dB(A) | ICS-43434 MEMS microphone | 125 ms blocks | `README.md:68,104`; section 3 |

Per row: a UTC timestamp to the second and the 13 numbers above, about 85 bytes, 24 KB a day
(`docs/home-sync.md:110-125`). A failed sensor is written as `nan` (`CLAUDE.md:76-78`).

InfluxDB also receives a `device_status` measurement with Wi-Fi signal strength and uptime
(`config/influx.yaml:40-41`).

## 3. Sound: levels only, never audio

**No audio is recorded, stored, transmitted or exposed.** The trace:

1. **Capture.** `config/spl.yaml:15-23` defines one I2S microphone, `samba_mic`, 48 kHz, 32-bit.
   Its only consumer in the whole configuration is `sound_level_meter`
   (`config/spl.yaml:26-29`). No component that streams or stores audio is configured: a search
   of every YAML file for `voice_assistant`, `micro_wake_word`, `media_player`, `speaker`, `udp`,
   `packet_transport`, `web_server` and `mqtt` finds nothing, and the only `samba_mic` references
   are those two (2026-12-18).
2. **Ring buffer, 64 ms.** The microphone callback copies each block into a ring buffer
   (`components/sound_level_meter/sound_level_meter.cpp:85-95`) sized at 64 ms of audio
   (`config/spl.yaml:35`; created at `sound_level_meter.cpp:165-166`). It is overwritten
   continuously and freed when the task stops (`sound_level_meter.cpp:229`).
3. **Working buffers, 20 ms.** The audio task reads 20 ms at a time into float buffers
   (`sound_level_meter.cpp:13,171,255-268`), applies the microphone EQ and A-weighting filters in
   place (`sound_level_meter.cpp:270-292,571-598`; coefficients `config/spl.yaml:50-67`) and
   discards them on the next read (`sound_level_meter.cpp:205`).
4. **Reduction to a level.** Each 125 ms block is reduced to a single mean-square energy and then
   one number in dB (`sound_level_meter.cpp:363-382`). The raw samples are not kept.
5. **Five-minute window of levels, not audio.** The only thing retained is the last 5 min of
   those 125 ms levels, 2,400 values, each rounded to 0.1 dB and stored as a 16-bit integer, plus
   a histogram of them (`components/sound_level_meter/stats_window.h:6-15,30-38`;
   `config/spl.yaml:78-89`). A sequence of 8 dB values per second cannot be turned back into
   sound or speech.
6. **Outputs.** Once a minute the window yields LAeq (energy mean), LA90 and LA10
   (`sound_level_meter.cpp:387-394`; `config/spl.yaml:83-98`). These internal sensors are copied
   into three template sensors (`config/spl.yaml:104-136`), and the 5-minute sample writes those
   three numbers and nothing else to SD and InfluxDB (`config/sample.yaml:100-102`;
   `config/influx.yaml:37-39`).
7. **No other path.** The component contains no file, socket or HTTP call: the only `write` is
   into the ring buffer (`sound_level_meter.cpp:92`) and its log lines report CPU and buffer
   use, never samples (`sound_level_meter.cpp:114,126`). Its log level is ERROR in any case
   (`samba.yaml:41`). Audio never reaches the SD card, so it cannot reach the home app either.

All audio memory is volatile RAM. Nothing about sound persists across a power cycle.

## 4. Data flows

| Path | What | Transport | At rest | Evidence |
|---|---|---|---|---|
| SD card | CSV log | local SPI | Plain text, FAT32, not encrypted | section 4.1 |
| InfluxDB v2 endpoint | 13 IEQ fields + Wi-Fi/uptime, tagged | HTTPS, certificate verified | The configured server | section 4.2 |
| Native API (Home Assistant, lab client) | Live entity states, settings | Noise-encrypted once keyed | Wherever the client stores it | section 4.3 |
| SAMBA Home app | SD log rows | Plain HTTP on the home LAN, digest auth | SQLite on the phone | section 4.4 |
| Outbound housekeeping | No measurements | NTP; HTTPS to GitHub | — | section 4.5 |

### 4.1 SD card

- One file per boot, created at the first sample, named `<MAC without colons>_<yymmdd>_<HHMM>.txt`
  in UTC at the card root (`config/sd.yaml:24-35`; `CLAUDE.md:389`).
- Header: firmware version and the three location tags, then the column names
  (`config/sd.yaml:39-47`). Rows as in section 2 (`config/sample.yaml:81-104`).
- Written whether or not the network works; the row goes in before the upload is attempted
  (`config/sample.yaml:70`). The *SD Card Write* switch can stop it (`config/sd.yaml:94-108`).
- `sd_erase` over the native API wipes the card (`config/sd.yaml:52-62`).
- No encryption at rest anywhere in `components/sd_spi_card`.

### 4.2 InfluxDB upload

- The device uploads over HTTPS (`config/influx.yaml:19`; `components/influxdb/influxdb.cpp:56`)
  with certificate verification on (`config/ota.yaml:41`).
- The token is one per building, written at deployment and never compiled in or reported back
  (`CLAUDE.md:469-479`). A unit with no token uploads nothing (`config/influx.yaml:14-16`).
- Every point is tagged `building`, `level`, `zone` and `device` (MAC)
  (`config/influx.yaml:20,44-47`; `influxdb.cpp:253-255`).
- **Endpoint.** Host, org and bucket are build-time values in `secrets.yaml`, so any InfluxDB v2
  compatible server can receive the data. A deployment that must keep data in a particular
  country points its build at a server hosted there. Where the server is, who can read it and how
  long it keeps data are properties of the deployment, not of the firmware.
- **Retention in the reference set-up.** `raw` 90 days at 5 min; `hourly` 2 years; `daily`
  indefinite (`CLAUDE.md:534-538`).

### 4.3 Native API (Home Assistant and the lab's `samba` client)

- Noise encryption with a key set at deployment, one per building (`config/homeassistant.yaml:8-12`;
  `CLAUDE.md:461-468`). An unkeyed unit accepts unencrypted connections until it is keyed
  (`README.md:191`).
- Exposes the live measurements, the tags, calibration numbers, switches, IP address and MAC
  address (`config/diagnostics.yaml:45-57`). It does not expose audio (section 3).
- Home Assistant is optional: a unit needs no HA server, and the native API sends data only to a
  client that connects to it.

### 4.4 SAMBA Home app and the file server

- Off unless a per-unit pairing password is set; without one, port 80 stays closed once Wi-Fi is
  up (`config/fileserver.yaml:26-35`; `CLAUDE.md:495-502`).
- Serves only `.txt` files at the SD root, read-only, plus four switches (SD, InfluxDB, LED,
  updates) and three actions (identify, sample now, restart) (`config/fileserver.yaml:8-24`;
  `components/sd_file_server/sd_file_server.cpp:178-180`; `docs/home-sync.md:43-93`).
- Plain HTTP on the LAN with HTTP Digest auth: the password never crosses the network, the
  readings do, unencrypted (`docs/home-sync.md:49,416-417`).
- Pairing is a QR label on the unit encoding the MAC and the password (`docs/home-sync.md:230-232`).
- The app keeps a SQLite copy of the rows on the phone and can export CSV through the share sheet
  (samba_home `docs/home-sync.md`, sections 5 and 6). It has no server of its own and no cloud
  ("No Home Assistant, no InfluxDB, no cloud", `docs/home-sync.md:9`). The Android build disables
  OS backup (`android:allowBackup="false"`, samba_home `android/app/src/main/AndroidManifest.xml:22`)
  and strips ML Kit's usage reporting to Google (samba_home `docs/home-sync.md`, A4 notes).
  The iOS code does not exclude its store from iCloud or device backup, so on an iPhone the readings
  are included in the owner's own backups.
- Distribution: currently iOS by TestFlight, Android by Play internal testing (samba_home
  `docs/home-sync.md`, section 6). The planned release is an unlisted App Store page, reached only by
  a link, and a Google Play closed test that participants join through a Google Group and an opt-in
  link (samba_home `docs/app-store/listing.md`, `docs/play-store/listing.md`).

### 4.5 Housekeeping traffic (no measurements)

- NTP to `pool.ntp.org` (`config/rtc.yaml:53-59`).
- Firmware check against GitHub every 12 h, install on Mondays 04:00 UTC (`config/ota.yaml:30-35`;
  `config/rtc.yaml:45-50`; `README.md:177`). The *Automatic Updates* switch turns it off.
- mDNS on the LAN advertises the unit's MAC and firmware version (`docs/home-sync.md:38-40`).

## 5. Identifiers

| Identifier | Where it goes | Evidence |
|---|---|---|
| MAC address | SD file name; InfluxDB `device` tag; mDNS; hotspot name (last 3 bytes, `samba-xxxxxx`) | `config/sd.yaml:26-35`; `config/influx.yaml:20`; `README.md:184` |
| `building`, `level`, `zone` | SD header; InfluxDB tags | `config/sd.yaml:42-46`; `config/influx.yaml:44-47` |
| Home Wi-Fi SSID and password | Device NVS only, not encrypted; never uploaded | `config/wifi.yaml:9`; `CLAUDE.md:504-513` |
| IP address | Native API diagnostic entity | `config/diagnostics.yaml:46-50` |

- No names, addresses or locations are stored on the device or uploaded beyond the three tags.
- **Tags can be study IDs.** Each is free text, 1 to 24 characters of `[A-Za-z0-9_-]`, sanitised
  on the device (`config/tags.yaml:9-18,75-93`). Use lowercase tags. Use a study code for `building`
  (e.g. `slp014`), and a room code for `zone` (e.g. `bed1`).
- Keep the ID-to-person key in the study's own secure storage, never in device tags or
  deployment records.
- The device name is `samba-<MAC suffix>` (`samba.yaml:8-11`) and cannot be set per unit.

## 6. Participant set-up

From samba_home `docs/getting-started.md`, the household sheet (about 10 minutes):

1. Place the unit in the room to be measured and plug it in.
2. Join the unit's open hotspot `samba-xxxxxx`; the setup page opens (or go to
   `http://192.168.4.1`); pick the home 2.4 GHz network and enter its password
   (`README.md:183-185`; `config/wifi.yaml:8-17`).
3. Only if the app is used: install SAMBA Home, scan the QR label, allow camera and local network
   access.

The hotspot is open and the Wi-Fi password crosses it unencrypted to the unit
(`CLAUDE.md:511`). With `ap: {}` (`config/wifi.yaml:10`), ESPHome's default is to bring the
hotspot back when the unit cannot reach its saved network, so a router outage can make
`samba-xxxxxx` reappear for a while.

**Offline mode.** A unit with no Wi-Fi keeps logging to SD on the RTC clock
(`config/sample.yaml:64-104`; `config/rtc.yaml:8-22`). Nothing is transmitted. The participant
does nothing beyond plugging it in.

## 7. Access and retrieval for a research team

- **InfluxDB.** Readers are whoever the operator of the configured server grants access to.
- **SD card.** Remove the card and read the `.txt` files on any computer, or pull them over the
  LAN with the pairing password (`docs/home-sync.md:43-52`). `sd_erase` then clears it.
- **Native API.** Live values only, to a holder of the building key.

## 8. Light and noise at the bedside

- **Status LED.** One RGB LED, on by default (`config/globals.yaml:42-45`). Brightness 2% for the
  5-minute white blink (`config/sample.yaml:24-30`), up to 4% for fault pulses, 3% for the boot
  flash (`config/led.yaml:22-39`). The *Status LED* switch turns off every indication, persists
  across reboots and updates, and is available in the home app (`README.md:125-129`;
  `config/fileserver.yaml:18`). *Identify* still blinks it at 25% for 6 s, only on purpose
  (`config/led.yaml:40-50`; `docs/home-sync.md:64`). **Set it off before a bedroom deployment.**
- **PM2.5 fan.** The PMS5003T has an internal fan and is polled continuously (`README.md:100`;
  no sleep interval in `config/pm25.yaml`), so the fan runs all the time. It is not audible
 .
- **CO2 sensor.** The K30's NDIR lamp fires every 2 s (`CLAUDE.md:141`) and the pulses can be seen
  through the housing. For bedroom deployments, an insert in the housing to screen them is
  under consideration.
- **Microphone.** Passive; it emits nothing.

## 9. Calibration, maintenance and consumables

- Each unit is calibrated in the lab; coefficients live in NVS and are set over the native API,
  not compiled in (`README.md:171,181`; `config/calibration.yaml`).
- CO2 automatic baseline correction every 180 h (`config/co2.yaml:16`).
- VOC index learns its baseline in the first 45 min after first boot; boot the unit in the room it
  will monitor (`README.md:187`).
- The unit restarts itself at most once an hour on a sustained K30 or ADS1115 fault
  (`README.md:121`).
- SD card: SanDisk 32 GB. At about 9 MB per year (`docs/home-sync.md:124-125`)
  a card lasts years; no routine replacement.
- **Before reuse,** clear the participant's Wi-Fi credentials and log. `samba flash serial --erase`
  wipes NVS (Wi-Fi, keys, coefficients); `sd_erase` or
  a reformat clears the card.

## 10. Credentials held on the device

Native API key, InfluxDB token, OTA password (one per building) and the pairing password (one per
unit), all set at runtime into NVS (`CLAUDE.md:453-502`). NVS is not encrypted (`CLAUDE.md:512`).
`secrets.yaml` holds the InfluxDB host, port, org and bucket used at build time; the local copy
also holds legacy keys (`wifi_*`, `hotspot_*`, `enterprise_*`, `influx_token`, `ota_password`)
that no config file references (`config/substitutions.yaml:11-14` are the only `!secret` uses).

## 11. Open items

1. **PCB revision** and enclosure description; power supply (USB-C adapter) rating.
2. **NDIR screen insert** for bedroom deployments: design and whether it affects CO2 readings.
3. **iOS backup.** Whether the SAMBA Home store should be excluded from iCloud backup.
4. **Recalibration interval** between deployments.
