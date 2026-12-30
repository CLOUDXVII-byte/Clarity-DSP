# DSP design

## Internal format

- Interleaved **Float32**, nominal range −1.0 … +1.0 (values above 1.0 are
  possible and are reported as clipping).
- Sample rate is whatever the decoded source declares (44.1 kHz and 48 kHz are
  the primary targets; 8–192 kHz is accepted by the engine).
- Mono or stereo. The ring always stores the source layout.

Integer PCM is normalised on the Kotlin side, before it reaches native code:

| Source encoding | Conversion |
|---|---|
| 8-bit unsigned | `(b − 128) / 128` |
| 16-bit signed | `s / 32768` |
| 24-bit signed (packed) | `s / 8388608` (sign-extended) |
| 32-bit signed | `s / 2147483648` |
| Float32 | unchanged |

## Bit-transparency guarantee

The playback path is a bypass in v0.1. Concretely, in `DSPProcessor::process()`:

```cpp
const float gain = gain_.load();
if (gain != 1.0f) { /* multiply */ }
// metering only
```

At unity gain no arithmetic is applied to the samples, so the Float32 values that
leave the decoder are the values handed to Oboe. `test_dsp_processor.cpp`
verifies this with a `memcmp` against the original buffer, and
`test_audio_engine.cpp` verifies it end to end through the ring and callback
path.

Metering itself does not alter the signal: peaks, clipping counts and underrun
counters are side effects only.

Playback gain is a user control, not processing: it is applied after the
(empty) processing stage, and the analysis tap in Phase 3 will be placed
*before* it, so measurements always describe the unmodified source.

## Measurement definitions (implemented)

| Metric | Definition | Notes |
|---|---|---|
| `blockPeak` | max &#124;x&#124; over the most recent callback block | Linear amplitude; displayed as dBFS |
| `sessionPeak` | max &#124;x&#124; since the engine was prepared | Monotonic, survives seeks |
| `clippedSamples` | number of samples with &#124;x&#124; ≥ 1.0 | Per sample, not per event |
| `underrunEvents` | callbacks that could not be filled from the ring | One increment per callback |
| `underrunFrames` | frames of silence inserted | Excludes normal end-of-stream |
| `queueFullEvents` | `write()` calls that could not store every frame | Back-pressure signal |
| `queuedFrames` | frames currently buffered | Instantaneous |

`dBFS = 20 · log10(peak)`; a zero peak is displayed as `-inf dBFS`, never as a
fabricated floor value.

Position is reported in source frames: `positionBase + framesConsumed`. It is the
decoder-side position, so it does not include output latency.

## Resampling

`LinearResampler` is a stateful linear interpolator:

```text
step = sourceRate / outputRate
out[k] = in[i] + (in[i+1] − in[i]) · frac,   i = floor(p), p = k · step
```

State (`p` fractional part and the previous input frame) is carried across
callbacks, which is verified by a test that compares one-shot and chunked
processing sample by sample.

Quality: linear interpolation has a sinc² magnitude response, so at 0.5·fs it
attenuates roughly 4 dB and it folds some energy above Nyquist back into the
passband. For 44.1 → 48 kHz material that is a small, audible-at-the-margin
change in the top octave. It exists to keep playback working when the device
refuses the source rate, and it is **never** engaged when the rates match. The
UI states whether resampling is active.

Future work: a polyphase/sinc converter behind the same interface, selectable per
session.

## Planned analysis modules (Phase 4–5, not implemented)

Everything in this section is a design specification, not shipped behaviour. No
code in the repository computes these values, and the Analyzer screen says so.

### RMS analyzer

```text
RMS = sqrt( Σ x[n]² / N )
```

- Configurable frame length (default 1024) and hop (default 256).
- Per-channel RMS plus an optional combined value; the combined value is defined
  as the RMS of the averaged channels, not the average of the RMS values.
- Peak and RMS reported per frame; a fully silent frame yields exactly 0.0.
- Analysis is performed on a copy of the playback samples.

### Spectral flux analyzer

```text
SF(t) = Σ_k max(0, |X(t,k)| − |X(t−1,k)|)
```

- Hann window, FFT size 1024, hop 256, 48 kHz reference configuration.
- Previous-frame magnitude spectrum retained per channel.
- Raw flux reported in linear magnitude units; normalised flux divides by
  `Σ_k |X(t−1,k)| + ε` so thresholds are level independent.
- Independent left/right analysis, optional combined (mid) output.
- Multi-resolution analysis is a future extension: the analyzer must accept the
  FFT size as a parameter, not assume 1024.

### Envelope analyzer

- One-pole attack/release follower with configurable time constants:
  `env[n] = a·|x[n]| + (1−a)·env[n−1]`, with separate `a` for attack and release.
- Reports attack duration (time from 10 % to 90 % of the local peak), peak
  amplitude, and decay time (to −20 dB or a configurable threshold).
- A rising envelope alone is *not* a transient: the envelope output feeds the
  detector, it does not define an event.

### Transient detector (Phase 5)

- Combines normalised RMS derivative and normalised spectral flux.
- Threshold derived from a single 0–1 sensitivity control; hysteresis (trigger at
  `T`, release at `0.6·T`) prevents chatter.
- Minimum event separation (default 30 ms).
- Event timestamps at frame resolution, with the peak strength of the frame that
  triggered the event.
- Detected events are described as "transient events", never as instruments.

No machine learning in v0.1. No claim that a detected event maps to a specific
instrument or note.

## Non-goals

AI enhancement, stereo widening, transient boosting, loudness normalisation,
harmonic enhancement, neural separation, system-wide capture, analogue-DAC
emulation. These are explicitly out of scope until the measurement framework is
trustworthy.
