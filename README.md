# ESP32-S3 + ADS1293 + SoftAP/WebSocket (ESP-IDF v5.5.x)

This project combines the uploaded minimal ADS1293 SPI initializer with the earlier
ECG WiFi library. Important: the uploaded ADS1293 code **only initialized SPI**;
register read/write, single-lead setup, interrupt and acquisitions were added here.

## Project layout
- components/ads1293: ADS1293 SPI driver + channel 1 acquisition helpers
- components/ecg_wifi: WiFi SoftAP / HTTP / WebSocket, no synthetic ECG
- main/main.c: chip init, DRDY ISR, FreeRTOS acquisition task
- main/web: small working **replacement** display (the original HTML/CSS/JS were not provided)

## Wiring (as in uploaded project)
ESP32-S3 GPIO11 -> ADS1293 SDI (MOSI)
GPIO13 <- ADS1293 SDO (MISO)
GPIO12 -> ADS1293 SCLK
GPIO10 -> ADS1293 CSB
GPIO9 <- ADS1293 DRDYB
GND shared. Power ADS1293 breakout per its board's voltage regulator/level shifter specs.

## ECG channel / sample frequency
The starter configuration routes CH1 = IN2 - IN1, drives DRDYB from CH1 ECG,
and uses low-frequency internal modulator with R1=2, R2=4, R3=64:
102400 / (2*4*64) = 200 samples/s, *assuming internal oscillator is working
at its nominal frequency*. The DRDY falling edge triggers reading 3 bytes at 0x37.
The 24-bit signed raw code is normalized by 2^23 for plotting; it is NOT mV.
No BPM/RR/RPM is computed. Original ECG demo metadata has been replaced with null.
WebSocket retains `type`, `simulated`, `fs`, `bpm`, `rr_ms`, `rpm`, and `samples` keys.

The registration of common-mode detection and RLD is a **starting example**;
confirm input electrode wiring and analog-front-end behavior against the TI datasheet
and the CJMCU module schematic. If IN4/RLD is not connected, review configuration.

## Build
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
Join ESP32S3_ECG, password 12345678, open http://192.168.4.1 .

## Important limitations
- Development starter, NOT verified on hardware or compiled in a local ESP-IDF toolchain.
- The original website asset files were not available; supplied a simple replacement.
- A 10-sample batch is dropped if the HTTP task is busy; no unbounded buffering.
- Wi-Fi and USB-powered laptop must not be connected to electrodes on a person
  without suitable medically appropriate isolation and electrical safety design.
- Do NOT use this as a medical monitor or for clinical diagnosis.
- Before recording people, validate electrode placement, grounding, analog levels,
  sample rates, error detection, and isolation.
