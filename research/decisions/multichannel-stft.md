# Decision: per-channel STFT as a vector of spectra

## Context

`oa::dsp::stft` / `stft_complex` mix every input down to mono before framing
(`mix_to_mono`), and `Spectrogram::source_format.num_channels` is set to 1.
That is right for ASR-style features, but it loses spatial information needed
by stereo/multichannel processing (channel-wise filtering, beamforming,
spatial effects, separation front-ends). The roadmap carried this as a spike:
"stay mono-mixdown vs per-channel spectra API".

Constraints: `Spectrogram` is the shared currency of `features`, `analysis`,
`highgui`, `capi` and the golden baselines; whatever is chosen must leave the
mono path bit-identical (principle 2, golden tests before refactors).

## Options considered

| Option | Verdict |
|--------|---------|
| Keep mono-mixdown only | Zero work; blocks every multichannel use case — rejected |
| Add a channel axis to `Spectrogram` (`[n_channels][n_frames][n_bins]`) | One type, but every existing consumer (`melFromSpectrogram`, descriptors, renderers, `oa_spectrogram`, golden generator) has to decide what a channel means, and the mono path changes layout — rejected |
| New `MultiSpectrogram` type with the channel axis | Same consumer problem for any API that takes it, plus a second type to document — rejected |
| **`std::vector<Spectrogram>` per channel + `stft_channels` / `stft_complex_channels` / `istft_channels`** | **Chosen** |

## Decision

- `stft_channels()` / `stft_complex_channels()` return one spectrogram per
  input channel, index = channel. Each entry is exactly what `stft()` /
  `stft_complex()` produce for that channel alone (same framing, same
  `source_format` with `num_channels == 1`), so every existing consumer
  (`melFromSpectrogram`, spectral descriptors, `istft`, renderers) accepts
  them unchanged. A mono input yields a single entry equal to `stft()`.
- `istft_channels()` inverts a vector of `ComplexSpectrogram` into an
  interleaved buffer with one channel per input; all channels must share one
  framing, and channels overlap-add independently, so they run in parallel
  (bit-identical to serial).
- The batch transforms now share one kernel, "padded mono signal → spectrum";
  `stft()` feeds it the mixdown, the per-channel variants one extracted
  channel per call. `test_golden` pins the mono output, so the refactor is
  verified not to move it.
- The mixdown functions are unchanged: `stft()` / `stft_complex()` keep
  returning a single mono spectrogram.

Costs: a channel loop rather than a fused kernel (one extra copy of each
channel); `ComplexSpectrogram` is still copied once more when inverted.
Channels are transformed serially over `parallel_for`-ed frames, which keeps
parallelism flat (nested `parallel_for` is best avoided).

Revisit if: many-channel inputs (microphone arrays) make the per-channel
framing setup or the copies measurable; then fuse the framing step while
keeping the vector-of-spectra interface.

## Samples / tests

`samples/dsp/stream_roundtrip.cpp` (stereo per-channel round trip vs the
downmix); `tests/unit/test_dsp.cpp` (each entry bit-identical to the
single-channel transform, stereo round trip, 4-thread == serial).
