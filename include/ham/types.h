#ifndef HAM_TYPES_H
#define HAM_TYPES_H

/**
 * @file types.h
 * @brief Shared ham types, limits, and public value structures.
 * @details The types in this header connect ham's three layers. Sources are
 * described by @ref ham_source_t. The constructors
 * @ref ham_source_init_memory, @ref ham_source_init_path, and
 * @ref ham_source_init_url only validate and borrow a backing store (memory
 * bytes, a file path, or an HTTP(S) URL with optional headers and timeout),
 * so all three behave identically once opened.
 * @ref ham_decoder_t opens a source, decodes it through FFmpeg, and returns
 * interleaved f32 PCM frames at the stream's native sample rate and channel
 * count; @ref ham_pcm_t describes that layout, with each frame holding one
 * sample per channel and @c frames * @c channels floats in @c samples.
 * @ref ham_player_t composes a decoder with an output on a worker thread:
 * @ref ham_player_open consumes the same @ref ham_source_t, transport calls
 * enqueue commands without blocking, and callers poll
 * @ref ham_player_status_t instead of pulling PCM. Its state moves through
 * @ref HAM_PLAYER_STOPPED, @ref HAM_PLAYER_PLAYING, @ref HAM_PLAYER_PAUSED,
 * @ref HAM_PLAYER_ENDED, and @ref HAM_PLAYER_ERROR; see
 * @ref ham_player_state.
 *
 * A caller-owned arena supplies handles and buffers and must outlive every
 * handle allocated from it. Synchronous calls return false and fill
 * @ref ham_error_t when validation, I/O, or decoding fails; after playback
 * starts, asynchronous failures appear in @ref ham_player_status_t @c error
 * and move the state to @ref HAM_PLAYER_ERROR.
 *
 * @code
 * #include <stdio.h>
 * #include <time.h>
 *
 * #include <ham.h>
 * #include <htils/arena.h>
 *
 * static void report_error(const cstr *message) {
 *   fprintf(stderr, "ham: %s\n", message ? message : "unknown error");
 * }
 *
 * static void sleep_ms(u32 ms) {
 *   struct timespec ts = {.tv_sec = (time_t)(ms / 1000u),
 *                         .tv_nsec = (long)(ms % 1000u) * 1000000L};
 *   nanosleep(&ts, null);
 * }
 *
 * int main(void) {
 *   arena_t *arena = arena_new(MiB(32), MiB(1));
 *   if (!arena) {
 *     fprintf(stderr, "could not allocate arena\n");
 *     return 1;
 *   }
 *
 *   int result = 1;
 *   ham_error_t err = {0};
 *
 *   // Memory and URL sources use the same flow with their init functions.
 *   ham_source_t source = {0};
 *   if (!ham_source_init_path(&source, "track.flac", &err)) {
 *     report_error(err.message);
 *     goto done;
 *   }
 *
 *   // Decode the source to interleaved f32 PCM frames.
 *   ham_decoder_t *decoder = null;
 *   if (!ham_decoder_open(&decoder, arena, &source, &err)) {
 *     report_error(err.message);
 *     goto done;
 *   }
 *
 *   ham_stream_info_t info = {0};
 *   if (!ham_decoder_info(decoder, &info)) {
 *     report_error("could not read stream information");
 *     ham_decoder_close(decoder);
 *     goto done;
 *   }
 *
 *   const u32 max_frames = 1024u;
 *   f32 *pcm = arena_alloc(arena, f32,
 *                          (u64)max_frames * (u64)info.channels);
 *   if (!pcm) {
 *     fprintf(stderr, "could not allocate PCM buffer\n");
 *     ham_decoder_close(decoder);
 *     goto done;
 *   }
 *
 *   for (;;) {
 *     i32 got = ham_decoder_read(decoder, pcm, max_frames, &err);
 *     if (got < 0) {
 *       report_error(err.message);
 *       ham_decoder_close(decoder);
 *       goto done;
 *     }
 *
 *     if (got == 0)
 *       break;
 *     // pcm holds got frames of interleaved f32 samples.
 *   }
 *
 *   ham_decoder_close(decoder);
 *
 *   // Play the same source; the player owns and starts its PipeWire output.
 *   ham_player_config_t cfg = {
 *       .format = {.sample_rate = 48000u, .channels = 2u},
 *   };
 *
 *   ham_player_t *player = null;
 *   if (!ham_player_create(&player, arena, &cfg, &err)) {
 *     report_error(err.message);
 *     goto done;
 *   }
 *
 *   if (!ham_player_open(player, &source, &err)) {
 *     report_error(err.message);
 *     ham_player_destroy(player);
 *     goto done;
 *   }
 *
 *   if (!ham_player_play(player, &err)) {
 *     report_error(err.message);
 *     ham_player_destroy(player);
 *     goto done;
 *   }
 *
 *   ham_player_status_t status = {0};
 *   for (;;) {
 *     if (!ham_player_state(player, &status)) {
 *       report_error("could not read player status");
 *       ham_player_destroy(player);
 *       goto done;
 *     }
 *
 *     if (status.state == HAM_PLAYER_ERROR) {
 *       report_error(status.error.message);
 *       ham_player_destroy(player);
 *       goto done;
 *     }
 *
 *     if (status.state == HAM_PLAYER_ENDED)
 *       break;
 *
 *     sleep_ms(10u);
 *   }
 *
 *   ham_player_destroy(player);
 *   result = 0;
 *
 * done:
 *   arena_free(arena);
 *   return result;
 * }
 * @endcode
 */

/***********************************/

#include <htils/basictypes.h>
#include <htils/stringmap.h>

/***********************************/

/** Largest channel count ham accepts from a stream or device. */
#define HAM_MAX_CHANNELS 32u

/** Largest sample rate in Hz ham accepts from a stream or device. */
#define HAM_MAX_SAMPLE_RATE 384000u

/** Largest frame count one @ref ham_decoder_read call may request. */
#define HAM_MAX_FRAMES_PER_READ 65536u

/**
 * Largest cross-fade overlap in output frames accepted by
 * @ref ham_player_create.
 */
#define HAM_MAX_CROSSFADE_FRAMES 1048576u

/** Size in bytes of a codec name in @ref ham_stream_info_t. */
#define HAM_CODEC_NAME_MAX 32u

/** Size in bytes of a channel layout name in @ref ham_stream_info_t. */
#define HAM_CHANNEL_LAYOUT_MAX 32u

/** Largest transform length in samples accepted by @ref ham_fft_create. */
#define HAM_FFT_MAX_LENGTH 1048576u

/** Largest URL string in bytes, including the null terminator. */
#define HAM_SOURCE_URL_MAX 8192u

/** Largest custom header string in bytes, including the null terminator. */
#define HAM_SOURCE_HEADERS_MAX 4096u

/** Largest PipeWire output identity or target string in bytes, including the
 * null terminator. */
#define HAM_OUTPUT_NAME_MAX 256u

/** Largest number of PipeWire sinks returned by @ref ham_output_query_sinks. */
#define HAM_SINK_MAX 64u

/** Largest normalized tag key in bytes, including the null terminator. */
#define HAM_METADATA_KEY_MAX 128u

/** Largest single tag value or artwork description in bytes, including the
 * null terminator. */
#define HAM_METADATA_VALUE_MAX 65536u

/** Largest number of tag values retained in one metadata snapshot. */
#define HAM_METADATA_TAG_MAX 512u

/** Largest number of artwork entries retained in one metadata snapshot. */
#define HAM_METADATA_ARTWORK_MAX 16u

/** Largest total snapshot bytes for tag text, technical strings, artwork
 * metadata, and artwork bytes. */
#define HAM_METADATA_SNAPSHOT_MAX (32u * 1024u * 1024u)

//
//
//

/**
 * @brief Last error message from a ham call.
 * @details The message is a static ASCII string owned by ham and stays valid
 * after the call returns. A null message means no error has been recorded.
 */
typedef struct ham_error {
  const cstr *message; /**< Static ASCII error text, or null when unset. */
} ham_error_t;

//
//
//

/**
 * @brief One complex floating-point value.
 * @details Layout matches a pair of @c f32 values, real then imaginary, and
 * is used by @ref ham_fft_transform for complex inputs, outputs, and real
 * transform bins.
 */
typedef struct ham_complex {
  f32 re; /**< Real component. */
  f32 im; /**< Imaginary component. */
} ham_complex_t;

//
//
//

/**
 * @brief Transform family for @ref ham_fft_create.
 */
typedef enum ham_fft_kind {
  HAM_FFT_COMPLEX, /**< N complex samples in and out. */
  HAM_FFT_REAL,    /**< N f32 samples and N/2+1 complex bins. */
} ham_fft_kind_t;

//
//
//

/**
 * @brief Opaque FFT plan handle.
 * @details Allocated by @ref ham_fft_create from the caller's arena and
 * released by @ref ham_fft_close; the transform context stays private.
 */
typedef struct ham_fft ham_fft_t;

//
//
//

/**
 * @brief Interleaved 32-bit float PCM.
 * @details @c frames is the per-channel frame count, and @c samples has
 * `frames * channels` values with the channels interleaved.
 */
typedef struct ham_pcm {
  f32 *samples;    /**< Interleaved samples, or null when empty. */
  u32 frames;      /**< Per-channel frame count. */
  u32 channels;    /**< Channel count, nonzero. */
  u32 sample_rate; /**< Sample rate in Hz, nonzero. */
} ham_pcm_t;

//
//
//

/**
 * @brief Stream parameters reported by @ref ham_decoder_info.
 */
typedef struct ham_stream_info {
  cstr codec[HAM_CODEC_NAME_MAX]; /**< Codec name, null-terminated. */
  u32 sample_rate;                /**< Native sample rate in Hz. */
  u32 channels;                   /**< Native channel count. */
  cstr channel_layout[HAM_CHANNEL_LAYOUT_MAX]; /**< Layout name,
                                                  null-terminated. */
  u64 duration_frames; /**< Duration in native frames when known. */
  b32 has_duration;    /**< True when @c duration_frames is known. */
  b32 seekable;        /**< True when the source supports seeking. */
} ham_stream_info_t;

//
//
//

/**
 * @brief Requested output format for @ref ham_output_open.
 * @details Sample rate and channel count are validated against the caps in
 * this header before a device stream is opened. The device side always
 * negotiates interleaved F32LE; caller PCM is converted to this format.
 */
typedef struct ham_output_format {
  u32 sample_rate; /**< Requested output sample rate in Hz, nonzero. */
  u32 channels;    /**< Requested output channel count, nonzero. */
} ham_output_format_t;

//
//
//

/**
 * @brief One PipeWire output sink discovered by @ref ham_output_query_sinks.
 * @details Both strings are bounded copies owned by the query arena.
 */
typedef struct ham_sink {
  cstr name[HAM_OUTPUT_NAME_MAX]; /**< PipeWire @c node.name target value. */
  cstr description[HAM_OUTPUT_NAME_MAX]; /**< Human-readable description. */
} ham_sink_t;

//
//
//

/**
 * @brief Arena-owned list of PipeWire output sinks.
 * @details Returned by @ref ham_output_query_sinks, sorted by description then
 * name. @c items is null when @c count is zero.
 */
typedef struct ham_sink_list {
  ham_sink_t *items; /**< Sink entries in sorted order, or null when empty. */
  u32 count;         /**< Number of entries, at most @ref HAM_SINK_MAX. */
} ham_sink_list_t;

//
//
//

/**
 * @brief Polled snapshot of an output's state, counters, and latency.
 * @details @c latency_frames is the current effective playback latency in
 * output frames: @c measured_latency_frames plus @c latency_offset_frames,
 * clamped to zero. The measured PipeWire estimate is zero while the output is
 * not started or no stream time is available.
 */
typedef struct ham_output_stats {
  u32 sample_rate;    /**< Output sample rate in Hz. */
  u32 channels;       /**< Output channel count. */
  u32 queued_frames;  /**< Frames waiting in the ring buffer. */
  u64 frames_played;  /**< Real PCM frames pulled from the ring. */
  u64 underruns;      /**< Pulls that had to fill silence. */
  u64 latency_frames; /**< Effective playback latency in output frames. */
  u64 measured_latency_frames; /**< Measured PipeWire latency in output
                                    frames, before the manual offset. */
  i32 latency_offset_frames;   /**< Manual latency offset in output frames. */
} ham_output_stats_t;

//
//
//

/**
 * @brief Opaque PipeWire output handle.
 * @details Allocated by @ref ham_output_open from the caller's arena and
 * released by @ref ham_output_close; internal ring and backend state stay
 * private to the output backend.
 */
typedef struct ham_output ham_output_t;

//
//
//

/**
 * @brief ReplayGain tag selection for @ref ham_processing_resolve.
 */
typedef enum ham_replaygain_mode {
  HAM_REPLAYGAIN_OFF = 0, /**< Ignore ReplayGain tags. */
  HAM_REPLAYGAIN_TRACK,   /**< Prefer track gain, then album gain. */
  HAM_REPLAYGAIN_ALBUM,   /**< Prefer album gain, then track gain. */
} ham_replaygain_mode_t;

//
//
//

/**
 * @brief Opt-in processing configuration for @ref ham_player_create.
 * @details A zero-initialized struct disables all processing. Pregain is a
 * finite dB value in [-120, 24]. ReplayGain mode selects track or album
 * metadata gain, falling back to the other mode and then 0 dB. When
 * @c prevent_clipping is true, total gain is capped by the selected peak when
 * present and applied samples are hard-clamped to [-1, 1].
 */
typedef struct ham_processing_config {
  f32 pregain_db; /**< Constant pregain in dB, zero for unity. */
  ham_replaygain_mode_t replaygain; /**< ReplayGain mode, or off. */
  b32 prevent_clipping; /**< True to cap by peak and clamp to [-1, 1]. */
} ham_processing_config_t;

//
//
//

/**
 * @brief Resolved linear processing state.
 * @details Produced by @ref ham_processing_resolve and applied in pregain then
 * ReplayGain order before player output volume. @c replaygain_gain includes
 * any clipping-prevention cap.
 */
typedef struct ham_processing {
  f32 pregain_gain;     /**< Linear pregain gain. */
  f32 replaygain_gain;  /**< Linear ReplayGain gain after any peak cap. */
  b32 prevent_clipping; /**< True to hard-clamp applied samples to [-1, 1]. */
} ham_processing_t;

//
//
//

/**
 * @brief Configuration for @ref ham_player_create.
 * @details The output format must be nonzero and within the caps in this
 * header. When @c output is null the player opens and owns a PipeWire output
 * with this format; when non-null the player borrows the caller's open output
 * and pushes to it, leaving device start and stop to the caller. A nonzero
 * @c tap_frames opens a PCM tap ring on the output in that output format,
 * sized for @c tap_frames frames; zero disables the tap. @c processing is
 * validated at create and resolved against each opened source's metadata;
 * zero disables processing. A nonzero @c crossfade_frames enables opt-in
 * equal-power cross-fade over that many output frames between consecutive
 * tracks queued with @ref ham_player_set_next, bounded by
 * @ref HAM_MAX_CROSSFADE_FRAMES. Cross-fade requires matching native sample
 * rate and channel count between the two tracks; mismatched formats hand off
 * gaplessly without overlap. Zero disables cross-fade and preserves the
 * bit-identical gapless path. Non-null @c app_name, @c stream_name, and
 * @c target values are copied into the player's output before it starts; null
 * fields leave the output defaults (or a borrowed output's settings) alone.
 */
typedef struct ham_player_config {
  ham_output_format_t format; /**< Requested sample rate and channels. */
  ham_output_t *output;       /**< Optional borrowed output, or null. */
  u32 tap_frames; /**< Optional tap ring capacity in output frames, or zero. */
  ham_processing_config_t
      processing;          /**< Optional processing; zero disables. */
  u32 crossfade_frames;    /**< Cross-fade overlap in output frames, or zero. */
  const cstr *app_name;    /**< PipeWire application name, or null. */
  const cstr *stream_name; /**< PipeWire stream and node name, or null. */
  const cstr *target;      /**< Target sink node name or serial, or null. */
} ham_player_config_t;

//
//
//

/**
 * @brief Polled playback state.
 */
typedef enum ham_player_state {
  HAM_PLAYER_STOPPED = 0, /**< Open and not playing; position retained. */
  HAM_PLAYER_PLAYING,     /**< Decoding and feeding the output. */
  HAM_PLAYER_PAUSED,      /**< Stopped at a retained position. */
  HAM_PLAYER_ENDED,       /**< Reached end of stream; seek to resume. */
  HAM_PLAYER_ERROR,       /**< Stalled on a decode, seek, or output error. */
} ham_player_state_t;

//
//
//

/**
 * @brief Polled player snapshot.
 * @details @c position_frames and @c duration_frames are in the stream's
 * native sample-rate frames. @c position_seconds is derived from the native
 * sample rate. Underruns come from the output backend and include silence
 * pulled while the output ring was empty. @c output_latency_frames is the
 * effective playback latency of the output in output-format frames, including
 * @c output_latency_offset_frames, and clamped to zero.
 * @c output_measured_latency_frames is the measured PipeWire latency in
 * output-format frames before the manual offset.
 */
typedef struct ham_player_status {
  ham_player_state_t state;  /**< Current transport state. */
  u64 position_frames;       /**< Current native position in frames. */
  f64 position_seconds;      /**< Current position in seconds. */
  u64 duration_frames;       /**< Native duration in frames when known. */
  b32 has_duration;          /**< True when @c duration_frames is valid. */
  u32 sample_rate;           /**< Stream native sample rate in Hz. */
  u32 channels;              /**< Stream native channel count. */
  f32 volume;                /**< Current linear volume in [0, 1]. */
  u64 underruns;             /**< Output underrun count. */
  u64 output_latency_frames; /**< Effective output latency in output frames. */
  u64 output_measured_latency_frames; /**< Measured output latency in output
                                           frames, before the manual offset. */
  i32 output_latency_offset_frames;   /**< Manual output latency offset in
                                           output frames. */
  ham_error_t error; /**< Last decode or transport error, or null. */
} ham_player_status_t;

//
//
//

/**
 * @brief Opaque player handle.
 * @details Allocated by @ref ham_player_create in the caller's arena. The
 * decode thread and output resources are released by @ref ham_player_destroy.
 */
typedef struct ham_player ham_player_t;

//
//
//

/**
 * @brief Which backing store a @ref ham_source_t reads from.
 */
typedef enum ham_source_kind {
  HAM_SOURCE_MEMORY, /**< Caller-owned memory bytes. */
  HAM_SOURCE_PATH,   /**< File system path opened by the decoder backend. */
  HAM_SOURCE_URL,    /**< Borrowed HTTP or HTTPS URL. */
} ham_source_kind_t;

//
//
//

/**
 * @brief One input source description.
 * @details Initialize with @ref ham_source_init_memory,
 * @ref ham_source_init_path, or @ref ham_source_init_url. The referenced
 * bytes, path, URL, or headers are borrowed and must stay valid until the
 * decoder opened on this source is closed.
 */
typedef struct ham_source {
  ham_source_kind_t kind; /**< Active union member. */
  union {
    struct {
      const u8 *bytes; /**< Borrowed encoded bytes. */
      u64 size;        /**< Size of @c bytes in bytes, nonzero. */
    } memory;          /**< Memory backing store. */
    struct {
      const cstr *path; /**< Borrowed null-terminated file path. */
    } path;             /**< Path backing store. */
    struct {
      const cstr *url;     /**< Borrowed null-terminated HTTP(S) URL. */
      const cstr *headers; /**< Borrowed CRLF headers, or null. */
      u32 timeout_ms;      /**< I/O timeout in milliseconds, nonzero. */
    } url;                 /**< HTTP or HTTPS backing store. */
  } data;                  /**< Backing store selected by @c kind. */
} ham_source_t;

//
//
//

/**
 * @brief Opaque decoder handle.
 * @details Allocated by @ref ham_decoder_open from the caller's arena and
 * released by @ref ham_decoder_close; the struct fields are private to the
 * decoder backend.
 */
typedef struct ham_decoder ham_decoder_t;

//
//
//

/**
 * @brief One or more UTF-8 values for a normalized tag header.
 * @details Values are arena-owned and immutable. Multi-value tags keep their
 * source order; the values pointer is null when count is zero.
 */
typedef struct ham_tag_values {
  const cstr **values; /**< Arena-owned UTF-8 values, or null when empty. */
  u32 count;           /**< Number of values. */
} ham_tag_values_t;

//
//
//

/**
 * @brief Standard attached-picture types.
 * @details Values follow the ID3v2 and Vorbis picture type numbering.
 */
typedef enum ham_artwork_type {
  HAM_ARTWORK_OTHER,              /**< Other or unspecified picture. */
  HAM_ARTWORK_ICON_32,            /**< 32x32 file icon. */
  HAM_ARTWORK_ICON_OTHER,         /**< Other file icon. */
  HAM_ARTWORK_FRONT_COVER,        /**< Front cover. */
  HAM_ARTWORK_BACK_COVER,         /**< Back cover. */
  HAM_ARTWORK_LEAFLET,            /**< Leaflet page. */
  HAM_ARTWORK_MEDIA,              /**< Media label side. */
  HAM_ARTWORK_LEAD_ARTIST,        /**< Lead artist or performer. */
  HAM_ARTWORK_ARTIST,             /**< Artist or performer. */
  HAM_ARTWORK_CONDUCTOR,          /**< Conductor. */
  HAM_ARTWORK_BAND,               /**< Band or orchestra. */
  HAM_ARTWORK_COMPOSER,           /**< Composer. */
  HAM_ARTWORK_LYRICIST,           /**< Lyricist or text writer. */
  HAM_ARTWORK_RECORDING_LOCATION, /**< Recording location. */
  HAM_ARTWORK_DURING_RECORDING,   /**< Image during recording. */
  HAM_ARTWORK_DURING_PERFORMANCE, /**< Image during performance. */
  HAM_ARTWORK_SCREEN_CAPTURE,     /**< Video screen capture. */
  HAM_ARTWORK_BRIGHT_FISH,        /**< A bright coloured fish. */
  HAM_ARTWORK_ILLUSTRATION,       /**< Illustration. */
  HAM_ARTWORK_BAND_LOGO,          /**< Band or artist logotype. */
  HAM_ARTWORK_PUBLISHER_LOGO,     /**< Publisher or studio logotype. */
} ham_artwork_type_t;

//
//
//

/**
 * @brief One attached or provider-supplied artwork payload.
 * @details Bytes are the original encoded image; ham does not decode or
 * resize them. Entries are arena-owned and immutable, and index is their
 * zero-based order in the metadata snapshot.
 */
typedef struct ham_metadata_artwork {
  const cstr *mime;        /**< MIME hint, or null when unknown. */
  const cstr *description; /**< Picture description, or null when absent. */
  ham_artwork_type_t type; /**< Picture type, or @ref HAM_ARTWORK_OTHER. */
  u32 index;               /**< Zero-based order in the snapshot. */
  const u8 *bytes;         /**< Encoded image bytes, or null when empty. */
  u64 size;                /**< Size of bytes in bytes. */
} ham_metadata_artwork_t;

//
//
//

/**
 * @brief Normalized known tags derived from the tag map.
 * @details Pointers reference arena-owned strings and arrays in the snapshot.
 * Single-valued fields use the first value of their canonical header; list
 * fields preserve every value of their multi-value header. Numeric and
 * boolean fields are zero or false when absent or unparsable.
 */
typedef struct ham_metadata_known {
  const cstr *title;         /**< Track title. */
  const cstr *sort_title;    /**< Sort title. */
  const cstr *album;         /**< Album title. */
  const cstr *sort_album;    /**< Sort album. */
  const cstr *album_artist;  /**< Album artist. */
  const cstr **artists;      /**< Artist values, or null when empty. */
  u32 artist_count;          /**< Number of artist values. */
  const cstr **genres;       /**< Genre values, or null when empty. */
  u32 genre_count;           /**< Number of genre values. */
  const cstr **composers;    /**< Composer values, or null when empty. */
  u32 composer_count;        /**< Number of composer values. */
  const cstr **lyricists;    /**< Lyricist values, or null when empty. */
  u32 lyricist_count;        /**< Number of lyricist values. */
  u32 track_number;          /**< Track number, or zero when unknown. */
  u32 track_total;           /**< Track total, or zero when unknown. */
  u32 disc_number;           /**< Disc number, or zero when unknown. */
  u32 disc_total;            /**< Disc total, or zero when unknown. */
  const cstr *date;          /**< Date or year string. */
  const cstr *original_date; /**< Original date or year string. */
  f64 bpm;                   /**< Beats per minute when parsed. */
  b32 has_bpm;               /**< True when @c bpm was parsed. */
  b32 compilation;           /**< Compilation flag when parsed. */
  b32 has_compilation;       /**< True when @c compilation is known. */
  const cstr *comment;       /**< Comment text. */
  const cstr *lyrics;        /**< Lyrics text. */
  const cstr *label;         /**< Record label. */
  const cstr *copyright;     /**< Copyright notice. */
  const cstr *isrc;          /**< ISRC code. */
  const cstr *encoder;       /**< Encoder name. */
  const cstr *grouping;      /**< Grouping text. */
  const cstr *musicbrainz_recording_id; /**< MusicBrainz recording ID. */
  const cstr *musicbrainz_release_id;   /**< MusicBrainz release ID. */
  const cstr
      *musicbrainz_release_group_id; /**< MusicBrainz release group ID. */
  const cstr *musicbrainz_artist_id; /**< MusicBrainz artist ID. */
  const cstr *musicbrainz_work_id;   /**< MusicBrainz work ID. */
} ham_metadata_known_t;

//
//
//

/**
 * @brief Technical fields recorded when a source was probed.
 */
typedef struct ham_metadata_technical {
  const cstr *codec;     /**< Codec name, or null when unknown. */
  const cstr *container; /**< Container or format name, or null when unknown. */
  u32 sample_rate;       /**< Native sample rate in Hz. */
  u32 channels;          /**< Native channel count. */
  u32 bits_per_sample;   /**< Bit depth, or zero when unknown. */
  u32 bit_rate;          /**< Bits per second, or zero when unknown. */
  u64 duration_frames;   /**< Duration in native frames when known. */
  b32 has_duration;      /**< True when @c duration_frames is known. */
  b32 seekable;          /**< True when the source supports seeking. */
} ham_metadata_technical_t;

//
//
//

/**
 * @brief Immutable metadata and artwork snapshot for one source.
 * @details @c tags maps normalized lowercase header names to multi-value
 * lists; common aliases such as albumartist and tracknumber are canonicalized
 * in memory without modifying the source. @c known is normalized from the
 * map. The snapshot owns its strings, arrays, and artwork bytes in an arena;
 * missing tags and artwork are normal empty fields. @c truncated is true when
 * a cap or malformed entry caused metadata to be omitted.
 */
typedef struct ham_metadata {
  stringmap_t *tags; /**< Normalized header map to @ref ham_tag_values_t. */
  ham_metadata_known_t known;         /**< Normalized known tags. */
  ham_metadata_technical_t technical; /**< Technical stream fields. */
  ham_metadata_artwork_t *artwork;    /**< Artwork array, or null when empty. */
  u32 artwork_count;                  /**< Number of artwork entries. */
  b32 truncated; /**< True when metadata was capped or omitted. */
} ham_metadata_t;

//
//
//

/**
 * @brief One batch probe result.
 * @details On failure @c ok is false, @c error holds the reason, and
 * @c metadata is zeroed. On success @c ok is true and @c metadata is filled.
 */
typedef struct ham_metadata_result {
  b32 ok;                  /**< True when this item probed successfully. */
  ham_metadata_t metadata; /**< Metadata snapshot for this item. */
  ham_error_t error;       /**< Per-item error, or null on success. */
} ham_metadata_result_t;

#endif // !HAM_TYPES_H
