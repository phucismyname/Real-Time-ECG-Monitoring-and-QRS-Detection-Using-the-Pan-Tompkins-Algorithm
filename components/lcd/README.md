# ST7789 ECG display

Native 240x320 SPI ST7789, rotated to **320x240 landscape**. Confirm the
module's actual resolution before flashing. Implemented with `esp_lcd`
and a small RGB565 renderer; no LVGL dependency or PSRAM requirement.

| Signal | GPIO |
| --- | --- |
| SCLK / MOSI | 14 / 15 |
| CS / DC | 16 / 17 |
| RST / BL | 18 / 38 |
| Menu / Up / Down / OK | 39 / 41 / 40 / 42 |

Buttons are active low: wire each switch between its GPIO and GND.
Internal pull-ups are enabled, with 30 ms debounce and one action per press.
LCD uses SPI3 at 20 MHz; ADS1293 remains on SPI2.
Backlight defaults to active high. Inversion, mirroring and backlight polarity
can be adjusted in `include/lcd.h`; RGB/BGR order is in the panel config in
`lcd.c`. Module-specific gaps/orientation still need hardware verification.

## Views and settings

Overview shows leads I, II and III, each with its own BPM, RR and nominal
input mV. Confirmed electrode wiring: IN1=RA, IN2=LA, IN3=LL, IN4=RL.
All three detectors continue running. Up/Down selects the lead whose BPM/RR
appears in the large header; the selected trace has a colored indicator.
OK outside settings toggles zoom of that lead and the three-trace overview.
Up/Down also switches leads while zoomed. Zoom only changes rendering and
never resets signal history, sampling or the detectors. The "DAO TRINH CHINH" menu item
also cycles I -> II -> III. Selecting a lead does not reset acquisition,
change electrode routing or discard any channel's history. The default routing is CH1=IN2-IN1, CH2=IN3-IN1,
CH3=IN3-IN2, with RLD on IN4; match the electrodes to this configuration.

MENU opens/closes settings. Up/Down moves through the scrolling list; OK
cycles the selected value. Settings apply to the current session and reset
on reboot.

| Setting | Choices | Default |
| --- | --- | --- |
| ADC rate, per channel | 200 / 400 / 800 SPS | 200 |
| Backlight | 25 / 50 / 75 / 100% | 100% |
| Plot speed | 0.5x / 1x / 2x | 2x |
| Vertical scale | Auto / +/-0.5 / +/-1 / +/-2 / +/-5 mV | Auto |
| Primary lead | I / II / III | I |
| Digital display filter | On / Off | On |
| Wi-Fi AP | On / Off | Off |

The acquisition task owns all ADC configuration writes. A rate change stops
conversion, applies and reads back matching filter registers for all channels,
and restarts acquisition. If setup fails, it tries to restore the previous
rate and reports failure in the menu. Partial Wi-Fi batches and detector
history are discarded; display history resets on the new stream epoch.
The WebSocket's `fs` field follows the actual ADC rate; its existing stream
still carries CH1 normalized ADC samples.

QRS and LCD processing run at 200 Hz. At 400/800 SPS a sixth-order Butterworth
40 Hz low-pass precedes decimation to 200 Hz. Each channel has independent
filter/QRS state, and BPM/RR must relearn after a rate change or missed sample.
The LCD display filter runs at 200 Hz independently for I, II and III:
second-order high-pass at 0.5 Hz, 50 Hz notch (Q=25), and second-order low-pass
at 40 Hz. Coefficients follow the [RBJ biquad equations](https://www.w3.org/TR/audio-eq-cookbook/).
When enabled, both numeric mV and the plotted trace use the filtered signal;
"ECG / LOC SO" identifies this mode. This removes DC and changes waveform
amplitude/phase. It is a display filter, not a diagnostic-bandwidth setting.
When disabled, numeric mV uses the latest original ADC sample and graph samples
use the existing 200 Hz path with a running baseline removed. At 400/800 SPS,
anti-alias filtering is still active before decimation even with display filtering
off. QRS processing and the raw WebSocket stream are unaffected by this toggle.
Filter state resets after missing display samples, stream changes or clearing
the plot, with constant-input initialization to suppress a startup DC spike. Fixed scales show
amplitude around that baseline and clip at the graph boundary. Nominal mV
conversion assumes internal 2.4 V reference and 3.5 INA gain; no board-level
calibration is applied. All supported rates retain ADCMAX=0x800000.

The graph retains the largest absolute excursion per 8/4/2 samples for
0.5x/1x/2x speed, covering 11.04/5.52/2.76 seconds across 276 columns.
White markers indicate detected QRS positions. No samples for one second
hides the trace and BPM. The LCD update target is 50 FPS; SPI transfer and
render time determine the actual frame rate.

Backlight uses 5 kHz LEDC PWM on GPIO38. Wi-Fi toggling retains HTTP resources;
reconnect the browser when the AP is enabled again. Neither display controls
nor Wi-Fi toggles stop ADC acquisition.

The display task has lower priority than acquisition. Its 128-entry queue
uses nonblocking sends; dropped display samples reset visual continuity.
A 320x16 DMA strip uses 10,240 bytes. A second strip and the previous UI state
allow unchanged strips to be skipped without a full framebuffer. DMA storage
is reused only after transfer completion; transfer failure stops the display.

## Validation

`idf.py build` compiles the complete firmware. Host preview/test:

```sh
cc -std=c11 -Wall -Wextra -Werror -Icomponents/lcd \
  components/lcd/lcd_ui.c tests/lcd_ui_preview.c -lm -o /tmp/lcd_ui_preview
/tmp/lcd_ui_preview /tmp
```

This checks strip buffer guards and compares strip output with a full
frame for overview, settings, error, channel selection and missing-data states.
Preview images under `output/tft-*.png` use synthetic data. They are renders
of the firmware drawing code, not photographs or hardware validation.
Panel colors/orientation, buttons, Wi-Fi cycling, and acquisition timing
under display load still require testing on the board.

Additional host checks:

```sh
python3 tests/test_ads1293_driver.py
cc -std=c11 -Wall -Wextra -Werror -Icomponents/qrs/include \
  tests/test_qrs_resample.c components/qrs/qrs.c components/qrs/qrs_resample.c \
  -lm -o /tmp/test_qrs_resample
/tmp/test_qrs_resample
```

The register-level SPI stub checks all rates, rejected configurations,
readback failure and three-channel decoding. Synthetic resampler tests cover
sample counts, DC initialization, alias rejection and per-channel BPM/RR.
These do not substitute for physical rate, PWM and waveform measurements.

Display-filter host check:

```sh
cc -std=c11 -Wall -Wextra -Werror -Icomponents/lcd \
  tests/test_ecg_filter.c components/lcd/ecg_filter.c -lm -o /tmp/test_ecg_filter
/tmp/test_ecg_filter
```

Checks 10 Hz passband, 0.1 Hz drift rejection, 50 Hz notch, 80 Hz attenuation,
independent channel state and reset/non-finite input handling.

Current polarity trial: display leads I and II are inverted (INV label), including
numeric mV and QRS marker positions. Lead III, ADC routing, QRS processing,
Serial and WebSocket data retain their acquired polarity. Set `inverted_mask=0`
in the LCD initial state to restore standard display polarity. Default plot speed
is 2x (2.76-second window) to spread the waveform horizontally.

## Freeze waveform

MENU -> DUNG HINH -> OK holds all three traces, markers and numeric values
and returns to the plot. HOLD in the header identifies historical data.
Acquisition/QRS/WebSocket keep running; the LCD queue is drained while held.
Up/Down selects a lead, OK zooms, and vertical scale can still be changed.
Rate, speed and display-filter changes are blocked while held so snapshot
units/time metadata remain accurate. Repeat MENU -> DUNG HINH -> OK to resume;
the LCD clears old history and starts a new live trace. No image file is saved,
and the held data is lost on restart.
