# BLE Mesh environmental monitoring on EFR32xG21

Temperature and humidity from sensor to cloud: bare-metal firmware for Silicon Labs EFR32MG21, an encrypted Bluetooth Mesh link, a PC gateway written in C, a Supabase database, a web dashboard and an Android app.

Solo course project, *Computer Communication and Data Acquisition* lab, HCMUS, 2026. Developed with AI-assisted coding.

![Three EFR32xG21 boards: sensor, mesh client, mesh server](docs/img/hardware.jpg)

```
HTU21 (I2C)  ┐
DHT22 (1-wire)┴► SENSOR ──BLE adv, AES-CCM──► CLIENT ──BLE Mesh──► [RELAY] ──► SERVER ──UART──► PC app (C)
                   │                          compress + encrypt                                 │
                   └─► Android app                                          SQLite ◄─────────────┴──► Supabase ──► dashboard
```

## Highlights

- **Sensor drivers written from scratch.** HTU21 over I2C with CRC-8; DHT22 by timing its pulses with the Cortex-M33 cycle counter.
- **Two sensors that check each other.** When their temperatures differ by more than 5 °C, the sensor that jumped away from its own last good reading is rejected and the other one takes over, corrected by the offset learned while both agreed. This runs before the filter, so a wrong value never enters its buffer.
- **Compression before encryption.** Quantised, delta-coded batches of 1–8 samples, so a batch uses fewer mesh segments.
- **Three security layers.** AES-128-CCM on the advertisements, standard Bluetooth Mesh security, and a second end-to-end layer from client to PC: relay and server only ever see ciphertext. Replayed counters are rejected.
- **Own AES-CCM in portable C**, shared by MCU and PC and ported to Dart. Checked against FIPS-197, RFC 3610 and 2000 random cases versus Windows CNG.
- **One mesh firmware, four roles**, picked with the board buttons and stored in flash. The provisioner configures every node automatically.
- **Survives faults.** Framed UART protocol (CRC-16, ACK/NACK, retry, reconnect); the PC app buffers in SQLite and uploads the backlog when the network returns, without duplicates.

![Dashboard while a hand covers the sensors](docs/img/dashboard.png)

## In pictures

| Sensor node connected to the PC | HTU21 (blue) and DHT22 (white) |
|---|---|
| ![Laptop with dashboard, board and sensors](docs/img/system.jpg) | ![The two sensors on a breadboard](docs/img/sensors.jpg) |

| LCD: both sensors, sampling and advertising period | PC app: live mesh statistics |
|---|---|
| ![Board LCD](docs/img/lcd.jpg) | ![Mesh statistics in the PC app](docs/img/mesh_stats.png) |

<img src="docs/img/ble_raw.jpg" alt="Plain advertisement in Simplicity Connect" width="380">

The unencrypted advertisement of `sensor_basic`, seen in the vendor's Simplicity Connect app. Values are little-endian × 100:

| `01` | `FD` | `CC09` | `D20F` | `BA09` | `271A` | `03` |
|---|---|---|---|---|---|---|
| version | sequence | HTU21 25.08 °C | 40.50 %RH | DHT22 24.90 °C | 66.95 %RH | both sensors valid |

`sensor_adv` sends the same data encrypted, so a scanner without the key sees only ciphertext.

## Measured results

Three boards side by side, a few minutes per run, 4 December 2026:

| Batch size, addressing | Batches delivered | Samples delivered | RTT min / avg / max (ms) | Compression |
|---|---|---|---|---|
| N=4, group address | 75.0 % | 74.1 % | 320 / 693 / 1191 | 1.57× |
| N=8, group address | 54.5 % | 46.8 % | 302 / 641 / 1191 | 1.77× |
| N=4, unicast | **100 %** | 96.2 % | 619 / 752 / 896 | 1.62× |
| N=8, unicast | **100 %** | 98.9 % | 568 / 617 / 693 | 1.95× |

Segmented messages sent to a group address have no per-segment acknowledgement, so one lost segment loses the whole batch. The client now learns the server's address from its first reply and switches to unicast. An earlier 3-minute run with N=4 on the group address also reached 100 %, so the group result varies between runs.

| Security test, 60 s | Rejected | Accepted |
|---|---|---|
| Sensor with one wrong key byte | 39 (bad MIC) | 0 |
| Sensor with its counter rolled back | 34 (replay) | 0 |

Sensor board: 4.20 mA average (13.97 mW), LCD on, 5 s sampling, 1 s advertising.

Sensor cross-check, 24 December 2026:

- On an ESP32 with the real HTU21 and DHT22 and faults injected in software ([log](docs/data/crosscheck_esp32.txt)): losing the HTU21 moved the reported temperature from 30.70 to 30.69 °C, and ten false zero readings from the DHT22 were all rejected.
- Replayed over 4,618 readings stored during the project (menu 18 of the PC app): a usable temperature in 99.2 % of them. It rejected 26 zero readings that the DHT22 had marked as good, and 5 taken at 100 %RH when only the DHT22 had warmed up.

### Limitations

- Short runs at close range; distance and walls are not measured yet.
- The relay role is implemented but was not tested on hardware: with three boards the path was client → server.
- N=8 batches really held 6–7 samples, because a batch is sent after 30 s at the latest.
- Keys are compiled into the firmware. Erasing the sensor's flash rolls its counter back, which can repeat a nonce under the same key, and the client's replay table is lost on reset. A product would need per-device keys, key rotation and a stored replay table.
- The two sensors disagree by about 27 %RH. Without a reference hygrometer we cannot say which one is off.
- The cross-check compares temperature only and exists in `sensor_basic` only. Its EFR32 image builds but has not been flashed; the run above was on an ESP32. A heat source next to one sensor looks the same as a fault.

## Repository

| Folder | Content |
|---|---|
| `firmware/sensor_basic` | Stand-alone sensor node: drivers, cross-check, filters, LCD, UART protocol, plain advertising |
| `firmware/sensor_adv` | Same node with encrypted advertising |
| `firmware/mesh_node`, `mesh_provisioner` | Mesh client / relay / server, and the provisioner |
| `firmware/common` | Protocol, compression and crypto shared with the PC app |
| `firmware/build_support` | Configuration and files generated by Simplicity Studio |
| `pc_app` | Windows gateway in C: serial, SQLite, cloud upload, mesh statistics |
| `dashboard`, `database` | Single-file web dashboard; Supabase schema with row-level security |
| `mobile_app` | Flutter scanner, plus an experimental RSSI indoor-positioning tab |
| `tests` | Unit tests for compression, crypto and the sensor cross-check |
| `docs` | [Protocols and code map](docs/he_thong.md) (Vietnamese), raw mesh log, cross-check log |

Code comments are in Vietnamese. `si7021` in names refers to the HTU21, which uses the same commands and address.

## Build

**Hardware:** 3 × BRD4180B on BRD4001A, HTU21 (SCL PB00, SDA PB01), DHT22 (data PC01, EXP6).

**Keys.** Copy `firmware/common/secrets.example.h` to `secrets.h` and fill in random keys. Use the same `GTMT_KEY_L1` in `mobile_app/lib/gtmt_keys.dart` and the same `GTMT_KEY_L3` as `l3_key` in `pc_app/config.ini`. The example files hold public demo keys.

**Firmware** (Simplicity Studio 5, SDK 2024.6.2, GNU ARM 12.2). New boards also need the Bluetooth bootloader.
```powershell
powershell -ExecutionPolicy Bypass -File firmware\build_firmware.ps1
```

**PC app and tests** (MinGW-w64)
```powershell
cd pc_app; copy config.example.ini config.ini; .\build.bat; .\gtmt_pc.exe
cd ..\tests; .\run_tests.bat
```

**Cloud.** Run `database/supabase_schema.sql` in a Supabase project, create a user, then put the URL, publishable key and login in `config.ini`.

**Network setup.** Flash `mesh_node` on two boards and choose the roles with the buttons, flash `mesh_provisioner` on the third and wait until both nodes are configured, then reflash the third with `sensor_adv`.

## Third-party code

`pc_app/sqlite3.*` is SQLite (public domain). Files in `firmware/build_support`, the `fallback` folders and `main.c` come from or are generated by the Silicon Labs Simplicity SDK and keep its licence terms.
