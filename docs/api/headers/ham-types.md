# include/ham/types.h File Reference

Shared ham types, limits, and public value structures.

    #include <htils/basictypes.h>
    #include <htils/stringmap.h>

## Data Structures

- struct ham_error

  Last error message from a ham call.

- struct ham_complex

  One complex floating-point value.

- struct ham_pcm

  Interleaved 32-bit float PCM.

- struct ham_stream_info

  Stream parameters reported by ham_decoder_info.

- struct ham_output_format

  Requested output format for ham_output_open.

- struct ham_sink

  One PipeWire output sink discovered by ham_output_query_sinks.

- struct ham_sink_list

  Arena-owned list of PipeWire output sinks.

- struct ham_output_stats

  Polled snapshot of an output's state, counters, and latency.

- struct ham_processing_config

  Opt-in processing configuration for ham_player_create.

- struct ham_processing

  Resolved linear processing state.

- struct ham_player_config

  Configuration for ham_player_create.

- struct ham_player_status

  Polled player snapshot.

- struct ham_source

  One input source description.

- struct ham_tag_values

  One or more UTF-8 values for a normalized tag header.

- struct ham_metadata_artwork

  One attached or provider-supplied artwork payload.

- struct ham_metadata_known

  Normalized known tags derived from the tag map.

- struct ham_metadata_technical

  Technical fields recorded when a source was probed.

- struct ham_metadata

  Immutable metadata and artwork snapshot for one source.

- struct ham_metadata_result

  One batch probe result.

## Macros

- \#define HAM_MAX_CHANNELS   32u

- \#define HAM_MAX_SAMPLE_RATE   384000u

- \#define HAM_MAX_FRAMES_PER_READ   65536u

- \#define HAM_MAX_CROSSFADE_FRAMES   1048576u

- \#define HAM_CODEC_NAME_MAX   32u

- \#define HAM_CHANNEL_LAYOUT_MAX   32u

- \#define HAM_FFT_MAX_LENGTH   1048576u

- \#define HAM_SOURCE_URL_MAX   8192u

- \#define HAM_SOURCE_HEADERS_MAX   4096u

- \#define HAM_OUTPUT_NAME_MAX   256u

- \#define HAM_SINK_MAX   64u

- \#define HAM_METADATA_KEY_MAX   128u

- \#define HAM_METADATA_VALUE_MAX   65536u

- \#define HAM_METADATA_TAG_MAX   512u

- \#define HAM_METADATA_ARTWORK_MAX   16u

- \#define HAM_METADATA_SNAPSHOT_MAX   (32u \* 1024u \* 1024u)

## Typedefs

- typedef struct ham_error ham_error_t

  Last error message from a ham call.

- typedef struct ham_complex ham_complex_t

  One complex floating-point value.

- typedef enum ham_fft_kind ham_fft_kind_t

  Transform family for ham_fft_create.

- typedef struct ham_fft ham_fft_t

  Opaque FFT plan handle.

- typedef struct ham_pcm ham_pcm_t

  Interleaved 32-bit float PCM.

- typedef struct ham_stream_info ham_stream_info_t

  Stream parameters reported by ham_decoder_info.

- typedef struct ham_output_format ham_output_format_t

  Requested output format for ham_output_open.

- typedef struct ham_sink ham_sink_t

  One PipeWire output sink discovered by ham_output_query_sinks.

- typedef struct ham_sink_list ham_sink_list_t

  Arena-owned list of PipeWire output sinks.

- typedef struct ham_output_stats ham_output_stats_t

  Polled snapshot of an output's state, counters, and latency.

- typedef struct ham_output ham_output_t

  Opaque PipeWire output handle.

- typedef enum ham_replaygain_mode ham_replaygain_mode_t

  ReplayGain tag selection for ham_processing_resolve.

- typedef struct ham_processing_config ham_processing_config_t

  Opt-in processing configuration for ham_player_create.

- typedef struct ham_processing ham_processing_t

  Resolved linear processing state.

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

- typedef struct ham_tag_values ham_tag_values_t

  One or more UTF-8 values for a normalized tag header.

- typedef enum ham_artwork_type ham_artwork_type_t

  Standard attached-picture types.

- typedef struct ham_metadata_artwork ham_metadata_artwork_t

  One attached or provider-supplied artwork payload.

- typedef struct ham_metadata_known ham_metadata_known_t

  Normalized known tags derived from the tag map.

- typedef struct ham_metadata_technical ham_metadata_technical_t

  Technical fields recorded when a source was probed.

- typedef struct ham_metadata ham_metadata_t

  Immutable metadata and artwork snapshot for one source.

- typedef struct ham_metadata_result ham_metadata_result_t

  One batch probe result.

## Enumerations

- enum ham_fft_kind { HAM_FFT_COMPLEX , HAM_FFT_REAL }

  Transform family for ham_fft_create.

- enum ham_replaygain_mode { HAM_REPLAYGAIN_OFF = 0 , HAM_REPLAYGAIN_TRACK , HAM_REPLAYGAIN_ALBUM }

  ReplayGain tag selection for ham_processing_resolve.

- enum ham_player_state { HAM_PLAYER_STOPPED = 0 , HAM_PLAYER_PLAYING , HAM_PLAYER_PAUSED , HAM_PLAYER_ENDED , HAM_PLAYER_ERROR }

  Polled playback state.

- enum ham_source_kind { HAM_SOURCE_MEMORY , HAM_SOURCE_PATH , HAM_SOURCE_URL }

  Which backing store a ham_source_t reads from.

- enum ham_artwork_type { HAM_ARTWORK_OTHER , HAM_ARTWORK_ICON_32 , HAM_ARTWORK_ICON_OTHER , HAM_ARTWORK_FRONT_COVER , HAM_ARTWORK_BACK_COVER , HAM_ARTWORK_LEAFLET , HAM_ARTWORK_MEDIA , HAM_ARTWORK_LEAD_ARTIST , HAM_ARTWORK_ARTIST , HAM_ARTWORK_CONDUCTOR , HAM_ARTWORK_BAND , HAM_ARTWORK_COMPOSER , HAM_ARTWORK_LYRICIST , HAM_ARTWORK_RECORDING_LOCATION , HAM_ARTWORK_DURING_RECORDING , HAM_ARTWORK_DURING_PERFORMANCE , HAM_ARTWORK_SCREEN_CAPTURE , HAM_ARTWORK_BRIGHT_FISH , HAM_ARTWORK_ILLUSTRATION , HAM_ARTWORK_BAND_LOGO , HAM_ARTWORK_PUBLISHER_LOGO }

  Standard attached-picture types.

## Detailed Description

Shared ham types, limits, and public value structures.

The types in this header connect ham's three layers. Sources are described by ham_source_t. The constructors ham_source_init_memory, ham_source_init_path, and ham_source_init_url only validate and borrow a backing store (memory bytes, a file path, or an HTTP(S) URL with optional headers and timeout), so all three behave identically once opened. ham_decoder_t opens a source, decodes it through FFmpeg, and returns interleaved f32 PCM frames at the stream's native sample rate and channel count; ham_pcm_t describes that layout, with each frame holding one sample per channel and `frames` \* `channels` floats in `samples`. ham_player_t composes a decoder with an output on a worker thread: ham_player_open consumes the same ham_source_t, transport calls enqueue commands without blocking, and callers poll ham_player_status_t instead of pulling PCM. Its state moves through HAM_PLAYER_STOPPED, HAM_PLAYER_PLAYING, HAM_PLAYER_PAUSED, HAM_PLAYER_ENDED, and HAM_PLAYER_ERROR; see ham_player_state.

A caller-owned arena supplies handles and buffers and must outlive every handle allocated from it. Synchronous calls return false and fill ham_error_t when validation, I/O, or decoding fails; after playback starts, asynchronous failures appear in ham_player_status_t `error` and move the state to HAM_PLAYER_ERROR.

``` c
#include <stdio.h>
#include <time.h>

#include <ham.h>
#include <htils/arena.h>

static void report_error(const cstr *message) {
  fprintf(stderr, "ham: %s\n", message ? message : "unknown error");
}

static void sleep_ms(u32 ms) {
  struct timespec ts = {.tv_sec = (time_t)(ms / 1000u),
                        .tv_nsec = (long)(ms % 1000u) * 1000000L};
  nanosleep(&ts, null);
}

int main(void) {
  arena_t *arena = arena_new(MiB(32), MiB(1));
  if (!arena) {
    fprintf(stderr, "could not allocate arena\n");
    return 1;
  }

  int result = 1;
  ham_error_t err = {0};

  // Memory and URL sources use the same flow with their init functions.
  ham_source_t source = {0};
  if (!ham_source_init_path(&source, "track.flac", &err)) {
    report_error(err.message);
    goto done;
  }

  // Decode the source to interleaved f32 PCM frames.
  ham_decoder_t *decoder = null;
  if (!ham_decoder_open(&decoder, arena, &source, &err)) {
    report_error(err.message);
    goto done;
  }

  ham_stream_info_t info = {0};
  if (!ham_decoder_info(decoder, &info)) {
    report_error("could not read stream information");
    ham_decoder_close(decoder);
    goto done;
  }

  const u32 max_frames = 1024u;
  f32 *pcm = arena_alloc(arena, f32,
                         (u64)max_frames * (u64)info.channels);
  if (!pcm) {
    fprintf(stderr, "could not allocate PCM buffer\n");
    ham_decoder_close(decoder);
    goto done;
  }

  for (;;) {
    i32 got = ham_decoder_read(decoder, pcm, max_frames, &err);
    if (got < 0) {
      report_error(err.message);
      ham_decoder_close(decoder);
      goto done;
    }

    if (got == 0)
      break;
    // pcm holds got frames of interleaved f32 samples.
  }

  ham_decoder_close(decoder);

  // Play the same source; the player owns and starts its PipeWire output.
  ham_player_config_t cfg = {
      .format = {.sample_rate = 48000u, .channels = 2u},
  };

  ham_player_t *player = null;
  if (!ham_player_create(&player, arena, &cfg, &err)) {
    report_error(err.message);
    goto done;
  }

  if (!ham_player_open(player, &source, &err)) {
    report_error(err.message);
    ham_player_destroy(player);
    goto done;
  }

  if (!ham_player_play(player, &err)) {
    report_error(err.message);
    ham_player_destroy(player);
    goto done;
  }

  ham_player_status_t status = {0};
  for (;;) {
    if (!ham_player_state(player, &status)) {
      report_error("could not read player status");
      ham_player_destroy(player);
      goto done;
    }

    if (status.state == HAM_PLAYER_ERROR) {
      report_error(status.error.message);
      ham_player_destroy(player);
      goto done;
    }

    if (status.state == HAM_PLAYER_ENDED)
      break;

    sleep_ms(10u);
  }

  ham_player_destroy(player);
  result = 0;

done:
  arena_free(arena);
  return result;
}
```

## Macro Definition Documentation

### HAM_CHANNEL_LAYOUT_MAX

`#define HAM_CHANNEL_LAYOUT_MAX 32u`

Size in bytes of a channel layout name in ham_stream_info_t.

### HAM_CODEC_NAME_MAX

`#define HAM_CODEC_NAME_MAX 32u`

Size in bytes of a codec name in ham_stream_info_t.

### HAM_FFT_MAX_LENGTH

`#define HAM_FFT_MAX_LENGTH 1048576u`

Largest transform length in samples accepted by ham_fft_create.

### HAM_MAX_CHANNELS

`#define HAM_MAX_CHANNELS 32u`

Largest channel count ham accepts from a stream or device.

### HAM_MAX_CROSSFADE_FRAMES

`#define HAM_MAX_CROSSFADE_FRAMES 1048576u`

Largest cross-fade overlap in output frames accepted by ham_player_create.

### HAM_MAX_FRAMES_PER_READ

`#define HAM_MAX_FRAMES_PER_READ 65536u`

Largest frame count one ham_decoder_read call may request.

### HAM_MAX_SAMPLE_RATE

`#define HAM_MAX_SAMPLE_RATE 384000u`

Largest sample rate in Hz ham accepts from a stream or device.

### HAM_METADATA_ARTWORK_MAX

`#define HAM_METADATA_ARTWORK_MAX 16u`

Largest number of artwork entries retained in one metadata snapshot.

### HAM_METADATA_KEY_MAX

`#define HAM_METADATA_KEY_MAX 128u`

Largest normalized tag key in bytes, including the null terminator.

### HAM_METADATA_SNAPSHOT_MAX

`#define HAM_METADATA_SNAPSHOT_MAX (32u * 1024u * 1024u)`

Largest total snapshot bytes for tag text, technical strings, artwork metadata, and artwork bytes.

### HAM_METADATA_TAG_MAX

`#define HAM_METADATA_TAG_MAX 512u`

Largest number of tag values retained in one metadata snapshot.

### HAM_METADATA_VALUE_MAX

`#define HAM_METADATA_VALUE_MAX 65536u`

Largest single tag value or artwork description in bytes, including the null terminator.

### HAM_OUTPUT_NAME_MAX

`#define HAM_OUTPUT_NAME_MAX 256u`

Largest PipeWire output identity or target string in bytes, including the null terminator.

### HAM_SINK_MAX

`#define HAM_SINK_MAX 64u`

Largest number of PipeWire sinks returned by ham_output_query_sinks.

### HAM_SOURCE_HEADERS_MAX

`#define HAM_SOURCE_HEADERS_MAX 4096u`

Largest custom header string in bytes, including the null terminator.

### HAM_SOURCE_URL_MAX

`#define HAM_SOURCE_URL_MAX 8192u`

Largest URL string in bytes, including the null terminator.

## Typedef Documentation

### ham_artwork_type_t

`typedef enum ham_artwork_type ham_artwork_type_t`

Standard attached-picture types.

Values follow the ID3v2 and Vorbis picture type numbering.

### ham_complex_t

`typedef struct ham_complex ham_complex_t`

One complex floating-point value.

Layout matches a pair of `f32` values, real then imaginary, and is used by ham_fft_transform for complex inputs, outputs, and real transform bins.

### ham_decoder_t

`typedef struct ham_decoder ham_decoder_t`

Opaque decoder handle.

Allocated by ham_decoder_open from the caller's arena and released by ham_decoder_close; the struct fields are private to the decoder backend.

### ham_error_t

`typedef struct ham_error ham_error_t`

Last error message from a ham call.

The message is a static ASCII string owned by ham and stays valid after the call returns. A null message means no error has been recorded.

### ham_fft_kind_t

`typedef enum ham_fft_kind ham_fft_kind_t`

Transform family for ham_fft_create.

### ham_fft_t

`typedef struct ham_fft ham_fft_t`

Opaque FFT plan handle.

Allocated by ham_fft_create from the caller's arena and released by ham_fft_close; the transform context stays private.

### ham_metadata_artwork_t

`typedef struct ham_metadata_artwork ham_metadata_artwork_t`

One attached or provider-supplied artwork payload.

Bytes are the original encoded image; ham does not decode or resize them. Entries are arena-owned and immutable, and index is their zero-based order in the metadata snapshot.

### ham_metadata_known_t

`typedef struct ham_metadata_known ham_metadata_known_t`

Normalized known tags derived from the tag map.

Pointers reference arena-owned strings and arrays in the snapshot. Single-valued fields use the first value of their canonical header; list fields preserve every value of their multi-value header. Numeric and boolean fields are zero or false when absent or unparsable.

### ham_metadata_result_t

`typedef struct ham_metadata_result ham_metadata_result_t`

One batch probe result.

On failure `ok` is false, `error` holds the reason, and `metadata` is zeroed. On success `ok` is true and `metadata` is filled.

### ham_metadata_t

`typedef struct ham_metadata ham_metadata_t`

Immutable metadata and artwork snapshot for one source.

`tags` maps normalized lowercase header names to multi-value lists; common aliases such as albumartist and tracknumber are canonicalized in memory without modifying the source. `known` is normalized from the map. The snapshot owns its strings, arrays, and artwork bytes in an arena; missing tags and artwork are normal empty fields. `truncated` is true when a cap or malformed entry caused metadata to be omitted.

### ham_metadata_technical_t

`typedef struct ham_metadata_technical ham_metadata_technical_t`

Technical fields recorded when a source was probed.

### ham_output_format_t

`typedef struct ham_output_format ham_output_format_t`

Requested output format for ham_output_open.

Sample rate and channel count are validated against the caps in this header before a device stream is opened. The device side always negotiates interleaved F32LE; caller PCM is converted to this format.

### ham_output_stats_t

`typedef struct ham_output_stats ham_output_stats_t`

Polled snapshot of an output's state, counters, and latency.

`latency_frames` is the current effective playback latency in output frames: `measured_latency_frames` plus `latency_offset_frames`, clamped to zero. The measured PipeWire estimate is zero while the output is not started or no stream time is available.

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

The output format must be nonzero and within the caps in this header. When `output` is null the player opens and owns a PipeWire output with this format; when non-null the player borrows the caller's open output and pushes to it, leaving device start and stop to the caller. A nonzero `tap_frames` opens a PCM tap ring on the output in that output format, sized for `tap_frames` frames; zero disables the tap. `processing` is validated at create and resolved against each opened source's metadata; zero disables processing. A nonzero `crossfade_frames` enables opt-in equal-power cross-fade over that many output frames between consecutive tracks queued with ham_player_set_next, bounded by HAM_MAX_CROSSFADE_FRAMES. Cross-fade requires matching native sample rate and channel count between the two tracks; mismatched formats hand off gaplessly without overlap. Zero disables cross-fade and preserves the bit-identical gapless path. Non-null `app_name`, `stream_name`, and `target` values are copied into the player's output before it starts; null fields leave the output defaults (or a borrowed output's settings) alone.

### ham_player_state_t

`typedef enum ham_player_state ham_player_state_t`

Polled playback state.

### ham_player_status_t

`typedef struct ham_player_status ham_player_status_t`

Polled player snapshot.

`position_frames` and `duration_frames` are in the stream's native sample-rate frames. `position_seconds` is derived from the native sample rate. Underruns come from the output backend and include silence pulled while the output ring was empty. `output_latency_frames` is the effective playback latency of the output in output-format frames, including `output_latency_offset_frames`, and clamped to zero. `output_measured_latency_frames` is the measured PipeWire latency in output-format frames before the manual offset.

### ham_player_t

`typedef struct ham_player ham_player_t`

Opaque player handle.

Allocated by ham_player_create in the caller's arena. The decode thread and output resources are released by ham_player_destroy.

### ham_processing_config_t

`typedef struct ham_processing_config ham_processing_config_t`

Opt-in processing configuration for ham_player_create.

A zero-initialized struct disables all processing. Pregain is a finite dB value in \[-120, 24\]. ReplayGain mode selects track or album metadata gain, falling back to the other mode and then 0 dB. When `prevent_clipping` is true, total gain is capped by the selected peak when present and applied samples are hard-clamped to \[-1, 1\].

### ham_processing_t

`typedef struct ham_processing ham_processing_t`

Resolved linear processing state.

Produced by ham_processing_resolve and applied in pregain then ReplayGain order before player output volume. `replaygain_gain` includes any clipping-prevention cap.

### ham_replaygain_mode_t

`typedef enum ham_replaygain_mode ham_replaygain_mode_t`

ReplayGain tag selection for ham_processing_resolve.

### ham_sink_list_t

`typedef struct ham_sink_list ham_sink_list_t`

Arena-owned list of PipeWire output sinks.

Returned by ham_output_query_sinks, sorted by description then name. `items` is null when `count` is zero.

### ham_sink_t

`typedef struct ham_sink ham_sink_t`

One PipeWire output sink discovered by ham_output_query_sinks.

Both strings are bounded copies owned by the query arena.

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

### ham_tag_values_t

`typedef struct ham_tag_values ham_tag_values_t`

One or more UTF-8 values for a normalized tag header.

Values are arena-owned and immutable. Multi-value tags keep their source order; the values pointer is null when count is zero.

## Enumeration Type Documentation

### ham_artwork_type

`enum ham_artwork_type`

Standard attached-picture types.

Values follow the ID3v2 and Vorbis picture type numbering.

**Enumerator**

| Enumerator | Description |
|------------|-------------|
| HAM_ARTWORK_OTHER              | Other or unspecified picture. |
| HAM_ARTWORK_ICON_32            | 32x32 file icon.              |
| HAM_ARTWORK_ICON_OTHER         | Other file icon.              |
| HAM_ARTWORK_FRONT_COVER        | Front cover.                  |
| HAM_ARTWORK_BACK_COVER         | Back cover.                   |
| HAM_ARTWORK_LEAFLET            | Leaflet page.                 |
| HAM_ARTWORK_MEDIA              | Media label side.             |
| HAM_ARTWORK_LEAD_ARTIST        | Lead artist or performer.     |
| HAM_ARTWORK_ARTIST             | Artist or performer.          |
| HAM_ARTWORK_CONDUCTOR          | Conductor.                    |
| HAM_ARTWORK_BAND               | Band or orchestra.            |
| HAM_ARTWORK_COMPOSER           | Composer.                     |
| HAM_ARTWORK_LYRICIST           | Lyricist or text writer.      |
| HAM_ARTWORK_RECORDING_LOCATION | Recording location.           |
| HAM_ARTWORK_DURING_RECORDING   | Image during recording.       |
| HAM_ARTWORK_DURING_PERFORMANCE | Image during performance.     |
| HAM_ARTWORK_SCREEN_CAPTURE     | Video screen capture.         |
| HAM_ARTWORK_BRIGHT_FISH        | A bright coloured fish.       |
| HAM_ARTWORK_ILLUSTRATION       | Illustration.                 |
| HAM_ARTWORK_BAND_LOGO          | Band or artist logotype.      |
| HAM_ARTWORK_PUBLISHER_LOGO     | Publisher or studio logotype. |

### ham_fft_kind

`enum ham_fft_kind`

Transform family for ham_fft_create.

**Enumerator**

| Enumerator | Description |
|------------|-------------|
| HAM_FFT_COMPLEX | N complex samples in and out.         |
| HAM_FFT_REAL    | N f32 samples and N/2+1 complex bins. |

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

### ham_replaygain_mode

`enum ham_replaygain_mode`

ReplayGain tag selection for ham_processing_resolve.

**Enumerator**

| Enumerator | Description |
|------------|-------------|
| HAM_REPLAYGAIN_OFF   | Ignore ReplayGain tags.             |
| HAM_REPLAYGAIN_TRACK | Prefer track gain, then album gain. |
| HAM_REPLAYGAIN_ALBUM | Prefer album gain, then track gain. |

### ham_source_kind

`enum ham_source_kind`

Which backing store a ham_source_t reads from.

**Enumerator**

| Enumerator | Description |
|------------|-------------|
| HAM_SOURCE_MEMORY | Caller-owned memory bytes.                      |
| HAM_SOURCE_PATH   | File system path opened by the decoder backend. |
| HAM_SOURCE_URL    | Borrowed HTTP or HTTPS URL.                     |
