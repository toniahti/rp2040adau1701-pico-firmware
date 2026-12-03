# RP2040ADAU1701 Pico Firmware

Standalone Pico SDK C++ firmware for controlling the ADAU1701 from an RP2040
Pico.

## Features

- ADAU1701 biquad filters, gain, volume, and phase using safeload I2C writes
- Five presets, including flash-backed settings
- SSD1306 128x64 menu and frequency-response graph
- Rotary encoder and button navigation, display dimming, and display timeout

## Wiring

| Device | Pico GPIO |
| --- | --- |
| ADAU1701 SDA / SCL | 4 / 5 (I2C0, 400 kHz) |
| SSD1306 SDA / SCL | 2 / 3 (I2C1, 100 kHz) |
| Button | 6 (active low, pull-up enabled) |
| Encoder DT / CLK | 7 / 8 |

The I2C addresses are configured in `dsp.cpp` (ADAU1701 `0x34`) and
`display.cpp` (SSD1306 `0x3c`).

## Code layout

- `main.cpp` handles the menu, encoder/button input, and runtime loop.
- `dsp.hpp` / `dsp.cpp` contain ADAU1701 safeload communication and filter math.
- `display.hpp` / `display.cpp` implement the SSD1306 framebuffer, text, and graph.
- `preset_store.hpp` / `preset_store.cpp` manage defaults and flash persistence.

## Build

Open the repository as a VS Code workspace to use the included Pico project
settings, or build from the repository root with:

```powershell
cmake -S . -B build -G Ninja
cmake --build build
```

Set `PICO_SDK_PATH` to an installed Raspberry Pi Pico SDK if it is not already
set in the environment. The project defaults to the `pico` board. Set
`PICO_BOARD` and `PICO_FLASH_SIZE_BYTES` for a different board or flash size.

The build produces `rp2040_adau1701.uf2` in `build`; copy it to the Pico while
it is in BOOTSEL mode. The final two 4 KiB flash sectors store alternating,
CRC-checked preset records. A build check ensures the firmware binary does not
overlap the reserved sectors. Presets save after two seconds without edits and
when leaving an edit or loading another preset.
