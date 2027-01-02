# ham_player_status Struct Reference

Polled player snapshot.

`#include <types.h>`

## Data Fields

- ham_player_state_t state

- u64 position_frames

- f64 position_seconds

- u64 duration_frames

- b32 has_duration

- u32 sample_rate

- u32 channels

- f32 volume

- u64 underruns

- u64 output_latency_frames

- u64 output_measured_latency_frames

- i32 output_latency_offset_frames

- ham_error_t error

## Detailed Description

Polled player snapshot.

`position_frames` and `duration_frames` are in the stream's native sample-rate frames. `position_seconds` is derived from the native sample rate. Underruns come from the output backend and include silence pulled while the output ring was empty. `output_latency_frames` is the effective playback latency of the output in output-format frames, including `output_latency_offset_frames`, and clamped to zero. `output_measured_latency_frames` is the measured PipeWire latency in output-format frames before the manual offset.

## Field Documentation

### channels

`u32 ham_player_status::channels`

Stream native channel count.

### duration_frames

`u64 ham_player_status::duration_frames`

Native duration in frames when known.

### error

`ham_error_t ham_player_status::error`

Last decode or transport error, or null.

### has_duration

`b32 ham_player_status::has_duration`

True when `duration_frames` is valid.

### output_latency_frames

`u64 ham_player_status::output_latency_frames`

Effective output latency in output frames.

### output_latency_offset_frames

`i32 ham_player_status::output_latency_offset_frames`

Manual output latency offset in output frames.

### output_measured_latency_frames

`u64 ham_player_status::output_measured_latency_frames`

Measured output latency in output frames, before the manual offset.

### position_frames

`u64 ham_player_status::position_frames`

Current native position in frames.

### position_seconds

`f64 ham_player_status::position_seconds`

Current position in seconds.

### sample_rate

`u32 ham_player_status::sample_rate`

Stream native sample rate in Hz.

### state

`ham_player_state_t ham_player_status::state`

Current transport state.

### underruns

`u64 ham_player_status::underruns`

Output underrun count.

### volume

`f32 ham_player_status::volume`

Current linear volume in \[0, 1\].

The documentation for this struct was generated from the following file:

include/ham/types.h
