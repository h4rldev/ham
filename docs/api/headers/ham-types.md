# include/ham/types.h File Reference

Shared ham types, limits, and public value structures.

    #include <htils/basictypes.h>

## Data Structures

- struct ham_error

  Last error message from a ham call.

- struct ham_pcm

  Interleaved 32-bit float PCM.

- struct ham_stream_info

  Stream parameters reported by ham_decoder_info.

- struct ham_output_format

  Requested output format for ham_output_open.

- struct ham_output_stats

  Polled snapshot of an output's state and counters.

- struct ham_player_config

  Configuration for ham_player_create.

- struct ham_player_status

  Polled player snapshot.

- struct ham_source

  One input source description.

## Macros

- \#define HAM_MAX_CHANNELS   32u

- \#define HAM_MAX_SAMPLE_RATE   384000u

- \#define HAM_MAX_FRAMES_PER_READ   65536u

- \#define HAM_CODEC_NAME_MAX   32u

- \#define HAM_CHANNEL_LAYOUT_MAX   32u

- \#define HAM_SOURCE_URL_MAX   8192u

- \#define HAM_SOURCE_HEADERS_MAX   4096u

## Typedefs

- typedef struct ham_error ham_error_t

  Last error message from a ham call.

- typedef struct ham_pcm ham_pcm_t

  Interleaved 32-bit float PCM.

- typedef struct ham_stream_info ham_stream_info_t

  Stream parameters reported by ham_decoder_info.

- typedef struct ham_output_format ham_output_format_t

  Requested output format for ham_output_open.

- typedef struct ham_output_stats ham_output_stats_t

  Polled snapshot of an output's state and counters.

- typedef struct ham_output ham_output_t

  Opaque PipeWire output handle.

- typedef struct ham_player_config ham_player_config_t

  Configuration for ham_player_create.

- typedef enum ham_player_state ham_player_state_t

  Polled playback state.

- typedef struct ham_player_status ham_player_status_t

  Polled player snapshot.

- typedef struct ham_player ham_player_t

  Opaque player handle.

- typedef enum ham_source_kind ham_source_kind_t

  Which backing store a ham_source_t reads from.

- typedef struct ham_source ham_source_t

  One input source description.

- typedef struct ham_decoder ham_decoder_t

  Opaque decoder handle.

## Enumerations

- enum ham_player_state { HAM_PLAYER_STOPPED = 0 , HAM_PLAYER_PLAYING , HAM_PLAYER_PAUSED , HAM_PLAYER_ENDED , HAM_PLAYER_ERROR }

  Polled playback state.

- enum ham_source_kind { HAM_SOURCE_MEMORY , HAM_SOURCE_PATH , HAM_SOURCE_URL }

  Which backing store a ham_source_t reads from.

## Detailed Description

Shared ham types, limits, and public value structures.

## Macro Definition Documentation

### HAM_CHANNEL_LAYOUT_MAX

`#define HAM_CHANNEL_LAYOUT_MAX 32u`

Size in bytes of a channel layout name in ham_stream_info_t.

### HAM_CODEC_NAME_MAX

`#define HAM_CODEC_NAME_MAX 32u`

Size in bytes of a codec name in ham_stream_info_t.

### HAM_MAX_CHANNELS

`#define HAM_MAX_CHANNELS 32u`

Largest channel count ham accepts from a stream or device.

### HAM_MAX_FRAMES_PER_READ

`#define HAM_MAX_FRAMES_PER_READ 65536u`

Largest frame count one ham_decoder_read call may request.

### HAM_MAX_SAMPLE_RATE

`#define HAM_MAX_SAMPLE_RATE 384000u`

Largest sample rate in Hz ham accepts from a stream or device.

### HAM_SOURCE_HEADERS_MAX

`#define HAM_SOURCE_HEADERS_MAX 4096u`

Largest custom header string in bytes, including the null terminator.

### HAM_SOURCE_URL_MAX

`#define HAM_SOURCE_URL_MAX 8192u`

Largest URL string in bytes, including the null terminator.

## Typedef Documentation

### ham_decoder_t

`typedef struct ham_decoder ham_decoder_t`

Opaque decoder handle.

Allocated by ham_decoder_open from the caller's arena and released by ham_decoder_close; the struct fields are private to the decoder backend.

### ham_error_t

`typedef struct ham_error ham_error_t`

Last error message from a ham call.

The message is a static ASCII string owned by ham and stays valid after the call returns. A null message means no error has been recorded.

### ham_output_format_t

`typedef struct ham_output_format ham_output_format_t`

Requested output format for ham_output_open.

Sample rate and channel count are validated against the caps in this header before a device stream is opened. The device side always negotiates interleaved F32LE; caller PCM is converted to this format.

### ham_output_stats_t

`typedef struct ham_output_stats ham_output_stats_t`

Polled snapshot of an output's state and counters.

### ham_output_t

`typedef struct ham_output ham_output_t`

Opaque PipeWire output handle.

Allocated by ham_output_open from the caller's arena and released by ham_output_close; internal ring and backend state stay private to the output backend.

### ham_pcm_t

`typedef struct ham_pcm ham_pcm_t`

Interleaved 32-bit float PCM.

`frames` is the per-channel frame count, and `samples` has `frames * channels` values with the channels interleaved.

### ham_player_config_t

`typedef struct ham_player_config ham_player_config_t`

Configuration for ham_player_create.

The output format must be nonzero and within the caps in this header. When `output` is null the player opens and owns a PipeWire output with this format; when non-null the player borrows the caller's open output and pushes to it, leaving device start and stop to the caller.

### ham_player_state_t

`typedef enum ham_player_state ham_player_state_t`

Polled playback state.

### ham_player_status_t

`typedef struct ham_player_status ham_player_status_t`

Polled player snapshot.

`position_frames` and `duration_frames` are in the stream's native sample-rate frames. `position_seconds` is derived from the native sample rate. Underruns come from the output backend and include silence pulled while the output ring was empty.

### ham_player_t

`typedef struct ham_player ham_player_t`

Opaque player handle.

Allocated by ham_player_create in the caller's arena. The decode thread and output resources are released by ham_player_destroy.

### ham_source_kind_t

`typedef enum ham_source_kind ham_source_kind_t`

Which backing store a ham_source_t reads from.

### ham_source_t

`typedef struct ham_source ham_source_t`

One input source description.

Initialize with ham_source_init_memory, ham_source_init_path, or ham_source_init_url. The referenced bytes, path, URL, or headers are borrowed and must stay valid until the decoder opened on this source is closed.

### ham_stream_info_t

`typedef struct ham_stream_info ham_stream_info_t`

Stream parameters reported by ham_decoder_info.

## Enumeration Type Documentation

### ham_player_state

`enum ham_player_state`

Polled playback state.

**Enumerator**

| Enumerator | Description |
|------------|-------------|
| HAM_PLAYER_STOPPED | Open and not playing; position retained.    |
| HAM_PLAYER_PLAYING | Decoding and feeding the output.            |
| HAM_PLAYER_PAUSED  | Stopped at a retained position.             |
| HAM_PLAYER_ENDED   | Reached end of stream; seek to resume.      |
| HAM_PLAYER_ERROR   | Stalled on a decode, seek, or output error. |

### ham_source_kind

`enum ham_source_kind`

Which backing store a ham_source_t reads from.

**Enumerator**

| Enumerator | Description |
|------------|-------------|
| HAM_SOURCE_MEMORY | Caller-owned memory bytes.                      |
| HAM_SOURCE_PATH   | File system path opened by the decoder backend. |
| HAM_SOURCE_URL    | Borrowed HTTP or HTTPS URL.                     |
