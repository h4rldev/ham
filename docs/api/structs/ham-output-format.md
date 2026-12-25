# ham_output_format Struct Reference

Requested output format for ham_output_open.

`#include <types.h>`

## Data Fields

- u32 sample_rate

- u32 channels

## Detailed Description

Requested output format for ham_output_open.

Sample rate and channel count are validated against the caps in this header before a device stream is opened. The device side always negotiates interleaved F32LE; caller PCM is converted to this format.

## Field Documentation

### channels

`u32 ham_output_format::channels`

Requested output channel count, nonzero.

### sample_rate

`u32 ham_output_format::sample_rate`

Requested output sample rate in Hz, nonzero.

The documentation for this struct was generated from the following file:

include/ham/types.h
