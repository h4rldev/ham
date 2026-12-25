# ham_output_stats Struct Reference

Polled snapshot of an output's state and counters.

`#include <types.h>`

## Data Fields

- u32 sample_rate

- u32 channels

- u32 queued_frames

- u64 frames_played

- u64 underruns

## Detailed Description

Polled snapshot of an output's state and counters.

## Field Documentation

### channels

`u32 ham_output_stats::channels`

Output channel count.

### frames_played

`u64 ham_output_stats::frames_played`

Real PCM frames pulled from the ring.

### queued_frames

`u32 ham_output_stats::queued_frames`

Frames waiting in the ring buffer.

### sample_rate

`u32 ham_output_stats::sample_rate`

Output sample rate in Hz.

### underruns

`u64 ham_output_stats::underruns`

Pulls that had to fill silence.

The documentation for this struct was generated from the following file:

include/ham/types.h
