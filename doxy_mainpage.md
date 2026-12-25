# ham

An audio decoder and playback library for C. ham decodes audio sources with
FFmpeg and sounds them through PipeWire, without bringing along a window,
renderer, UI, or playlist policy.

## Boundary

ham owns two concerns: decode and output. Input is an audio source (memory,
file path, or HTTP/HTTPS URL), output is interleaved `f32` PCM and, through
the player, sound on the default PipeWire sink. FFmpeg handles demuxing and
decoding; PipeWire handles device playback. ham validates input, owns decoder
and player lifecycle, defines PCM and seek contracts, and reports errors. It
contains no video, timing graph, playlist policy, Jellyfin client logic, UI,
or audio post-processing.

## Public headers

### Umbrella (\ref ham.h "ham.h")

Include `<ham.h>` to pull in every public header.

### Types (\ref ham/types.h "ham/types.h")

Defines the shared limits, error type, PCM contract, and value structures:
\ref ham_error_t, \ref ham_pcm_t, \ref ham_stream_info_t,
\ref ham_output_format_t, \ref ham_output_stats_t, \ref ham_player_config_t,
\ref ham_player_status_t, \ref ham_player_state_t, \ref ham_source_kind_t,
\ref ham_source_t, \ref ham_decoder_t, \ref ham_output_t, and
\ref ham_player_t.

### Sources (\ref ham/source.h "ham/source.h")

Create a borrowed source over memory, a file path, or an HTTP/HTTPS URL with
\ref ham_source_init_memory, \ref ham_source_init_path, and
\ref ham_source_init_url. URLs accept an optional CRLF header block and a
nonzero I/O timeout.

### Decoding (\ref ham/decode.h "ham/decode.h")

Open a source with \ref ham_decoder_open, inspect stream parameters with
\ref ham_decoder_info, pull interleaved `f32` PCM with \ref ham_decoder_read,
seek to a native-rate frame with \ref ham_decoder_seek, and release backend
resources with \ref ham_decoder_close.

### Output (\ref ham/output.h "ham/output.h")

Prepare a PipeWire-backed output with \ref ham_output_open, connect it with
\ref ham_output_start, enqueue converted PCM with \ref ham_output_push, pull
device buffers with \ref ham_output_pull, read counters with
\ref ham_output_stats, and stop or release it with \ref ham_output_stop and
\ref ham_output_close.

### Player (\ref ham/player.h "ham/player.h")

Create a threaded player with \ref ham_player_create, open a source with
\ref ham_player_open, drive transport with \ref ham_player_play,
\ref ham_player_pause, \ref ham_player_stop, and \ref ham_player_seek, set
linear volume with \ref ham_player_set_volume, poll state with
\ref ham_player_state and \ref ham_player_status, and tears down with
\ref ham_player_destroy.

### Errors (\ref ham/error.h "ham/error.h")

Clear a stored error with \ref ham_error_clear and set a static ASCII
message with \ref ham_error_set.

## Contracts

- PCM is interleaved `f32` at the stream's native sample rate and channel
  count; player output is negotiated as F32LE and resampled with
  `libswresample` when needed.
- Malformed, truncated, oversized, or unsupported input is rejected with
  `false` and an error string; allocation failure may abort through htils.
- Handles, rings, and preallocated buffers live in the caller's arena. The
  audio callback never allocates, locks, logs, or calls user code.
- FFmpeg and PipeWire types stay private to ham's implementation; public
  headers depend only on htils.
