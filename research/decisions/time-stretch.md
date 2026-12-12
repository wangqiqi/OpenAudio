# Decision: WSOLA for time-stretch and pitch-shift

## Context

The roadmap listed "Time-stretch and pitch-shift (WSOLA or phase vocoder —
design spike first)". Both algorithms are public domain knowledge and fit the
in-tree policy; the question was which one to own. The library already has
the pieces a phase vocoder needs (`stft_complex` / `istft`), so the phase
vocoder looked cheaper to build — worth measuring rather than assuming.

## Method

`research/spikes/time_stretch.py` implements both in numpy (phase vocoder
with and without identity phase locking) and compares them on the CC0
fixtures: 4 s of 16 kHz speech and 4 s of 44.1 kHz piano, at rates 0.75 and
1.5. Window 32 ms (WSOLA) / 46 ms with a quarter-window hop (phase vocoder).

Metrics: exactness at rate 1 (a self-check of each prototype), best global
correlation after stretch(r) -> stretch(1/r), long-term log-spectral distance
(timbre), mean spectral flatness (phase smearing reads as noise), median F0
(pitch must not move) and output length.

Three prototype bugs had to be fixed before the numbers meant anything —
each would have silently favored one side: a tie in the WSOLA search fell on
the window edge instead of the natural continuation, the phase vocoder's
output was one analysis pass long instead of one synthesis pass long, and
the correlation lag grid skipped lag 0.

## Results

Speech (16 kHz, source F0 106.3 Hz, flatness 0.302):

| rate | method | round-trip corr | spectral dist. | flatness | F0 |
|------|--------|-----------------|----------------|----------|----|
| 0.75 | **WSOLA** | 0.236 | **2.7 dB** | **0.302** | 106.7 Hz |
| 0.75 | phase vocoder | 0.209 | 5.6 dB | 0.328 | 106.7 Hz |
| 0.75 | + phase locking | 0.217 | 4.9 dB | 0.302 | 106.0 Hz |
| 1.5 | **WSOLA** | 0.364 | **1.6 dB** | **0.303** | 107.4 Hz |
| 1.5 | phase vocoder | -0.196 | 4.0 dB | 0.321 | 106.7 Hz |
| 1.5 | + phase locking | 0.238 | 2.8 dB | 0.304 | 106.0 Hz |

Piano (44.1 kHz, flatness 0.175):

| rate | method | round-trip corr | spectral dist. | flatness |
|------|--------|-----------------|----------------|----------|
| 0.75 | **WSOLA** | **1.000** | **1.8 dB** | **0.175** |
| 0.75 | phase vocoder | 0.245 | 4.3 dB | 0.167 |
| 0.75 | + phase locking | 0.241 | 4.5 dB | 0.161 |
| 1.5 | **WSOLA** | **0.685** | **1.3 dB** | 0.252 |
| 1.5 | phase vocoder | -0.219 | 7.7 dB | 0.245 |
| 1.5 | + phase locking | -0.263 | 3.2 dB | 0.257 |

All three reproduce their input exactly at rate 1 (correlation 1.000, > 216 dB)
and keep F0 within 1 %. Read the round-trip SNR with care: it is limited by
integer-hop rate quantization, so correlation and spectral distance are the
informative columns. The piano round trip at 0.75 shows the effect: WSOLA
correlates at 1.000 yet scores only 2.3 dB, because 512/683 hops is not
exactly 1/0.75.

## Decision

**WSOLA** (`oa::dsp::time_stretch`), for three reasons:

1. Timbre: the phase vocoder without phase locking raises the flatness of
   speech by ~7 % (the classic "phasiness"); WSOLA and locked phase vocoder
   leave it alone. Spectral distance is 1.5-3x lower with WSOLA everywhere.
2. Polyphony: on the piano the phase vocoder falls apart (round-trip
   correlation 0.24 / negative) while WSOLA stays usable.
3. Cost and surface: ~200 lines of time-domain code, no FFT, trivially
   multichannel (one shared set of segment positions). The phase vocoder
   only becomes competitive with phase locking, which triples its cost.

Pitch shift is built on it: `time_stretch(1/ratio)` followed by an
anti-aliased `resample` to a sample rate relabeled by the ratio. Measured on
a synthetic 20-partial 150 Hz tone: -1 to +19 semitones land within ±1.4 cents
(the error comes from rounding the intermediate sample rate to an integer);
formants move with the pitch.

## Costs / limitations

> Note: the last bullet and the "Revisit if" paragraph below describe the state
> at decision time. SPRINT-01 since added transient protection and extended the
> clean range to 0.25x~3x — see the addendum at the end of this file.

- Search cost is O(tolerance x overlap) per synthesis frame; frames are
  sequential, candidates are scored in parallel (`oa::parallel_for`,
  bit-identical to serial). ~6 ms per second of 16 kHz mono at rate 1.5
  (Release build, this machine).
- Segments are placed where the waveform matches best, so the local offset
  from the nominal position wanders by up to `tolerance` (measured median
  ~160 samples, p95 at the 256-sample bound on speech). Polyphonic or
  reverberant material can pick the wrong period and stutter; rates 0.5-2
  are the safe range, [1/8, 8] is accepted.
- Audio in the first and last window fades through the zero padding.
- Transients are neither detected nor protected.

Revisit if: strong polyphonic material needs better handling (add transient
protection or a phase-locked vocoder as a second engine behind the same
signature), or stretch factors beyond 2x must sound clean.

## Addendum (SPRINT-01): transient protection lands

Both "revisit if" triggers above fired, and both are now answered inside WSOLA
— no second engine was needed:

- **Slow-down (< 1x):** the energy-onset transient lock that covered 0.5-1x now
  covers the whole slow-down side, and the analysis position is clamped
  monotonic (`p = max(best, p + 1)`) so the similarity search can never rewind
  into an attack it has already played. That removed the 0.25x transient
  *repetition* — the search used to re-cover the same transient region at a new
  phase, duplicating the peak.
- **Speed-up (> 1x):** analysis windows tile with little or no overlap, so an
  attack landing near a window edge was attenuated by the Hann taper — or lost
  outright where the taper reaches zero. A transient-aware window switch now
  slides the chosen window by whole hops (within the search range) until the
  next attack sits mid-window, where the weight is maximal. That keeps 2x/3x
  attacks sharp instead of diluted.

Verified on click trains (all six attacks sharp and evenly spaced at 0.25x and
2x), a 220+330 Hz dual-partial pair (both partials survive 0.25x/3x), and a
real-music integration test — the goldberg aria at 44.1 kHz stereo, level and
spectral centroid preserved at 0.25x/3x. `pitch_shift` is spot-checked at ±2
octaves (which drive the stretch at rate 0.25 and 4.0). The practical clean
range is now 0.25x~3x; the accepted range stays [1/8, 8].

The phase-locked vocoder remains the optional second engine behind the same
signature, but nothing in the current range needs it. Determinism is unchanged:
the search still scores candidates independently and the argmax is serial, so
parallel output is bit-identical to serial (re-verified across 1/2/4/8 threads).
