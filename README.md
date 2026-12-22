# PPK2 Power Profiler

Nordic Power Profiler style app for [CardputerZero](https://github.com/CardputerZero) that talks to the
Nordic Power Profiler Kit II (PPK2) over USB serial: live current charts, power output control,
logic inputs, and logging to the app space on the system disk.

## Screenshots

| Simple (dark) | Chart (dark) |
| --- | --- |
| ![Simple mode](screenshot/simple-dark.png) | ![Chart mode](screenshot/chart-dark.png) |
| **Power & sampling** | **Logic inputs** |
| ![Power overlay](screenshot/power-dark.png) | ![Logic overlay](screenshot/logic-dark.png) |
| **App space logs** | **Chart (light)** |
| ![Log overlay](screenshot/logs-dark.png) | ![Chart light](screenshot/chart-light.png) |

## Features

- **Connect & debug**: automatic PPK2 port detection on start, port picker (`5`), live
  connection state, hardware/error messages, device reset (`R`).
- **Live measurement**: streaming current (µA) and digital inputs D0–D7 with dynamic
  sparkline/chart rendering.
- **Simple & Chart modes**: Simple shows the live hero readout, sparkline and 4 stat tiles
  (average, peak, charge, time); Chart shows the full history buffer with zoom (`↑`/`↓`),
  pan (`←`/`→`), Y-axis scroll (`W`/`S`) and fit-to-screen (`F`).
- **Power controls** (`6`): SMU/Ampere mode, VDD output enable, 0.8–5.0 V regulator setpoint
  and sampling rate (100 kHz, 10 kHz, 1 kHz, 100 Hz, 10 Hz).
- **Logging**: uses the app space on the system disk (`~/PPK2_Logs`, created automatically),
  writes `ppk2_*.ppklog` files (`L` toggles recording), and lets you browse and open saved
  logs (`8`) as charts even without a PPK2 attached.
- **Logic inputs** (`G`): show/hide individual D0–D7 channels as coloured rows.
- **CardputerZero UI**: 320×170 LVGL screens, keyboard-first navigation, light/dark theme
  (`T`), toast feedback, `FN+H` help, `FN+J` screenshot. Hold `4` or `ESC` to exit.

## Keys

| Key | Action |
| --- | --- |
| `ENTER` | Run / pause sampling (or open live view while reading a log) |
| `←` / `→` | Pan the chart |
| `↑` / `↓` | Zoom the chart (chart mode) / cycle sampling rate (simple mode) |
| `W` / `S` | Scroll the chart Y axis up / down (chart mode) |
| `DEL` / `Backspace` | Clear live samples |
| `F` | Fit chart |
| `R` | Reset PPK2 device (re-handshake) |
| `L` | Start / stop logging |
| `G` | Logic inputs D0–D7 overlay |
| `T` | Toggle dark / light theme |
| `5` | Serial port picker |
| `6` | Power & sampling overlay |
| `7` | Toggle Simple / Chart view |
| `8` | Log overlay |
| `4` (hold) / `ESC` (hold) | Exit app |
| `FN+H` / `FN+J` | Help / screenshot |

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

- App config (dark mode): `~/.config/ppk2-profiler/ppk2-profiler.conf`
  (installed defaults in `/etc/ppk2-profiler.conf`).
- Saved PPK2 settings (VDD, sampling rate): `~/.config/ppk2-profiler/ppk2.json`.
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
