# ham

An audio decoder and playback library for C. ham decodes audio sources with FFmpeg and sounds them through PipeWire, without bringing along a window, renderer, UI, or playlist policy.

## Boundary

ham owns two concerns: decode and output. Input is an audio source (memory, file path, or HTTP/HTTPS URL), output is interleaved `f32` PCM and, through the player, sound on the default PipeWire sink. FFmpeg handles demuxing and decoding; PipeWire handles device playback. ham validates input, owns decoder and player lifecycle, defines PCM and seek contracts, and reports errors. It contains no video, timing graph, playlist policy, Jellyfin client logic, UI, or audio post-processing.

## Public headers

### Umbrella (ham.h)

Include `<ham.h>` to pull in every public header.

### Types (ham/types.h)

Defines the shared limits, error type, PCM contract, and value structures: ham_error_t, ham_pcm_t, ham_stream_info_t, ham_output_format_t, ham_output_stats_t, ham_player_config_t, ham_player_status_t, ham_player_state_t, ham_source_kind_t, ham_source_t, ham_decoder_t, ham_output_t, and ham_player_t.

### Sources (ham/source.h)

Create a borrowed source over memory, a file path, or an HTTP/HTTPS URL with ham_source_init_memory, ham_source_init_path, and ham_source_init_url. URLs accept an optional CRLF header block and a nonzero I/O timeout.

### Decoding (ham/decode.h)

Open a source with ham_decoder_open, inspect stream parameters with ham_decoder_info, pull interleaved `f32` PCM with ham_decoder_read, seek to a native-rate frame with ham_decoder_seek, and release backend resources with ham_decoder_close.

### Output (ham/output.h)

Prepare a PipeWire-backed output with ham_output_open, connect it with ham_output_start, enqueue converted PCM with ham_output_push, pull device buffers with ham_output_pull, read counters with ham_output_stats, and stop or release it with ham_output_stop and ham_output_close.

### Player (ham/player.h)

Create a threaded player with ham_player_create, open a source with ham_player_open, drive transport with ham_player_play, ham_player_pause, ham_player_stop, and ham_player_seek, set linear volume with ham_player_set_volume, poll state with ham_player_state and ham_player_status, and tears down with ham_player_destroy.

### Errors (ham/error.h)

Clear a stored error with ham_error_clear and set a static ASCII message with ham_error_set.

## Contracts

- PCM is interleaved `f32` at the stream's native sample rate and channel count; player output is negotiated as F32LE and resampled with `libswresample` when needed.

- Malformed, truncated, oversized, or unsupported input is rejected with `false` and an error string; allocation failure may abort through htils.

- Handles, rings, and preallocated buffers live in the caller's arena. The audio callback never allocates, locks, logs, or calls user code.

- FFmpeg and PipeWire types stay private to ham's implementation; public headers depend only on htils.
