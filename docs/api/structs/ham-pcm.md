# ham_pcm Struct Reference

Interleaved 32-bit float PCM.

`#include <types.h>`

## Data Fields

- f32 \* samples

- u32 frames

- u32 channels

- u32 sample_rate

## Detailed Description

Interleaved 32-bit float PCM.

`frames` is the per-channel frame count, and `samples` has `frames * channels` values with the channels interleaved.

## Field Documentation

### channels

`u32 ham_pcm::channels`

Channel count, nonzero.

### frames

`u32 ham_pcm::frames`

Per-channel frame count.

### sample_rate

`u32 ham_pcm::sample_rate`

Sample rate in Hz, nonzero.

### samples

`f32* ham_pcm::samples`

Interleaved samples, or null when empty.

The documentation for this struct was generated from the following file:

include/ham/types.h
