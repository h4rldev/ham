# ham_stream_info Struct Reference

Stream parameters reported by ham_decoder_info.

`#include <types.h>`

## Data Fields

- cstr codec \[HAM_CODEC_NAME_MAX\]

- u32 sample_rate

- u32 channels

- cstr channel_layout \[HAM_CHANNEL_LAYOUT_MAX\]

- u64 duration_frames

- b32 has_duration

- b32 seekable

## Detailed Description

Stream parameters reported by ham_decoder_info.

## Field Documentation

### channel_layout

`cstr ham_stream_info::channel_layout[HAM_CHANNEL_LAYOUT_MAX]`

Layout name, null-terminated.

### channels

`u32 ham_stream_info::channels`

Native channel count.

### codec

`cstr ham_stream_info::codec[HAM_CODEC_NAME_MAX]`

Codec name, null-terminated.

### duration_frames

`u64 ham_stream_info::duration_frames`

Duration in native frames when known.

### has_duration

`b32 ham_stream_info::has_duration`

True when `duration_frames` is known.

### sample_rate

`u32 ham_stream_info::sample_rate`

Native sample rate in Hz.

### seekable

`b32 ham_stream_info::seekable`

True when the source supports seeking.

The documentation for this struct was generated from the following file:

include/ham/types.h
