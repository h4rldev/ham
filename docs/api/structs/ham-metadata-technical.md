# ham_metadata_technical Struct Reference

Technical fields recorded when a source was probed.

`#include <types.h>`

## Data Fields

- const cstr \* codec

- const cstr \* container

- u32 sample_rate

- u32 channels

- u32 bits_per_sample

- u32 bit_rate

- u64 duration_frames

- b32 has_duration

- b32 seekable

## Detailed Description

Technical fields recorded when a source was probed.

## Field Documentation

### bit_rate

`u32 ham_metadata_technical::bit_rate`

Bits per second, or zero when unknown.

### bits_per_sample

`u32 ham_metadata_technical::bits_per_sample`

Bit depth, or zero when unknown.

### channels

`u32 ham_metadata_technical::channels`

Native channel count.

### codec

`const cstr* ham_metadata_technical::codec`

Codec name, or null when unknown.

### container

`const cstr* ham_metadata_technical::container`

Container or format name, or null when unknown.

### duration_frames

`u64 ham_metadata_technical::duration_frames`

Duration in native frames when known.

### has_duration

`b32 ham_metadata_technical::has_duration`

True when `duration_frames` is known.

### sample_rate

`u32 ham_metadata_technical::sample_rate`

Native sample rate in Hz.

### seekable

`b32 ham_metadata_technical::seekable`

True when the source supports seeking.

The documentation for this struct was generated from the following file:

include/ham/types.h
