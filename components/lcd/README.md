# ST7789 ECG display

Native 240x320 SPI ST7789, rotated to **320x240 landscape**. Confirm the
module's actual resolution before flashing. Implemented with `esp_lcd`
and a small RGB565 renderer; no LVGL dependency or PSRAM requirement.

| Signal | GPIO |
| --- | --- |
| SCLK / MOSI | 14 / 15 |
| CS / DC | 16 / 17 |
| RST / BL | 18 / 21 |
| Menu / Up / Down / OK | 6 / 7 / 8 / 9 |

Buttons are active low: wire each switch between its GPIO and GND.
Internal pull-ups are enabled, with 30 ms debounce and one action per press.
LCD uses SPI3 at 20 MHz; ADS1293 remains on SPI2.
Backlight defaults to active high. Inversion, mirroring and backlight polarity
can be adjusted in `include/lcd.h`; RGB/BGR order is in the panel config in
`lcd.c`. Module-specific gaps/orientation still need hardware verification.

## Views

- Overview: CH1 trace, amber QRS markers, BPM and latest RR.
- Up/Down selects a channel; OK toggles its enlarged view.
- Menu opens settings. OK starts/stops the Wi-Fi AP; Menu closes settings.
  This keeps LCD acquisition running and retains the HTTP server resources.
  When Wi-Fi is re-enabled, reconnect the phone/computer to the AP.
- CH2 and CH3 show **CHUA CO DU LIEU** because firmware only acquires CH1.
  CH1 is labeled by channel rather than a clinical lead: the current routing
  is IN2 minus IN1. Lead I requires the corresponding electrode wiring.
- Missing samples clear the graph continuity; no samples for one second
  hides the trace and BPM. QRS validity comes from the detector.

The trace removes a running baseline and retains the largest absolute
excursion per four samples for display only. Its 276 columns cover about
5.52 seconds, with automatic amplitude scaling (not calibrated mV).
Amber markers use the detector's delay-compensated sample index.
The raw stream and detector input are not modified by display processing.

The display task has lower priority than acquisition. Its 128-entry queue
uses nonblocking sends; dropped display samples reset visual continuity.
A 320x16 DMA strip uses 10,240 bytes rather than a full framebuffer.
Each strip is reused only after the SPI completion callback. A transfer
failure stops the display task and turns off the backlight.

## Validation

`idf.py build` compiles the complete firmware. Host preview/test:

```sh
cc -std=c11 -Wall -Wextra -Werror -Icomponents/lcd \
  components/lcd/lcd_ui.c tests/lcd_ui_preview.c -lm -o /tmp/lcd_ui_preview
/tmp/lcd_ui_preview /tmp
```

This checks strip buffer guards and compares strip output with a full
frame for overview, settings, error, focus and missing-data states.
Preview images under `output/tft-*.png` use synthetic data. They are renders
of the firmware drawing code, not photographs or hardware validation.
Panel colors/orientation, buttons, Wi-Fi cycling, and acquisition timing
under display load still require testing on the board.
