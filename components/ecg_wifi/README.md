# Three-lead web stream

The acquisition task sends aligned frames of I (IN2-IN1), II (IN3-IN1), and
III (IN3-IN2), with separate BPM/RR values. The bounded nonblocking worker
sends at most 10 frames per packet. Busy workers may drop whole batches.

Packet format: `type: ecg`, `unit: mV`, `fs: 200|400|800`, and `leads`, an
ordered array of objects with `name`, `bpm`, `rr_ms`, and `samples`.
Names are I, II, III; arrays have equal length. Invalid BPM/RR are null.
Voltage uses nominal 2.4 V reference, gain 3.5 and ADCMAX=0x800000.

The browser shows three plots and per-lead BPM/RR/mV. Filter state and history
are independent. Numeric mV follows the selected raw/filtered view. CSV records
all three raw and all three filtered values for each received frame. The history
holds 8000 frames (10 seconds at 800 SPS). Rate changes stop recording and reset
DSP/history; disconnects stop recording and clear live metrics. CSV time counts
received frames; dropped transport batches are not reconstructed.

The default “Theo LCD” view uses `type: lcd` snapshots published at up to
10 Hz by the LCD task. Each snapshot includes the actual 276 plot points per
lead, polarity mask, scale, speed, filter/HOLD state and displayed metrics.
The browser does not filter these points again. Snapshot queues overwrite old
frames without blocking the LCD; network congestion may skip screen updates.
The original raw/filtered browser views and CSV capture remain available;
their controls do not change the LCD snapshot. QRS markers follow the LCD.

Wi-Fi starts OFF: enable it using the LCD
menu, join ESP32S3_ECG and open http://192.168.4.1. Firmware and browser assets
must be updated together; the former single-lead packet schema is not supported.

Validation: `node tests/test_web_three_leads.cjs`, `node --check
components/ecg_wifi/web/app.js`, and `idf.py build`.
