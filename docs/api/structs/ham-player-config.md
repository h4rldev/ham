# ham_player_config Struct Reference

Configuration for ham_player_create.

`#include <types.h>`

## Data Fields

- ham_output_format_t format

- ham_output_t \* output

- u32 tap_frames

- ham_processing_config_t processing

- u32 crossfade_frames

- const cstr \* app_name

- const cstr \* stream_name

- const cstr \* target

## Detailed Description

Configuration for ham_player_create.

The output format must be nonzero and within the caps in this header. When `output` is null the player opens and owns a PipeWire output with this format; when non-null the player borrows the caller's open output and pushes to it, leaving device start and stop to the caller. A nonzero `tap_frames` opens a PCM tap ring on the output in that output format, sized for `tap_frames` frames; zero disables the tap. `processing` is validated at create and resolved against each opened source's metadata; zero disables processing. A nonzero `crossfade_frames` enables opt-in equal-power cross-fade over that many output frames between consecutive tracks queued with ham_player_set_next, bounded by HAM_MAX_CROSSFADE_FRAMES. Cross-fade requires matching native sample rate and channel count between the two tracks; mismatched formats hand off gaplessly without overlap. Zero disables cross-fade and preserves the bit-identical gapless path. Non-null `app_name`, `stream_name`, and `target` values are copied into the player's output before it starts; null fields leave the output defaults (or a borrowed output's settings) alone.

## Field Documentation

### app_name

`const cstr* ham_player_config::app_name`

PipeWire application name, or null.

### crossfade_frames

`u32 ham_player_config::crossfade_frames`

Cross-fade overlap in output frames, or zero.

### format

`ham_output_format_t ham_player_config::format`

Requested sample rate and channels.

### output

`ham_output_t* ham_player_config::output`

Optional borrowed output, or null.

### processing

`ham_processing_config_t ham_player_config::processing`

Optional processing; zero disables.

### stream_name

`const cstr* ham_player_config::stream_name`

PipeWire stream and node name, or null.

### tap_frames

`u32 ham_player_config::tap_frames`

Optional tap ring capacity in output frames, or zero.

### target

`const cstr* ham_player_config::target`

Target sink node name or serial, or null.

The documentation for this struct was generated from the following file:

include/ham/types.h
