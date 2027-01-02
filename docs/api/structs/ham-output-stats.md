# ham_output_stats Struct Reference

Polled snapshot of an output's state, counters, and latency.

`#include <types.h>`

## Data Fields

- u32 sample_rate

- u32 channels

- u32 queued_frames

- u64 frames_played

- u64 underruns

- u64 latency_frames

- u64 measured_latency_frames

- i32 latency_offset_frames

## Detailed Description

Polled snapshot of an output's state, counters, and latency.

`latency_frames` is the current effective playback latency in output frames: `measured_latency_frames` plus `latency_offset_frames`, clamped to zero. The measured PipeWire estimate is zero while the output is not started or no stream time is available.

## Field Documentation

### channels

`u32 ham_output_stats::channels`

Output channel count.

### frames_played

`u64 ham_output_stats::frames_played`

Real PCM frames pulled from the ring.

### latency_frames

`u64 ham_output_stats::latency_frames`

Effective playback latency in output frames.

### latency_offset_frames

`i32 ham_output_stats::latency_offset_frames`

Manual latency offset in output frames.

### measured_latency_frames

`u64 ham_output_stats::measured_latency_frames`

Measured PipeWire latency in output frames, before the manual offset.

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
