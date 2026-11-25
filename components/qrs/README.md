# Streaming QRS detector

Fixed-rate **200 Hz Pan–Tompkins variant**, using normalized ADC codes.
Reference: Pan and Tompkins, *A Real-Time QRS Detection Algorithm* (1985),
https://www.robots.ox.ac.uk/~gari/teaching/cdt/A3/readings/ECG/Pan%2BTompkins.pdf

The implementation uses the 200 Hz bandpass stages, five-point derivative,
squaring, a 30-sample integration window, adaptive energy threshold, a
200 ms refractory interval, a slope check within 360 ms, and a weaker
candidate searchback after 1.66 times mean RR. It is a simplified variant:
it uses one energy threshold track and one retained searchback candidate,
not the original algorithm's full dual-domain thresholds and RR selection.

Allow two seconds for initial threshold learning. The first accepted beat
establishes a reference; the second supplies RR. BPM averages up to eight
intervals. `last_r` locates the strongest recent bandpass excursion and
subtracts an approximate 21-sample filter delay; it is not an exact raw
R-peak annotation. Events are delivered after the integration delay.

Reset on missing samples, read errors, or non-finite input. BPM expires
after three seconds without a detected beat. Main currently runs this on
CH1 only. Serial logs report QRS events; WebSocket packets carry BPM and
RR, or null while unavailable. Browser metrics clear on stream loss.

Validation covers synthetic 40/60/120 BPM pulses, inverted polarity,
small baseline/noise perturbations, constant input, stale BPM and reset.
It does not establish performance on real ECG, motion artifacts, electrode
disconnects, arrhythmias, or a labeled database. Searchback and T-wave
rejection still require broader validation. No diagnostic claims.

Host check from the repository root:

```sh
cc -std=c11 -Wall -Wextra -Werror -Icomponents/qrs/include \
  components/qrs/qrs.c tests/test_qrs.c -lm -o /tmp/test_ecg_qrs
/tmp/test_ecg_qrs
```
