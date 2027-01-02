# ham_processing Struct Reference

Resolved linear processing state.

`#include <types.h>`

## Data Fields

- f32 pregain_gain

- f32 replaygain_gain

- b32 prevent_clipping

## Detailed Description

Resolved linear processing state.

Produced by ham_processing_resolve and applied in pregain then ReplayGain order before player output volume. `replaygain_gain` includes any clipping-prevention cap.

## Field Documentation

### pregain_gain

`f32 ham_processing::pregain_gain`

Linear pregain gain.

### prevent_clipping

`b32 ham_processing::prevent_clipping`

True to hard-clamp applied samples to \[-1, 1\].

### replaygain_gain

`f32 ham_processing::replaygain_gain`

Linear ReplayGain gain after any peak cap.

The documentation for this struct was generated from the following file:

include/ham/types.h
