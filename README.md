# aios-apps

Apps for **AIOS** on the OnePlus 8. The AIOS **App Store** reads this repository over HTTPS:

- `catalog.txt`: one line per app, tab separated: `id  version  sha256  size  icon  name  description`.
- `packages/<id>-<version>.tar.gz`: the app, containing `<id>/app.conf` and `<id>/run`.

On the phone, `aios-apps install <id>` downloads the package, checks its SHA-256 against the
catalog, makes sure every file stays inside `<id>/`, and installs it to `/data/aios/apps/<id>`.
Each app keeps its own data in `/data/aios/appdata/<id>`.

## Apps

| App | What it does |
|---|---|
| Calculator | + - x /, brackets, percent |
| Notes | short text notes |
| Clock | time, stopwatch, countdown timer |
| Torch | rear LED on/off (auto-off after 10 min) |
| Level | bubble level from the accelerometer |
| Weather | current weather + 7-day forecast (Open-Meteo, no account) |
| Music | MP3/WAV from `/data/home/Music`, wired headset |
| Recorder | voice memos from the microphone |
| Compass | heading from the magnetometer (calibrate once) |
| Files | browse storage, view text, delete your own files |
| QR code | text or link to QR code |
| Calendar | month view, events, reminders (needs AIOS v56) |
| Camera | viewfinder, multi-frame photos, full/standard resolution, night mode, timer, grid, EV, torch, 180-degree fix |

## Writing an app

Apps are static aarch64 programs using LVGL 9.2 and the small SDK in `sdk/`
(`aios_app_begin()` gives a title bar with Back and a content area; `aios_app_run()` runs until Back).
See `src/` for examples. `tools/package.sh` builds the packages and `catalog.txt`.

Licences: LVGL (MIT), qrcodegen (MIT, Project Nayuki), minimp3 (CC0), tinyalsa (BSD), mbedTLS (Apache-2.0), stb_image_write (public domain). App sources here are part of the AIOS project.
