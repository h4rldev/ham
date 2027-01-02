# ham_processing_config Struct Reference

Opt-in processing configuration for ham_player_create.

`#include <types.h>`

## Data Fields

- f32 pregain_db

- ham_replaygain_mode_t replaygain

- b32 prevent_clipping

## Detailed Description

Opt-in processing configuration for ham_player_create.

A zero-initialized struct disables all processing. Pregain is a finite dB value in \[-120, 24\]. ReplayGain mode selects track or album metadata gain, falling back to the other mode and then 0 dB. When `prevent_clipping` is true, total gain is capped by the selected peak when present and applied samples are hard-clamped to \[-1, 1\].

## Field Documentation

### pregain_db

`f32 ham_processing_config::pregain_db`

Constant pregain in dB, zero for unity.

### prevent_clipping

`b32 ham_processing_config::prevent_clipping`

True to cap by peak and clamp to \[-1, 1\].

### replaygain

`ham_replaygain_mode_t ham_processing_config::replaygain`

ReplayGain mode, or off.

The documentation for this struct was generated from the following file:

include/ham/types.h
