# Fune on the ESP32-S3 (M5Stack CoreS3)

This branch holds a port of Fune to the M5Stack CoreS3 (ESP32-S3, ESP-IDF 5.5). It has been tested on the device, but it is an **older version** of Fune, a snapshot from 2026-11-08, from before the project took the name Fune. It is far behind `main`: the screens still say Kreisel, the songs use an older format, and the engines and features differ.

It is kept here for people working on ESP32 hardware, for example an ESP32 inside the FM-1. To bring it up to date, start from `main` and carry `platforms/cores3/` across.

- Build: `platforms/cores3/build.sh` (ESP-IDF in Docker, image `espressif/idf:v5.5`)
- Flash: `platforms/cores3/build.sh flash PORT` (needs `esptool` from pip)
- Hardware layer: `platforms/cores3/main/cores3_hw.c` (display, touch FT6336U, audio, power key)

License: MPL-2.0 (`LICENSE`). Third-party parts keep their own licenses (`third_party/`).
