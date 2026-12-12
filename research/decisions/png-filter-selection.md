# Decision: PNG scanline filters are chosen per image, not per row

## Context

The in-tree PNG writer sent stored deflate blocks, so a rendered spectrogram
cost 692 KB for 640x360 (`play_mel`). Giving it a real deflate encoder
(`modules/highgui/src/deflate.cpp`) raises the question of scanline filters,
which decide what the encoder gets to work with.

The classic answer is libpng's per-row rule: filter each row five ways and
keep the one whose bytes have the smallest sum of absolute differences
(MSA). Measured on the mel image (`oa_mel.ppm`, zlib -6 as the reference
coder):

| filter for every row | Sub | Up | Average | Paeth | **None** |
|----------------------|-----|----|---------|-------|----------|
| size                 | 76 525 | 73 401 | 160 068 | 69 763 | **61 459** |

and MSA per row: 69 639. Every residual filter loses to no filter at all.

## Why the per-row rule misjudges colormap images

MSA rewards small bytes. What the compressor pays less for is repetition: on
a colormap image the rows repeat the row above in long stretches, and
unfiltered that is one long match per stretch, while the residual of the
same stretch is a scatter of ±1 bytes.

A per-row fix looks obvious — let the encoder price each candidate row with
its own LZ77 parse and keep the cheapest. It was implemented and measured:
None on 70 rows, Up on 276, Paeth on 9, output 65 248 bytes, i.e. worse than
no filter everywhere (61 459). The reason is that the choice is not the
row's own. A coordinate descent with zlib as the judge (flip one row at a
time, keep what shrinks the file) makes it visible:

- starting from MSA: 3 flips, 69 429 — a local optimum;
- starting from all-Up: 212 flips (four sweeps) end at 61 634, still above
  all-None;
- no single flip improves on all-None.

One row under another filter cannot match its neighbours, so every single
step away from a consistent choice looks bad even where the whole image
would be better off. Filter selection is an image-level decision.

## Decision

Encode the whole image under two strategies and keep the smaller stream:

1. every row unfiltered (repetition: colormap images, anything with rows
   that repeat);
2. each row under its MSA filter (small residuals: photos, gradients).

Measured with zlib -6 on synthetic images and on the two samples the
renderers produce:

| image | None | Sub | Up | Avg | Paeth | MSA | min(None, MSA) vs best |
|-------|------|-----|----|-----|-------|-----|------------------------|
| smooth gradient | 337 949 | 4 748 | 2 822 | 11 876 | **1 765** | **1 765** | +0.0 % |
| photo-like (blurred noise) | 394 473 | 350 644 | 349 501 | 329 118 | **318 752** | **318 752** | +0.0 % |
| plot / text-like | 6 659 | 7 263 | **5 282** | 9 869 | 5 301 | 5 329 | +0.9 % |
| colormap, piecewise | **13 748** | 18 174 | 20 851 | 43 121 | 22 504 | 21 743 | +0.0 % |
| colormap + noise | **63 233** | 108 969 | 111 199 | 203 482 | 112 271 | 110 407 | +0.0 % |
| white noise | 196 935 | 196 935 | 196 935 | 196 935 | 196 935 | 196 935 | +0.0 % |
| `oa_waveform.ppm` | 4 737 | 4 444 | **3 004** | 6 371 | 3 183 | 3 009 | +0.2 % |
| `oa_mel.ppm` | **61 489** | 76 382 | 73 426 | 159 959 | 69 770 | 69 648 | +0.0 % |

MSA always reaches the best residual filter on its own, and no filter is
best everywhere, so the pair covers the field to within 1 %.

## The encoder

`Deflater` is a streaming zlib encoder in under 600 lines: LZ77 with hash
chains and lazy matching, dynamic Huffman blocks of 32K symbols (package-
merge code lengths), a stored block where that is smaller, and a 32 KiB
match window that slides along the input so memory does not grow with the
image. Tuned like zlib's default level and measured against it on the
filtered streams above and on text, runs and noise: within -2.2 % to +0.1 %
of `zlib -6` on the same bytes. Its output does not depend on how the input
is split into pieces, which the unit test pins directly.

Result: `oa_mel.png` 691 678 → 61 295 bytes (8.9 % of the pixels). 640x360
encodes in ~10 ms, 1920x1080 in ~90 ms on the development machine; libpng
(ImageMagick) decodes every test image back to the source pixels.

## Costs / limitations

- Every image is compressed twice (once per strategy).
- Truecolor only. A colormap image has at most 256 colours, and a palette
  PNG carries one byte per pixel instead of three: ImageMagick writes
  `oa_mel.png` as 43 611 bytes that way (-29 %) and the synthetic colormap
  as 16 479 instead of 22 091 (-25 %). Not implemented; see the roadmap.
- A per-row mix better than both whole-image strategies exists for some
  images (the two above, under a different selection rule), but no rule
  that finds it without trying encodings is known here.

Revisit if: file size matters more than encode time (add the palette
writer), or an image class shows up where both strategies lose by more
than a few percent.
