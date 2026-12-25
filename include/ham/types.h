#ifndef HAM_TYPES_H
#define HAM_TYPES_H

/**
 * @file types.h
 * @brief Shared ham types, limits, and public value structures.
 */

/***********************************/

#include <htils/basictypes.h>

/***********************************/

/** Largest channel count ham accepts from a stream or device. */
#define HAM_MAX_CHANNELS 32u

/** Largest sample rate in Hz ham accepts from a stream or device. */
#define HAM_MAX_SAMPLE_RATE 384000u

/** Largest frame count one @ref ham_decoder_read call may request. */
#define HAM_MAX_FRAMES_PER_READ 65536u

/** Size in bytes of a codec name in @ref ham_stream_info_t. */
#define HAM_CODEC_NAME_MAX 32u

/** Size in bytes of a channel layout name in @ref ham_stream_info_t. */
#define HAM_CHANNEL_LAYOUT_MAX 32u

/** Largest URL string in bytes, including the null terminator. */
#define HAM_SOURCE_URL_MAX 8192u

/** Largest custom header string in bytes, including the null terminator. */
#define HAM_SOURCE_HEADERS_MAX 4096u

//
//
//

/**
 * @brief Last error message from a ham call.
 *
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
 * @brief Interleaved 32-bit float PCM.
 *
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
 *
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
 * @brief Polled snapshot of an output's state and counters.
 */
typedef struct ham_output_stats {
  u32 sample_rate;   /**< Output sample rate in Hz. */
  u32 channels;      /**< Output channel count. */
  u32 queued_frames; /**< Frames waiting in the ring buffer. */
  u64 frames_played; /**< Real PCM frames pulled from the ring. */
  u64 underruns;     /**< Pulls that had to fill silence. */
} ham_output_stats_t;

//
//
//

/**
 * @brief Opaque PipeWire output handle.
 *
 * @details Allocated by @ref ham_output_open from the caller's arena and
 * released by @ref ham_output_close; internal ring and backend state stay
 * private to the output backend.
 */
typedef struct ham_output ham_output_t;

//
//
//

/**
 * @brief Configuration for @ref ham_player_create.
 *
 * @details The output format must be nonzero and within the caps in this
 * header. When @c output is null the player opens and owns a PipeWire output
 * with this format; when non-null the player borrows the caller's open output
 * and pushes to it, leaving device start and stop to the caller.
 */
typedef struct ham_player_config {
  ham_output_format_t format; /**< Requested sample rate and channels. */
  ham_output_t *output;       /**< Optional borrowed output, or null. */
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
 *
 * @details @c position_frames and @c duration_frames are in the stream's
 * native sample-rate frames. @c position_seconds is derived from the native
 * sample rate. Underruns come from the output backend and include silence
 * pulled while the output ring was empty.
 */
typedef struct ham_player_status {
  ham_player_state_t state; /**< Current transport state. */
  u64 position_frames;      /**< Current native position in frames. */
  f64 position_seconds;     /**< Current position in seconds. */
  u64 duration_frames;      /**< Native duration in frames when known. */
  b32 has_duration;         /**< True when @c duration_frames is valid. */
  u32 sample_rate;          /**< Stream native sample rate in Hz. */
  u32 channels;             /**< Stream native channel count. */
  f32 volume;               /**< Current linear volume in [0, 1]. */
  u64 underruns;            /**< Output underrun count. */
  ham_error_t error;        /**< Last decode or transport error, or null. */
} ham_player_status_t;

//
//
//

/**
 * @brief Opaque player handle.
 *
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
 *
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
 *
 * @details Allocated by @ref ham_decoder_open from the caller's arena and
 * released by @ref ham_decoder_close; the struct fields are private to the
 * decoder backend.
 */
typedef struct ham_decoder ham_decoder_t;

#endif // !HAM_TYPES_H
