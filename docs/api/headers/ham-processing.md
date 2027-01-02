# include/ham/processing.h File Reference

Opt-in pregain and ReplayGain playback processing.

    #include <htils/basictypes.h>
    #include <ham/error.h>
    #include <ham/types.h>

## Functions

- b32 ham_processing_resolve (ham_processing_t \*out, const ham_processing_config_t \*cfg, const ham_metadata_t \*metadata, ham_error_t \*err)

  Resolve processing configuration into fixed linear stage gains.

- void ham_processing_apply (const ham_processing_t \*proc, f32 \*samples, u32 frames, u32 channels)

  Apply resolved processing gains to interleaved f32 PCM.

## Detailed Description

Opt-in pregain and ReplayGain playback processing.

## Function Documentation

### ham_processing_apply()

`void ham_processing_apply (const ham_processing_t * proc, f32 * samples, u32 frames, u32 channels)`

Apply resolved processing gains to interleaved f32 PCM.

Multiplies each sample by pregain gain first and ReplayGain gain second. When `prevent_clipping` is true, each result is hard-clamped to \[-1, 1\] after both gains; when false, no clamping is performed. A resolved disabled configuration skips writes entirely, leaving `samples` bit-identical. The call does not allocate, block, or call user code.

**Precondition**

- `proc` must be resolved and cannot be null.

- `samples` must be valid for `frames * channels` interleaved floats and non-null when `frames` is nonzero.

- `channels` must be nonzero when `frames` is nonzero.

- Any thread may call this on immutable `proc` with caller-exclusive `samples`.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| proc     | Resolved processing state.             |
| samples  | Interleaved f32 PCM modified in place. |
| frames   | Per-channel frame count.               |
| channels | Interleaved channel count.             |

### ham_processing_resolve()

`b32 ham_processing_resolve (ham_processing_t * out, const ham_processing_config_t * cfg, const ham_metadata_t * metadata, ham_error_t * err)`

Resolve processing configuration into fixed linear stage gains.

Validates `cfg` and resolves ReplayGain tags from `metadata`, which may be null to treat all tags as absent. Pregain is a finite dB value in \[-120, 24\] converted with `10^(dB / 20)`. ReplayGain selects the track or album gain and matching peak from lowercase tags `replaygain_track_gain`, `replaygain_track_peak`, `replaygain_album_gain`, and `replaygain_album_peak`; malformed or missing gains are treated as absent. Track mode falls back from track to album gain and then 0 dB, album mode falls back from album to track gain and then 0 dB. Values may carry a trailing dB suffix. When `prevent_clipping` is true and the selected peak is valid, total gain is capped so `peak * total_gain <= 1`; the cap is folded into `replaygain_gain`. The resolved gains are applied pregain first and ReplayGain second, before the player output volume. Resolution does not allocate and never modifies `metadata`.

**Precondition**

- `out` must be valid and cannot be null.

- `cfg` must be valid and cannot be null.

- `metadata` may be null; when non-null it must be a valid snapshot.

- Any thread may call this on immutable metadata.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| out | Receives resolved linear gains and the clipping flag, zeroed on failure. |
| cfg | Requested pregain, ReplayGain mode, and clipping policy. |
| metadata | Optional source metadata snapshot, or null. |
| err | Optional error string, or null. |

**Returns**

True on success, false on invalid arguments or an invalid pregain or ReplayGain mode with `err` set.

