# PPK2 Power Profiler

Nordic Power Profiler style app for [CardputerZero](https://github.com/CardputerZero) that talks to the
Nordic Power Profiler Kit II (PPK2) over USB serial: live current charts, power output control,
D0–D7 input status, and logging to the app space on the system disk.

## Screenshots

| Simple (dark) | Chart (dark) |
| --- | --- |
| ![Simple mode](screenshot/simple-dark.png) | ![Chart mode](screenshot/chart-dark.png) |
| **Config** | **App space logs** |
| ![Power overlay](screenshot/power-dark.png) | ![Log overlay](screenshot/logs-dark.png) |
| **Chart (light)** | |
| ![Chart light](screenshot/chart-light.png) | |

## Features

- **Connect & debug**: automatic PPK2 port detection on start, port picker (`5`), live
  connection state, hardware/error messages, device reset (`R`).
- **Live measurement**: streaming current (µA) and digital inputs D0–D7 with dynamic
  sparkline/chart rendering.
- **Simple & Chart modes**: Simple shows the live hero readout, sparkline and 4 stat tiles
  (average, peak, charge, time); Chart shows the full history buffer with zoom (`↑`/`↓`),
  pan (`←`/`→`), Y-axis scroll (`W`/`S`) and fit-to-screen (`A`). The arrow cluster works both
  as real arrow keys and as its Fn-layer letters `F`/`X`/`Z`/`C` without holding Fn.
- **Power controls**: `Out` (`4`) toggles the DUT supply output — turning it on asks for
  confirmation (`←`/`→` + `ENTER`: Power ON / Cancel / Modify, where Modify opens the power
  overlay); turning it off is immediate. While viewing a log the same button becomes `Exit`
  and returns to live mode. Config overlay (`6`) sets SMU/Ampere mode, VDD output
  enable, 0.8–5.0 V regulator setpoint and sampling rate (100 kHz, 10 kHz, 1 kHz, 100 Hz,
  10 Hz), plus app settings: language (English / 中文), theme (dark / light) and
  auto-connect on/off. Language and theme preview live while adjusting; `ENTER` applies and
  saves, `ESC` cancels and restores the preview.
- **Logging**: uses the app space on the system disk (`~/PPK2_Logs`, created automatically),
  writes `ppk2_*.ppklog` files (`L` toggles recording), and lets you browse saved
  logs (`8`) — open one as a chart even without a PPK2 attached, or delete it with a
  confirmation dialog (`D` / `DEL`).
- **CardputerZero UI**: 320×170 LVGL screens, keyboard-first navigation, light/dark theme
  (`T`), toast feedback, `FN+H` help, `FN+J` screenshot. Hold `ESC` to exit.

## Keys

| Key | Action |
| --- | --- |
| `ENTER` | Run / pause sampling (or open live view while reading a log) |
| `←` / `→` | Pan the chart |
| `↑` / `↓` | Zoom the chart (chart mode) / cycle sampling rate (simple mode) |
| `F` / `X` / `Z` / `C` | Arrow layer: act as `↑` / `↓` / `←` / `→` by default (no Fn hold needed) |
| `W` / `S` | Scroll the chart Y axis up / down (chart mode) |
| `DEL` / `Backspace` | Clear live samples |
| `A` | Fit chart |
| `R` | Reset PPK2 device (re-handshake) |
| `L` | Start / stop logging |
| `T` | Toggle dark / light theme |
| `4` | DUT power output on/off toggle (on asks to confirm: `←`/`→` + `ENTER` for Power ON / Cancel / Modify); becomes `Exit` back to live mode while viewing a log |
| `5` | Device: disconnect / open serial port picker |
| `6` | Config overlay (power, sampling, language, theme, auto-connect) |
| `7` | Toggle Simple / Chart view (`View` button) |
| `8` | Log overlay (browse, open, delete logs) |
| `ESC` (hold) | Exit app |
| `FN+H` / `FN+J` | Help / screenshot |

Keys `4`–`8` map to the bottom nav bar buttons from left to right:
`Out`/`Exit` (log view), `Device`, `Config`, `View`, `Logs`.

## Build

Desktop simulator (macOS arm64):

```sh
cmake --preset darwin-arm64
cmake --build build/darwin-arm64 --config Debug --target ppk2_profiler -j 8
```

Device package (aarch64 Debian, via Docker builder image):

```sh
cmake --workflow --preset cp0-cross-package
```

The package is written to `dist/PPK2PowerProfiler_<version>_rev1_arm64.deb`.

## Runtime paths

- App config (default dark mode): `~/.config/ppk2-profiler/ppk2-profiler.conf`
  (installed defaults in `/etc/ppk2-profiler.conf`).
- Saved settings (VDD, sampling rate, language, theme, auto-connect):
  `~/.config/ppk2-profiler/ppk2.json` (takes precedence over the default theme).
- Logs: `~/PPK2_Logs/ppk2_YYYYMMDD_HHMMSS[_NN].ppklog` (app space on the system disk).
- Debug overrides: `FW_PPK2_PORT` (force a PPK2 serial device),
  `FW_PPK2_SERIAL_PORT` (inject a serial port for testing),
  `FW_PPK2_STORAGE_DIR` (override the log directory),
  `FW_PPK2_CONFIG_DIR` (settings/config directory).

## Project layout

- `src/model` — PPK2 protocol codec, `.ppklog` storage, serial port discovery, settings.
- `src/viewmodel` — reactive state, worker thread for serial I/O, key handling.
- `src/view` — LVGL PPK2 screen, widgets, theme.
- `src/platform` — Linux input (keypad/hotkeys), device status, screenshot service.
- `src/app` — application lifecycle, screen manager, asset manager.

## License

MIT
