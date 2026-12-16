# Houston tuner

[Contributing](CONTRIBUTING.md) · [Software licence and exceptions](COPYING/COMMUNITY.md)

The service detects monophonic pitch from JACK and exposes the existing Houston
HTTP API. This revision is based on `9195e6c` ("Tone range now 20 to 20k").

## Detection and display

- The 25–5000 Hz search covers all 88 piano keys, A0–C8, at A4 = 440 Hz.
  Audio stays at the JACK sample rate; the previous 1 kHz moving-average filter
  and decimation have been removed.
- YIN still selects the pitch. Three FFTs compute its fixed-width squared
  difference via correlation and sliding energy sums, avoiding the quadratic
  nested loop. This is not a spectral-peak detector. The normalisation follows
  [de Cheveigné and Kawahara (2002)](https://www.ee.columbia.edu/~dpwe/papers/deChevK02-yin.pdf).
- Fractional-lag comparisons prevent integer sampling from preferring an octave
  on high notes. Short lags use windowed-sinc refinement; several period
  repetitions improve frequency precision. A much better match at twice or
  three times the candidate period can resolve a dominant upper harmonic.
- Analysis uses approximately 120 ms of audio, every 20 ms. Acquisition waits
  for the attack to fill the window, then requires two agreeing estimates;
  note changes over 50 cents require three. Unrelated pitches are never averaged.
- Five-frame median filtering followed by an 80 ms exponential smoother in
  log-frequency stabilises the readout. Frequencies are never snapped to notes.
  `frequency_hz` and `cents` are the display estimate; `raw_frequency_hz` exposes
  the current unsmoothed measurement. The in-tune tolerance remains ±2.5 cents.
- A separate DC-rejected RMS measurement of the latest 40 ms gates detection.
  Opening requires 0.006 RMS (−44.4 dBFS); closing occurs below 0.001 RMS
  (−60.0 dBFS), allowing a plucked note to decay further. Quiet periodic bleed,
  silence and DC cannot open the gate.
  Gate closure clears all pitch history immediately. These levels are relative
  to full-scale digital input, so the instrument's input gain still matters.
- Invalid/unpitched frames actively clear the result. The worker analyses the
  newest complete hop rather than draining a backlog. A 150 ms wall-clock
  watchdog also clears a reading if JACK stops delivering callbacks entirely.
  JACK callbacks perform no pitch analysis, allocations or blocking lock waits.

The gate and smoothing live in the service, so all existing tuner faces benefit
without a Houston UI rebuild. `reference.set` and `reference.reset` still work.

## Build and stage

From the Artemis OS root:

```sh
./plugin.sh tuner
```

This cross-compiles and stages the ARM64 executable at
`src/houston/plugins/tuner/bin/houston_tuner_service`. The top-level
`houston_tuner_service.pre-noise-gate.backup` is retained separately.

## Regression tests

From the Artemis OS root, build a native service and tests:

```sh
cmake -S src/houston/plugins/yin-tuner \
  -B src/houston/plugins/yin-tuner/build/native -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DJUCE_DIR="$PWD/src/juce" -DHTTPLIB_DIR="$PWD/src/cpp-httplib"
cmake --build src/houston/plugins/yin-tuner/build/native --parallel 8
ctest --test-dir src/houston/plugins/yin-tuner/build/native --output-on-failure
python3 src/houston/plugins/yin-tuner/tests/service_smoke.py \
  src/houston/plugins/yin-tuner/build/native/bin/houston_tuner_service
```

The C++ tests exercise the production detector/gate/smoother with every piano
note at 44.1, 48 and 96 kHz: sine waves, harmonic-rich decaying attacks, missing
fundamentals and dominant second harmonics. They check first-reading accuracy,
acquisition time, sustained tuning and movement, real detuning, note changes,
longer inharmonic/beating decays, level hysteresis, noise, DC, invalid samples,
and releases.

The Python test requires JACK and runs the actual service against its own named
dummy server, without connecting sound hardware or changing the existing JACK
graph. It verifies all 88 notes through HTTP and tests quiet input, disconnection,
a stopped sample clock, and clean shutdown. These generated fixtures do not
replace validation with the user's piano and target ARM hardware.

Validated on the development host: 4,262 C++ checks passed. The 88-key sweep's
worst sustained error was 1.84 cents, largest sustained movement 0.35 cents, and
latest acquisition 160 ms. The live JACK/HTTP sweep passed all 88 keys with a
worst error of 0.43 cents; quiet input, disconnect and stopped-callback expiry
also passed. ARM timing and the physical piano still require device testing.

The tuner toolchain retains the existing fix that avoids mixing the cross
compiler's glibc headers with a different version of the sysroot's `bits/`
headers. When reusing a build cache created before that fix, clear its stale
`CMAKE_C_FLAGS` and `CMAKE_CXX_FLAGS` entries once before running `plugin.sh`.

## Licence and acknowledgements

[Licence, credits and third-party terms](COPYING/README.md)

The 1.1.2 image uses JUCE 7.0.12 from the parent OS lock. Run
`build/scripts/build_juce_services.sh arm64 OUTPUT_DIR` in the OS checkout
to rebuild this tuner together with the other services. Compare the tuner
digest in the generated manifest with `/etc/artemis/juce-services.env`.
