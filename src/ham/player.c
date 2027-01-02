/***********************************/

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include <htils/arena.h>
#include <htils/atomic_types.h>
#include <htils/basictypes.h>
#include <htils/thread.h>

#include <ham/decode.h>
#include <ham/error.h>
#include <ham/output.h>
#include <ham/player.h>
#include <ham/processing.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

#define HAM_PLAYER_CHUNK_FRAMES 2048u
#define HAM_PLAYER_CMD_CAPACITY 16u
#define HAM_PLAYER_HALF_PI 1.5707963267948966f

/** @brief Commands queued from the control thread to the decode worker. */
typedef enum player_cmd_kind {
  HAM_PLAYER_CMD_PLAY = 0, /**< Start or resume playback. */
  HAM_PLAYER_CMD_PAUSE,    /**< Flush, rewind, and hold the position. */
  HAM_PLAYER_CMD_STOP,     /**< Flush and reset to frame zero. */
  HAM_PLAYER_CMD_SEEK,     /**< Flush and seek to a native frame. */
} player_cmd_kind_t;

//
//
//

/** @brief One queued transport command. */
typedef struct player_cmd {
  player_cmd_kind_t kind; /**< Command kind. */
  u64 frame;              /**< Seek target for @ref HAM_PLAYER_CMD_SEEK. */
} player_cmd_t;

//
//
//

/** @brief One decoded track slot owned by the player. */
typedef struct player_track {
  arena_t *arena;              /**< Arena owning this track's resources. */
  ham_decoder_t *decoder;      /**< Open decoder, or null when empty. */
  ham_stream_info_t info;      /**< Stream parameters of @c decoder. */
  ham_metadata_t metadata;     /**< Snapshot of the track. */
  ham_processing_t processing; /**< Resolved stage gains for the track. */
  f32 *chunk;                  /**< Preallocated interleaved PCM scratch. */
  u32 chunk_capacity;          /**< Frames in @c chunk. */
  f32 *tail;                   /**< Buffered last cross-fade frames, or null. */
  u32 tail_capacity;           /**< Frames in @c tail. */
  u32 tail_frames;             /**< Frames currently buffered in @c tail. */
  ham_source_t source;         /**< Borrowed source description. */
  u64 generation;              /**< Pending-source generation, or zero. */
  b32 has_source;              /**< True when @c source is recorded. */
  b32 loaded;                  /**< True when the slot holds a track. */
} player_track_t;

//
//
//

/** @brief Private player state behind @ref ham_player_t. */
struct ham_player {
  arena_t *arena;             /**< Caller arena owning the handle. */
  ham_output_t *output;       /**< Owned or borrowed output backend. */
  b32 owns_output;            /**< True when destroy closes @c output. */
  b32 owns_tap;               /**< True when destroy detaches player tap. */
  b32 output_started;         /**< True once owned output started. */
  ham_output_format_t format; /**< Output sample rate and channels. */
  ham_processing_config_t processing_cfg; /**< Requested processing. */
  u32 crossfade_frames; /**< Cross-fade overlap in output frames, or zero. */

  player_track_t tracks[2]; /**< Audible, decoding, and preloaded slots. */
  u32 audible;              /**< Slot reported and controlled by transport. */
  u32 decode;               /**< Slot the worker decodes from. */
  b32 transition;           /**< True while next audio waits past boundary. */
  u64 transition_boundary;  /**< Played frames where @c decode becomes audible.
                             */

  ham_source_t pending_source; /**< Borrowed source waiting to be preloaded. */
  u64 source_generation;  /**< Invalidates stale pending and preload work. */
  b32 has_pending;        /**< True when @c pending_source waits to load. */
  b32 preload_loading;    /**< True while worker opens a pending source. */
  const cstr *next_error; /**< Stored next-open error, or null. */

  htils_mutex_t mutex;      /**< Guards state, slots, anchors, command queue. */
  htils_cond_t cond;        /**< Wakes the decode worker. */
  htils_mutex_t push_mutex; /**< Serializes push and flush on the output. */
  htils_mutex_t out_mutex;  /**< Serializes output control and stream state. */
  b32 mutex_init;           /**< True when @c mutex was initialized. */
  b32 cond_init;            /**< True when @c cond was initialized. */
  b32 push_init;            /**< True when @c push_mutex was initialized. */
  b32 out_mutex_init;       /**< True when @c out_mutex was initialized. */

  htils_thread_t thread; /**< Decode and transport worker. */
  b32 thread_started;    /**< True while @c thread can be joined. */
  b32 stop_worker;       /**< True when the worker must exit. */

  player_cmd_t cmds[HAM_PLAYER_CMD_CAPACITY]; /**< Command ring storage. */
  u64 cmd_head; /**< Monotonic next command to pop. */
  u64 cmd_tail; /**< Monotonic next command slot to push. */

  ham_player_state_t state; /**< Current transport state. */
  u64 anchor_source;        /**< Native source frame at last anchor. */
  u64 anchor_played;        /**< Output played count at last anchor. */
  ham_error_t error;        /**< Last decode or transport error. */
  atomic_f32 volume; /**< Linear gain reported and delegated to output. */
};

//
//
//

/**
 * @brief Sleep briefly between output-ring retries or worker polls.
 */
static void player_sleep(void) {
#ifdef _WIN32
  Sleep(1);
#else
  struct timespec ts = {0, 1000000L};
  nanosleep(&ts, null);
#endif
}

//
//
//

/**
 * @brief Scale a consumed output frame delta into native stream frames.
 *
 * @param delta Output-rate frames consumed.
 * @param stream_rate Native stream sample rate in Hz.
 * @param output_rate Output sample rate in Hz.
 *
 * @return Native frame delta, saturating on overflow.
 */
static u64 player_scale_frames(u64 delta, u32 stream_rate, u32 output_rate) {
  if (delta == 0 || stream_rate == output_rate)
    return delta;
  if (output_rate == 0)
    return 0;

  u64 whole = delta / output_rate;
  u64 rest = delta % output_rate;
  if (whole > UINT64_MAX / stream_rate)
    return UINT64_MAX;

  return whole * stream_rate + (rest * (u64)stream_rate) / (u64)output_rate;
}

//
//
//

/**
 * @brief Compute a capped native position from an anchor and output count.
 *
 * @param anchor_source Native source frame at the anchor.
 * @param anchor_played Output played count at the anchor.
 * @param played_now Current output played count.
 * @param info Stream parameters with native rate and duration.
 * @param format Output format with the output rate.
 *
 * @return Native frame position, capped to a known duration.
 */
static u64 player_position_from(u64 anchor_source, u64 anchor_played,
                                u64 played_now, const ham_stream_info_t *info,
                                const ham_output_format_t *format) {
  u64 delta = played_now > anchor_played ? played_now - anchor_played : 0;
  u64 scaled =
      player_scale_frames(delta, info->sample_rate, format->sample_rate);
  u64 position = anchor_source;
  if (position > UINT64_MAX - scaled)
    position = UINT64_MAX;
  else
    position += scaled;

  if (info->has_duration && position > info->duration_frames)
    position = info->duration_frames;

  return position;
}

//
//
//

/**
 * @brief Release one track slot's decoder and arena.
 *
 * @param track The slot to release, zeroed afterward.
 */
static void player_track_release(player_track_t *track) {
  if (!track)
    return;

  if (track->decoder) {
    ham_decoder_close(track->decoder);
    track->decoder = null;
  }

  if (track->arena) {
    arena_free(track->arena);
    track->arena = null;
  }

  *track = (player_track_t){0};
}

//
//
//

/**
 * @brief Open one source into a zeroed track slot.
 *
 * @param track Destination slot, zeroed on failure.
 * @param source Initialized source description.
 * @param processing_cfg Requested processing configuration.
 * @param output_rate Player output sample rate in Hz.
 * @param crossfade_frames Cross-fade overlap in output frames, or zero.
 * @param err Optional error string, or null.
 *
 * @return True when the track opened and its chunk buffer was allocated.
 */
static b32 player_track_load(player_track_t *track, const ham_source_t *source,
                             const ham_processing_config_t *processing_cfg,
                             u32 output_rate, u32 crossfade_frames,
                             ham_error_t *err) {
  *track = (player_track_t){0};
  arena_t *arena = arena_new(MiB(64), MiB(1));
  if (!arena) {
    ham_error_set(err, "failed to allocate track arena");
    return false;
  }

  ham_decoder_t *decoder = null;
  if (!ham_decoder_open(&decoder, arena, source, err)) {
    arena_free(arena);
    return false;
  }

  ham_stream_info_t info = {0};
  if (!ham_decoder_info(decoder, &info)) {
    ham_decoder_close(decoder);
    arena_free(arena);
    ham_error_set(err, "failed to read stream information");
    return false;
  }

  ham_metadata_t metadata = {0};
  if (!ham_decoder_metadata(decoder, &metadata)) {
    ham_decoder_close(decoder);
    arena_free(arena);
    ham_error_set(err, "failed to read metadata");
    return false;
  }

  ham_processing_t processing = {0};
  if (!ham_processing_resolve(&processing, processing_cfg, &metadata, err)) {
    ham_decoder_close(decoder);
    arena_free(arena);
    return false;
  }

  f32 *chunk = arena_alloc(arena, f32,
                           (u64)HAM_PLAYER_CHUNK_FRAMES * (u64)info.channels);
  if (!chunk) {
    ham_decoder_close(decoder);
    arena_free(arena);
    ham_error_set(err, "failed to allocate player chunk buffer");
    return false;
  }

  u32 fade_frames = 0;
  if (crossfade_frames > 0u) {
    if (output_rate == 0u) {
      ham_decoder_close(decoder);
      arena_free(arena);
      ham_error_set(err, "player output sample rate is invalid");
      return false;
    }

    u64 scaled =
        (u64)crossfade_frames * (u64)info.sample_rate / (u64)output_rate;
    if (scaled > (u64)HAM_MAX_CROSSFADE_FRAMES) {
      ham_decoder_close(decoder);
      arena_free(arena);
      ham_error_set(err, "cross-fade frames exceed the stream limit");
      return false;
    }

    fade_frames = (u32)scaled;
  }

  f32 *tail = null;
  if (fade_frames > 0u) {
    tail = arena_alloc(arena, f32, (u64)fade_frames * (u64)info.channels);
    if (!tail) {
      ham_decoder_close(decoder);
      arena_free(arena);
      ham_error_set(err, "failed to allocate cross-fade buffer");
      return false;
    }
  }

  track->arena = arena;
  track->decoder = decoder;
  track->info = info;
  track->metadata = metadata;
  track->processing = processing;
  track->chunk = chunk;
  track->chunk_capacity = HAM_PLAYER_CHUNK_FRAMES;
  track->tail = tail;
  track->tail_capacity = fade_frames;
  track->tail_frames = 0u;
  track->source = *source;
  track->has_source = true;
  track->loaded = true;
  return true;
}

//
//
//

/**
 * @brief Check whether a command, exit, or state change interrupts work.
 *
 * @param p The player to inspect.
 *
 * @return True when playback should stop its current step.
 */
static b32 player_should_abort(ham_player_t *p) {
  htils_mutex_lock(&p->mutex);
  b32 abort = p->stop_worker || p->cmd_head != p->cmd_tail ||
              p->state != HAM_PLAYER_PLAYING;
  htils_mutex_unlock(&p->mutex);
  return abort;
}

//
//
//

/**
 * @brief Pause or resume the output stream under the control lock.
 *
 * @param p The player owning the output.
 * @param paused True to pause the output stream, false to resume it.
 */
static void player_output_set_paused(ham_player_t *p, b32 paused) {
  htils_mutex_lock(&p->out_mutex);
  (void)ham_output_set_paused(p->output, paused, null);
  htils_mutex_unlock(&p->out_mutex);
}

//
//
//

/**
 * @brief Record an asynchronous worker error and enter the error state.
 *
 * @param p The player that failed.
 * @param message Static ASCII error text, or null.
 */
static void player_fail(ham_player_t *p, const cstr *message) {
  htils_mutex_lock(&p->mutex);
  ham_error_set(&p->error, message ? message : "player error");
  p->state = HAM_PLAYER_ERROR;
  htils_mutex_unlock(&p->mutex);
  player_output_set_paused(p, true);
}

//
//
//

/**
 * @brief Push one PCM block, retrying while the output ring is full.
 *
 * @param p The owning player.
 * @param samples Interleaved f32 PCM.
 * @param frames Frame count.
 * @param channels Channel count.
 * @param sample_rate Native sample rate in Hz.
 *
 * @return 1 when pushed, 0 when aborted, or -1 on error after failing @p p.
 */
static i32 player_push_block(ham_player_t *p, const f32 *samples, u32 frames,
                             u32 channels, u32 sample_rate) {
  u32 offset = 0u;
  while (offset < frames) {
    u32 chunk = frames - offset;
    if (chunk > HAM_PLAYER_CHUNK_FRAMES)
      chunk = HAM_PLAYER_CHUNK_FRAMES;

    ham_pcm_t pcm = {
        .samples = (f32 *)(samples + (size_t)offset * channels),
        .frames = chunk,
        .channels = channels,
        .sample_rate = sample_rate,
    };

    for (;;) {
      if (player_should_abort(p))
        return 0;

      htils_mutex_lock(&p->push_mutex);
      if (player_should_abort(p)) {
        htils_mutex_unlock(&p->push_mutex);
        return 0;
      }

      ham_error_t push_err = {0};
      i32 pushed = ham_output_push(p->output, &pcm, &push_err);
      htils_mutex_unlock(&p->push_mutex);

      if (pushed < 0) {
        player_fail(p, push_err.message);
        return -1;
      }

      if (pushed == (i32)chunk)
        break;

      player_sleep();
    }

    offset += chunk;
  }
  return 1;
}

//
//
//

/**
 * @brief Buffer the tail of one track and push everything before it.
 *
 * @param p The owning player.
 * @param track The decoding track.
 * @param samples Processed interleaved f32 PCM.
 * @param frames Frame count.
 * @param channels Channel count.
 * @param sample_rate Native sample rate in Hz.
 *
 * @return 1 when accepted, 0 when aborted, or -1 on error.
 */
static i32 player_track_offer(ham_player_t *p, player_track_t *track,
                              const f32 *samples, u32 frames, u32 channels,
                              u32 sample_rate) {
  if (!track->tail || track->tail_capacity == 0u)
    return player_push_block(p, samples, frames, channels, sample_rate);

  u64 total = (u64)track->tail_frames + (u64)frames;
  u32 capacity = track->tail_capacity;
  if (total <= capacity) {
    memcpy(track->tail + (size_t)track->tail_frames * channels, samples,
           (size_t)frames * channels * sizeof(f32));
    track->tail_frames += frames;
    return 1;
  }

  u32 excess = (u32)(total - capacity);
  if (excess <= track->tail_frames) {
    i32 res = player_push_block(p, track->tail, excess, channels, sample_rate);
    if (res <= 0)
      return res;

    u32 remain = track->tail_frames - excess;
    if (remain > 0u)
      memmove(track->tail, track->tail + (size_t)excess * channels,
              (size_t)remain * channels * sizeof(f32));

    track->tail_frames = remain;
    memcpy(track->tail + (size_t)remain * channels, samples,
           (size_t)frames * channels * sizeof(f32));
    track->tail_frames += frames;
    return 1;
  }

  u32 old_tail = track->tail_frames;
  if (old_tail > 0u) {
    i32 res =
        player_push_block(p, track->tail, old_tail, channels, sample_rate);
    if (res <= 0)
      return res;

    track->tail_frames = 0u;
  }

  u32 from_chunk = excess - old_tail;
  if (from_chunk > 0u) {
    i32 res = player_push_block(p, samples, from_chunk, channels, sample_rate);
    if (res <= 0)
      return res;
  }

  u32 remain = frames - from_chunk;
  if (remain > 0u)
    memcpy(track->tail, samples + (size_t)from_chunk * channels,
           (size_t)remain * channels * sizeof(f32));

  track->tail_frames = remain;
  return 1;
}

//
//
//

/**
 * @brief Push any buffered tail frames of one track.
 *
 * @param p The owning player.
 * @param track The track whose tail is flushed.
 *
 * @return 1 when flushed or empty, 0 when aborted, or -1 on error.
 */
static i32 player_track_flush_tail(ham_player_t *p, player_track_t *track) {
  if (!track || track->tail_frames == 0u)
    return 1;

  u32 frames = track->tail_frames;
  track->tail_frames = 0u;
  return player_push_block(p, track->tail, frames, track->info.channels,
                           track->info.sample_rate);
}

//
//
//

/**
 * @brief Flush queued output PCM under the push serialization lock.
 *
 * @param p The player whose output is flushed.
 */
static void player_flush_output(ham_player_t *p) {
  htils_mutex_lock(&p->push_mutex);
  ham_output_flush(p->output);
  htils_mutex_unlock(&p->push_mutex);

  htils_mutex_lock(&p->mutex);
  ham_output_tap_clear(p->output);
  htils_mutex_unlock(&p->mutex);
}

//
//
//

/**
 * @brief Promote the decoding slot to audible once its boundary is consumed.
 *
 * @param p The player to update.
 */
static void player_refresh_audible(ham_player_t *p) {
  ham_output_stats_t stats = {0};
  if (!ham_output_stats(p->output, &stats))
    return;

  player_track_t old = {0};
  b32 release = false;
  htils_mutex_lock(&p->mutex);
  if (p->transition && stats.frames_played >= p->transition_boundary) {
    u32 old_index = p->audible;
    u64 boundary = p->transition_boundary;
    old = p->tracks[old_index];
    p->tracks[old_index] = (player_track_t){0};
    p->audible = p->decode;
    p->transition = false;
    p->transition_boundary = 0;
    p->anchor_source = 0;
    p->anchor_played = boundary;
    release = old.loaded;
  }
  htils_mutex_unlock(&p->mutex);

  if (release)
    player_track_release(&old);
}

//
//
//

/**
 * @brief Read the current native position of the audible track.
 *
 * @param p The player to inspect.
 *
 * @return Current native frame position.
 */
static u64 player_current_position(ham_player_t *p) {
  player_refresh_audible(p);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  htils_mutex_lock(&p->mutex);
  u64 anchor_source = p->anchor_source;
  u64 anchor_played = p->anchor_played;
  ham_stream_info_t info = p->tracks[p->audible].info;
  ham_output_format_t format = p->format;
  htils_mutex_unlock(&p->mutex);

  return player_position_from(anchor_source, anchor_played, stats.frames_played,
                              &info, &format);
}

//
//
//

/**
 * @brief Check whether the worker has pending preload or cleanup work.
 *
 * @param p The player to inspect; @c p->mutex must be held.
 *
 * @return True when the worker should run a preload step.
 */
static b32 player_preload_needed_locked(const ham_player_t *p) {
  if (!p->thread_started || p->stop_worker || !p->tracks[p->audible].loaded)
    return false;

  if (p->transition)
    return false;

  u32 free_slot = 1u - p->audible;
  if (p->tracks[free_slot].loaded)
    return p->tracks[free_slot].generation != p->source_generation;

  return p->has_pending;
}

//
//
//

/**
 * @brief Report whether a source has a usable initialized shape.
 *
 * @param source The source to validate.
 *
 * @return True when the kind and required fields are present.
 */
static b32 player_source_valid(const ham_source_t *source) {
  if (!source)
    return false;

  switch (source->kind) {
  case HAM_SOURCE_MEMORY:
    return source->data.memory.bytes && source->data.memory.size > 0;

  case HAM_SOURCE_PATH:
    return source->data.path.path && source->data.path.path[0] != '\0';

  case HAM_SOURCE_URL:
    return source->data.url.url && source->data.url.timeout_ms > 0;

  default:
    return false;
  }
}

//
//
//

/**
 * @brief Preload or clean up the pending next-track slot on the worker.
 *
 * @param p The player to advance.
 *
 * @return True when this call did work that should be followed by another
 * worker iteration.
 */
static b32 player_preload_step(ham_player_t *p) {
  player_track_t stale = {0};
  b32 release_stale = false;
  ham_source_t source = {0};
  u64 generation = 0;
  b32 load = false;
  u32 free_slot = 0;

  htils_mutex_lock(&p->mutex);
  if (!p->thread_started || p->stop_worker || !p->tracks[p->audible].loaded ||
      p->transition) {
    htils_mutex_unlock(&p->mutex);
    return false;
  }

  free_slot = 1u - p->audible;
  if (p->tracks[free_slot].loaded &&
      p->tracks[free_slot].generation != p->source_generation) {
    stale = p->tracks[free_slot];
    p->tracks[free_slot] = (player_track_t){0};
    release_stale = true;
  } else if (!p->tracks[free_slot].loaded && p->has_pending) {
    source = p->pending_source;
    generation = p->source_generation;
    p->has_pending = false;
    p->preload_loading = true;
    load = true;
  }

  htils_mutex_unlock(&p->mutex);
  if (release_stale) {
    player_track_release(&stale);
    return true;
  }

  if (!load)
    return false;

  player_track_t loaded = {0};
  ham_error_t err = {0};
  b32 ok = player_track_load(&loaded, &source, &p->processing_cfg,
                             p->format.sample_rate, p->crossfade_frames, &err);

  htils_mutex_lock(&p->mutex);
  p->preload_loading = false;
  b32 accept = generation == p->source_generation && !p->stop_worker &&
               !p->transition && !p->tracks[free_slot].loaded;
  if (accept) {
    if (ok) {
      loaded.generation = generation;
      p->tracks[free_slot] = loaded;
      p->next_error = null;
    } else
      p->next_error = err.message ? err.message : "failed to open next track";
  }

  htils_mutex_unlock(&p->mutex);
  if (!accept || !ok)
    player_track_release(&loaded);

  return true;
}

//
//
//

/**
 * @brief Promote a preloaded next slot into decoding behind the audible track.
 *
 * @param p The player to advance.
 * @param handed Receives true when a handoff was queued.
 *
 * @return False only on an output-state read failure; check @p handed for an
 * available preloaded next track.
 */
static b32 player_handoff(ham_player_t *p, b32 *handed) {
  *handed = false;
  ham_output_stats_t stats = {0};
  if (!ham_output_stats(p->output, &stats))
    return false;

  htils_mutex_lock(&p->mutex);
  if (p->stop_worker || p->state != HAM_PLAYER_PLAYING ||
      p->cmd_head != p->cmd_tail || p->transition || p->has_pending ||
      p->preload_loading || p->next_error) {
    htils_mutex_unlock(&p->mutex);
    return true;
  }

  u32 free_slot = 1u - p->audible;
  if (!p->tracks[free_slot].loaded ||
      p->tracks[free_slot].generation != p->source_generation) {
    htils_mutex_unlock(&p->mutex);
    return true;
  }

  u64 boundary = (u64)stats.queued_frames;
  if (stats.frames_played > UINT64_MAX - boundary)
    boundary = UINT64_MAX;
  else
    boundary += stats.frames_played;

  p->tracks[free_slot].generation = 0;
  p->decode = free_slot;
  p->transition = true;
  p->transition_boundary = boundary;
  *handed = true;
  htils_mutex_unlock(&p->mutex);
  return true;
}

//
//
//

/**
 * @brief Return an already-started handoff to a pending next source.
 *
 * @param p The player whose active handoff is reverted.
 */
static void player_revert_transition(ham_player_t *p) {
  player_track_t discarded = {0};
  htils_mutex_lock(&p->mutex);
  if (!p->transition || p->decode == p->audible) {
    htils_mutex_unlock(&p->mutex);
    return;
  }

  u32 next_slot = p->decode;
  discarded = p->tracks[next_slot];
  p->tracks[next_slot] = (player_track_t){0};
  p->tracks[p->audible].tail_frames = 0u;
  p->decode = p->audible;
  p->transition = false;
  p->transition_boundary = 0;
  p->has_pending = false;
  p->next_error = null;
  if (discarded.has_source) {
    p->pending_source = discarded.source;
    p->has_pending = true;
    p->source_generation++;
  }

  htils_mutex_unlock(&p->mutex);
  if (discarded.loaded)
    player_track_release(&discarded);
}

//
//
//

/**
 * @brief Handle a play command on the worker.
 *
 * @param p The player to start or resume.
 */
static void player_handle_play(ham_player_t *p) {
  player_output_set_paused(p, false);
  htils_mutex_lock(&p->mutex);
  if (p->state == HAM_PLAYER_STOPPED || p->state == HAM_PLAYER_PAUSED) {
    p->state = HAM_PLAYER_PLAYING;
    ham_error_clear(&p->error);
  }

  htils_mutex_unlock(&p->mutex);
}

//
//
//

/**
 * @brief Handle a pause command by flushing and rewinding the audible track.
 *
 * @param p The player to pause.
 */
static void player_handle_pause(ham_player_t *p) {
  player_refresh_audible(p);
  if (p->transition)
    player_revert_transition(p);

  player_flush_output(p);
  player_output_set_paused(p, true);
  u64 position = player_current_position(p);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  ham_decoder_t *decoder = null;
  htils_mutex_lock(&p->mutex);
  decoder = p->tracks[p->audible].decoder;
  htils_mutex_unlock(&p->mutex);

  u64 actual = position;
  ham_error_t err = {0};
  if (!decoder || !ham_decoder_seek(decoder, position, &actual, &err)) {
    player_fail(p, err.message ? err.message : "failed to rewind track");
    return;
  }

  htils_mutex_lock(&p->mutex);
  p->anchor_source = actual;
  p->anchor_played = stats.frames_played;
  p->tracks[p->audible].tail_frames = 0u;
  p->state = HAM_PLAYER_PAUSED;
  ham_error_clear(&p->error);
  htils_mutex_unlock(&p->mutex);
}

//
//
//

/**
 * @brief Handle a stop command by flushing and rewinding to frame zero.
 *
 * @param p The player to stop.
 */
static void player_handle_stop(ham_player_t *p) {
  player_refresh_audible(p);
  if (p->transition)
    player_revert_transition(p);

  player_flush_output(p);
  player_output_set_paused(p, true);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  ham_decoder_t *decoder = null;
  htils_mutex_lock(&p->mutex);
  decoder = p->tracks[p->audible].decoder;
  htils_mutex_unlock(&p->mutex);

  u64 actual = 0;
  ham_error_t err = {0};
  if (!decoder || !ham_decoder_seek(decoder, 0, &actual, &err)) {
    player_fail(p, err.message ? err.message : "failed to rewind track");
    return;
  }

  htils_mutex_lock(&p->mutex);
  p->anchor_source = actual;
  p->anchor_played = stats.frames_played;
  p->tracks[p->audible].tail_frames = 0u;
  p->state = HAM_PLAYER_STOPPED;
  ham_error_clear(&p->error);
  htils_mutex_unlock(&p->mutex);
}

//
//
//

/**
 * @brief Handle a seek command on the worker.
 *
 * @param p The player to seek.
 * @param frame Native target frame of the audible track.
 */
static void player_handle_seek(ham_player_t *p, u64 frame) {
  player_refresh_audible(p);
  if (p->transition)
    player_revert_transition(p);

  player_flush_output(p);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  ham_decoder_t *decoder = null;
  htils_mutex_lock(&p->mutex);
  decoder = p->tracks[p->audible].decoder;
  htils_mutex_unlock(&p->mutex);

  u64 actual = frame;
  ham_error_t err = {0};
  if (!decoder || !ham_decoder_seek(decoder, frame, &actual, &err)) {
    player_fail(p, err.message ? err.message : "failed to seek track");
    return;
  }

  htils_mutex_lock(&p->mutex);
  p->anchor_source = actual;
  p->anchor_played = stats.frames_played;
  p->tracks[p->audible].tail_frames = 0u;
  if (p->state == HAM_PLAYER_ENDED || p->state == HAM_PLAYER_ERROR)
    p->state = HAM_PLAYER_PAUSED;

  ham_error_clear(&p->error);
  htils_mutex_unlock(&p->mutex);
}

//
//
//

/**
 * @brief Apply one queued transport command on the worker.
 *
 * @param p The player to update.
 * @param cmd The command to execute.
 */
static void player_handle_command(ham_player_t *p, const player_cmd_t *cmd) {
  switch (cmd->kind) {
  case HAM_PLAYER_CMD_PLAY:
    player_handle_play(p);
    break;

  case HAM_PLAYER_CMD_PAUSE:
    player_handle_pause(p);
    break;

  case HAM_PLAYER_CMD_STOP:
    player_handle_stop(p);
    break;

  case HAM_PLAYER_CMD_SEEK:
    player_handle_seek(p, cmd->frame);
    break;
  }
}

//
//
//

/**
 * @brief Mix the buffered tail of the audible track with the next head.
 *
 * @param p The player to advance.
 * @param handled Receives true when the next track was promoted or aborted.
 *
 * @return False on an output or decode error after failing @p p.
 */
static b32 player_crossfade_handoff(ham_player_t *p, b32 *handled) {
  *handled = false;
  u32 aud = 0;
  u32 next = 0;
  u32 fade = 0;

  htils_mutex_lock(&p->mutex);
  if (p->stop_worker || p->state != HAM_PLAYER_PLAYING ||
      p->cmd_head != p->cmd_tail || p->transition || p->has_pending ||
      p->preload_loading || p->next_error) {
    htils_mutex_unlock(&p->mutex);
    return true;
  }

  aud = p->audible;
  next = 1u - aud;
  if (!p->tracks[next].loaded ||
      p->tracks[next].generation != p->source_generation ||
      p->tracks[aud].tail_capacity == 0u || p->tracks[aud].tail_frames == 0u ||
      p->tracks[next].tail == null ||
      p->tracks[next].tail_capacity < p->tracks[aud].tail_frames ||
      p->tracks[next].info.sample_rate != p->tracks[aud].info.sample_rate ||
      p->tracks[next].info.channels != p->tracks[aud].info.channels) {
    htils_mutex_unlock(&p->mutex);
    return true;
  }

  fade = p->tracks[aud].tail_frames;
  p->tracks[next].generation = 0;
  p->decode = next;
  p->transition = true;
  p->transition_boundary = UINT64_MAX;
  htils_mutex_unlock(&p->mutex);

  player_track_t *cur = &p->tracks[aud];
  player_track_t *nxt = &p->tracks[next];
  u32 channels = cur->info.channels;
  u32 rate = cur->info.sample_rate;
  u32 got = 0;
  ham_error_t err = {0};
  while (got < fade) {
    if (player_should_abort(p)) {
      *handled = true;
      return true;
    }

    u32 want = fade - got;
    if (want > HAM_MAX_FRAMES_PER_READ)
      want = HAM_MAX_FRAMES_PER_READ;

    i32 read = ham_decoder_read(nxt->decoder,
                                nxt->tail + (size_t)got * channels, want, &err);
    if (read < 0) {
      player_fail(p, err.message ? err.message : "failed to read next track");
      return false;
    }

    if (read == 0)
      break;

    got += (u32)read;
  }

  if (got > 0u)
    ham_processing_apply(&nxt->processing, nxt->tail, got, channels);

  u32 overlap = got;
  u32 prefix = fade - overlap;
  if (prefix > 0u) {
    i32 res = player_push_block(p, cur->tail, prefix, channels, rate);
    if (res < 0)
      return false;
    if (res == 0) {
      *handled = true;
      return true;
    }
  }

  ham_output_stats_t stats = {0};
  if (!ham_output_stats(p->output, &stats)) {
    player_fail(p, "failed to read output state");
    return false;
  }

  u64 boundary = (u64)stats.queued_frames;
  if (stats.frames_played > UINT64_MAX - boundary)
    boundary = UINT64_MAX;
  else
    boundary += stats.frames_played;

  if (overlap > 0u) {
    for (u32 i = overlap; i > 0u; i--) {
      u32 idx = i - 1u;
      f32 t = overlap > 1u ? (f32)idx / (f32)(overlap - 1u) : 0.5f;
      f32 out_gain = cosf(t * HAM_PLAYER_HALF_PI);
      f32 in_gain = sinf(t * HAM_PLAYER_HALF_PI);
      const f32 *out_frame = cur->tail + (size_t)(prefix + idx) * channels;
      const f32 *in_frame = nxt->tail + (size_t)idx * channels;
      f32 *dst = nxt->tail + (size_t)(prefix + idx) * channels;
      for (u32 ch = 0; ch < channels; ch++)
        dst[ch] = out_frame[ch] * out_gain + in_frame[ch] * in_gain;
    }
  }

  htils_mutex_lock(&p->mutex);
  p->transition_boundary = boundary;
  htils_mutex_unlock(&p->mutex);

  if (overlap > 0u) {
    i32 res = player_push_block(p, nxt->tail + (size_t)prefix * channels,
                                overlap, channels, rate);
    if (res < 0)
      return false;
    if (res == 0) {
      *handled = true;
      return true;
    }
  }

  *handled = true;
  return true;
}

//
//
//

/**
 * @brief Hand off to the next queued track or finish at the output boundary.
 *
 * @param p The player that reached decoder EOF.
 */
static void player_finish_eof(ham_player_t *p) {
  for (;;) {
    if (player_should_abort(p))
      return;

    player_refresh_audible(p);
    if (player_preload_step(p))
      continue;

    b32 handled = false;
    if (!player_crossfade_handoff(p, &handled))
      return;
    if (handled)
      return;

    htils_mutex_lock(&p->mutex);
    b32 playing = p->state == HAM_PLAYER_PLAYING && !p->stop_worker &&
                  p->cmd_head == p->cmd_tail;
    b32 transition = p->transition;
    b32 waiting = p->has_pending || p->preload_loading;
    const cstr *next_error = p->next_error;
    ham_stream_info_t info = p->tracks[p->audible].info;
    htils_mutex_unlock(&p->mutex);
    if (!playing)
      return;

    if (transition) {
      player_sleep();
      continue;
    }

    if (waiting) {
      player_sleep();
      continue;
    }

    i32 flushed = player_track_flush_tail(p, &p->tracks[p->decode]);
    if (flushed <= 0)
      return;

    b32 handed = false;
    if (!player_handoff(p, &handed)) {
      player_fail(p, "failed to read output state");
      return;
    }

    if (handed)
      return;

    if (next_error) {
      player_fail(p, next_error);
      return;
    }

    ham_output_stats_t stats = {0};
    if (!ham_output_stats(p->output, &stats)) {
      player_fail(p, "failed to read output state");
      return;
    }

    if (stats.queued_frames == 0) {
      b32 ended = false;
      htils_mutex_lock(&p->mutex);
      if (p->state == HAM_PLAYER_PLAYING && !p->stop_worker &&
          p->cmd_head == p->cmd_tail) {
        u64 position =
            player_position_from(p->anchor_source, p->anchor_played,
                                 stats.frames_played, &info, &p->format);
        p->anchor_source = position;
        p->anchor_played = stats.frames_played;
        p->state = HAM_PLAYER_ENDED;
        ended = true;
      }

      htils_mutex_unlock(&p->mutex);
      if (ended)
        player_output_set_paused(p, true);

      return;
    }

    player_sleep();
  }
}

//
//
//

/**
 * @brief Decode one chunk from the decoding slot, process it, and push it out.
 *
 * @param p The playing player.
 */
static void player_play_step(ham_player_t *p) {
  if (player_should_abort(p))
    return;

  htils_mutex_lock(&p->mutex);
  u32 decode = p->decode;
  htils_mutex_unlock(&p->mutex);

  player_track_t *track = &p->tracks[decode];
  if (!track->loaded || !track->decoder) {
    player_fail(p, "player has no decoding track");
    return;
  }

  ham_error_t err = {0};
  i32 got = ham_decoder_read(track->decoder, track->chunk,
                             track->chunk_capacity, &err);
  if (got < 0) {
    player_fail(p, err.message);
    return;
  }

  if (got == 0) {
    player_finish_eof(p);
    return;
  }

  u32 frames = (u32)got;
  u32 channels = track->info.channels;
  ham_processing_apply(&track->processing, track->chunk, frames, channels);

  (void)player_track_offer(p, track, track->chunk, frames, channels,
                           track->info.sample_rate);
}

//
//
//

/**
 * @brief Decode and transport worker loop.
 *
 * @param arg The @ref ham_player_t owning this thread.
 */
static void player_worker(void *arg) {
  ham_player_t *p = arg;
  for (;;) {
    if (player_preload_step(p))
      continue;

    player_cmd_t cmd = {0};
    b32 have_cmd = false;
    ham_player_state_t state = HAM_PLAYER_STOPPED;

    htils_mutex_lock(&p->mutex);
    if (p->stop_worker) {
      htils_mutex_unlock(&p->mutex);
      break;
    }

    if (p->cmd_head != p->cmd_tail) {
      cmd = p->cmds[p->cmd_head % HAM_PLAYER_CMD_CAPACITY];
      p->cmd_head++;
      have_cmd = true;
    } else if (p->state != HAM_PLAYER_PLAYING) {
      while (!p->stop_worker && p->cmd_head == p->cmd_tail &&
             !player_preload_needed_locked(p))
        htils_cond_wait(&p->cond, &p->mutex);

      if (p->stop_worker) {
        htils_mutex_unlock(&p->mutex);
        break;
      }

      if (p->cmd_head != p->cmd_tail) {
        cmd = p->cmds[p->cmd_head % HAM_PLAYER_CMD_CAPACITY];
        p->cmd_head++;
        have_cmd = true;
      }
    }

    state = p->state;
    htils_mutex_unlock(&p->mutex);
    if (have_cmd) {
      player_handle_command(p, &cmd);
      continue;
    }

    if (state == HAM_PLAYER_PLAYING)
      player_play_step(p);
  }
}

//
//
//

/**
 * @brief Queue a transport command for the decode worker.
 *
 * @param p The player to command.
 * @param kind Command kind.
 * @param frame Seek target for seek commands.
 * @param err Optional error string, or null.
 *
 * @return True when queued, false on a stopped worker or full queue.
 */
static b32 player_enqueue(ham_player_t *p, player_cmd_kind_t kind, u64 frame,
                          ham_error_t *err) {
  htils_mutex_lock(&p->mutex);
  if (!p->thread_started || p->stop_worker || !p->tracks[p->audible].loaded) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "player has no open source");
    return false;
  }

  if (p->cmd_tail - p->cmd_head >= HAM_PLAYER_CMD_CAPACITY) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "player command queue is full");
    return false;
  }

  p->cmds[p->cmd_tail % HAM_PLAYER_CMD_CAPACITY] =
      (player_cmd_t){.kind = kind, .frame = frame};
  p->cmd_tail++;

  htils_cond_signal(&p->cond);
  htils_mutex_unlock(&p->mutex);
  return true;
}

//
//
//

/**
 * @brief Stop and join the decode worker, if running.
 *
 * @param p The player to quiesce.
 */
static void player_join_worker(ham_player_t *p) {
  htils_mutex_lock(&p->mutex);
  p->stop_worker = true;
  htils_cond_broadcast(&p->cond);
  htils_mutex_unlock(&p->mutex);

  if (p->thread_started) {
    htils_thread_join(&p->thread);
    p->thread_started = false;
  }
}

//
//
//

/**
 * @brief Release initialized synchronization primitives on a failed create.
 *
 * @param p The partially initialized player.
 */
static void player_release_primitives(ham_player_t *p) {
  if (p->out_mutex_init) {
    htils_mutex_destroy(&p->out_mutex);
    p->out_mutex_init = false;
  }

  if (p->push_init) {
    htils_mutex_destroy(&p->push_mutex);
    p->push_init = false;
  }

  if (p->cond_init) {
    htils_cond_destroy(&p->cond);
    p->cond_init = false;
  }

  if (p->mutex_init) {
    htils_mutex_destroy(&p->mutex);
    p->mutex_init = false;
  }
}

//
//
//

/**
 * @brief Validate an optional output identity or target string.
 *
 * @param text String to validate, or null.
 * @param allow_empty True when an empty string is accepted as a reset.
 * @param message Error message to report.
 * @param err Optional error string, or null.
 *
 * @return True when @p text is absent, allowed empty, and within the cap.
 */
static b32 player_validate_text(const cstr *text, b32 allow_empty,
                                const cstr *message, ham_error_t *err) {
  if (!text || (allow_empty && text[0] == '\0'))
    return true;

  size_t len = strlen(text);
  if (len == 0 || len >= HAM_OUTPUT_NAME_MAX) {
    ham_error_set(err, message);
    return false;
  }

  return true;
}

//
//
//

b32 ham_player_create(ham_player_t **out, arena_t *arena,
                      const ham_player_config_t *cfg, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "player output is null");
    return false;
  }

  *out = null;
  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (!cfg) {
    ham_error_set(err, "player config is null");
    return false;
  }

  if (cfg->format.sample_rate == 0 ||
      cfg->format.sample_rate > HAM_MAX_SAMPLE_RATE) {
    ham_error_set(err, "output sample rate is invalid");
    return false;
  }

  if (cfg->format.channels == 0 || cfg->format.channels > HAM_MAX_CHANNELS) {
    ham_error_set(err, "output channel count is invalid");
    return false;
  }

  if (cfg->crossfade_frames > HAM_MAX_CROSSFADE_FRAMES) {
    ham_error_set(err, "cross-fade frame count is invalid");
    return false;
  }

  if (!player_validate_text(cfg->app_name, false,
                            "output application name is invalid", err) ||
      !player_validate_text(cfg->stream_name, false,
                            "output stream name is invalid", err) ||
      !player_validate_text(cfg->target, true, "output target is invalid", err))
    return false;

  ham_processing_t initial_processing = {0};
  if (!ham_processing_resolve(&initial_processing, &cfg->processing, null, err))
    return false;

  ham_player_t *p = arena_alloc_zeroed(arena, ham_player_t, 1);
  if (!p) {
    ham_error_set(err, "failed to allocate player");
    return false;
  }

  p->arena = arena;
  p->format = cfg->format;
  p->processing_cfg = cfg->processing;
  p->crossfade_frames = cfg->crossfade_frames;
  atomic_init(&p->volume, 1.0f);
  p->state = HAM_PLAYER_STOPPED;
  p->stop_worker = true;

  if (!htils_mutex_init(&p->mutex)) {
    ham_error_set(err, "failed to initialize player mutex");
    return false;
  }

  p->mutex_init = true;
  if (!htils_cond_init(&p->cond)) {
    ham_error_set(err, "failed to initialize player condition");
    player_release_primitives(p);
    return false;
  }

  p->cond_init = true;
  if (!htils_mutex_init(&p->push_mutex)) {
    ham_error_set(err, "failed to initialize player push mutex");
    player_release_primitives(p);
    return false;
  }

  p->push_init = true;
  if (!htils_mutex_init(&p->out_mutex)) {
    ham_error_set(err, "failed to initialize player output mutex");
    player_release_primitives(p);
    return false;
  }

  p->out_mutex_init = true;
  if (cfg->output) {
    ham_output_stats_t stats = {0};
    if (!ham_output_stats(cfg->output, &stats) ||
        stats.sample_rate != cfg->format.sample_rate ||
        stats.channels != cfg->format.channels) {
      ham_error_set(err, "borrowed output format does not match");
      player_release_primitives(p);
      return false;
    }

    p->output = cfg->output;
    p->owns_output = false;
  } else {
    if (!ham_output_open(&p->output, arena, &p->format, err)) {
      player_release_primitives(p);
      return false;
    }

    p->owns_output = true;
  }

  (void)ham_output_set_volume(p->output, 1.0f);
  if (((cfg->app_name || cfg->stream_name) &&
       !ham_output_set_name(p->output, cfg->app_name, cfg->stream_name, err)) ||
      (cfg->target && !ham_output_set_target(p->output, cfg->target, err))) {
    if (p->owns_output) {
      ham_output_close(p->output);
      p->output = null;
    }

    player_release_primitives(p);
    return false;
  }

  if (cfg->tap_frames > 0) {
    if (!ham_output_tap_open(p->output, cfg->tap_frames, err)) {
      if (p->owns_output) {
        ham_output_close(p->output);
        p->output = null;
      }

      player_release_primitives(p);
      return false;
    }

    p->owns_tap = true;
  }

  *out = p;
  return true;
}

b32 ham_player_open(ham_player_t *p, const ham_source_t *source,
                    ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  if (!source) {
    ham_error_set(err, "source is null");
    return false;
  }

  player_join_worker(p);

  player_track_t old[2] = {0};
  htils_mutex_lock(&p->mutex);
  old[0] = p->tracks[0];
  old[1] = p->tracks[1];
  p->tracks[0] = (player_track_t){0};
  p->tracks[1] = (player_track_t){0};
  p->audible = 0;
  p->decode = 0;
  p->transition = false;
  p->transition_boundary = 0;
  p->pending_source = (ham_source_t){0};
  p->has_pending = false;
  p->preload_loading = false;
  p->next_error = null;
  p->source_generation++;
  p->anchor_source = 0;
  p->state = HAM_PLAYER_STOPPED;
  ham_error_clear(&p->error);
  p->cmd_head = 0;
  p->cmd_tail = 0;
  htils_mutex_unlock(&p->mutex);

  player_track_release(&old[0]);
  player_track_release(&old[1]);

  player_flush_output(p);
  player_output_set_paused(p, true);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  player_track_t loaded = {0};
  if (!player_track_load(&loaded, source, &p->processing_cfg,
                         p->format.sample_rate, p->crossfade_frames, err))
    return false;

  htils_mutex_lock(&p->mutex);
  p->tracks[0] = loaded;
  p->audible = 0;
  p->decode = 0;
  p->anchor_source = 0;
  p->anchor_played = stats.frames_played;
  p->state = HAM_PLAYER_STOPPED;
  ham_error_clear(&p->error);
  p->cmd_head = 0;
  p->cmd_tail = 0;
  p->stop_worker = false;
  htils_mutex_unlock(&p->mutex);

  if (!htils_thread_start(&p->thread, player_worker, p)) {
    player_track_t failed = {0};
    htils_mutex_lock(&p->mutex);
    p->stop_worker = true;
    failed = p->tracks[0];
    p->tracks[0] = (player_track_t){0};
    htils_mutex_unlock(&p->mutex);
    player_track_release(&failed);
    ham_error_set(err, "failed to start player thread");
    return false;
  }

  p->thread_started = true;
  return true;
}

b32 ham_player_set_next(ham_player_t *p, const ham_source_t *source,
                        ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  if (!player_source_valid(source)) {
    ham_error_set(err, "next source is invalid");
    return false;
  }

  htils_mutex_lock(&p->mutex);
  if (!p->thread_started || p->stop_worker || !p->tracks[p->audible].loaded) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "player has no open source");
    return false;
  }

  if (p->transition) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "next track handoff is already in progress");
    return false;
  }

  u32 free_slot = 1u - p->audible;
  b32 loaded = p->tracks[free_slot].loaded &&
               p->tracks[free_slot].generation == p->source_generation;
  if (p->has_pending || p->preload_loading || loaded) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "next track is already queued");
    return false;
  }

  p->source_generation++;
  p->pending_source = *source;
  p->has_pending = true;
  p->next_error = null;
  htils_cond_signal(&p->cond);
  htils_mutex_unlock(&p->mutex);
  return true;
}

b32 ham_player_clear_next(ham_player_t *p, ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  htils_mutex_lock(&p->mutex);
  if (!p->thread_started || p->stop_worker || !p->tracks[p->audible].loaded) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "player has no open source");
    return false;
  }

  if (p->transition) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "next track handoff is already in progress");
    return false;
  }

  p->source_generation++;
  p->has_pending = false;
  p->next_error = null;
  p->pending_source = (ham_source_t){0};
  htils_cond_signal(&p->cond);
  htils_mutex_unlock(&p->mutex);
  return true;
}

b32 ham_player_play(ham_player_t *p, ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  htils_mutex_lock(&p->mutex);
  b32 open =
      p->thread_started && !p->stop_worker && p->tracks[p->audible].loaded;
  ham_player_state_t state = p->state;
  htils_mutex_unlock(&p->mutex);

  if (!open) {
    ham_error_set(err, "player has no open source");
    return false;
  }

  if (state == HAM_PLAYER_ENDED) {
    ham_error_set(err, "player reached end of stream");
    return false;
  }

  if (state == HAM_PLAYER_ERROR) {
    ham_error_set(err, "player is in an error state");
    return false;
  }

  if (state == HAM_PLAYER_PLAYING)
    return true;

  if (p->owns_output && !p->output_started) {
    if (!ham_output_start(p->output, err))
      return false;

    p->output_started = true;
  }

  return player_enqueue(p, HAM_PLAYER_CMD_PLAY, 0, err);
}

b32 ham_player_pause(ham_player_t *p, ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  htils_mutex_lock(&p->mutex);
  b32 open =
      p->thread_started && !p->stop_worker && p->tracks[p->audible].loaded;
  ham_player_state_t state = p->state;
  htils_mutex_unlock(&p->mutex);

  if (!open) {
    ham_error_set(err, "player has no open source");
    return false;
  }

  if (state == HAM_PLAYER_PAUSED)
    return true;
  if (state != HAM_PLAYER_PLAYING) {
    ham_error_set(err, "player is not playing");
    return false;
  }

  if (!player_enqueue(p, HAM_PLAYER_CMD_PAUSE, 0, err))
    return false;

  player_flush_output(p);
  return true;
}

b32 ham_player_stop(ham_player_t *p, ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  htils_mutex_lock(&p->mutex);
  b32 open =
      p->thread_started && !p->stop_worker && p->tracks[p->audible].loaded;
  htils_mutex_unlock(&p->mutex);

  if (!open) {
    ham_error_set(err, "player has no open source");
    return false;
  }

  if (!player_enqueue(p, HAM_PLAYER_CMD_STOP, 0, err))
    return false;

  player_flush_output(p);
  return true;
}

b32 ham_player_seek(ham_player_t *p, u64 frame, ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  player_refresh_audible(p);
  htils_mutex_lock(&p->mutex);
  b32 open =
      p->thread_started && !p->stop_worker && p->tracks[p->audible].loaded;
  ham_stream_info_t info = p->tracks[p->audible].info;
  htils_mutex_unlock(&p->mutex);

  if (!open) {
    ham_error_set(err, "player has no open source");
    return false;
  }

  if (!info.seekable) {
    ham_error_set(err, "source is not seekable");
    return false;
  }

  if (info.has_duration && frame > info.duration_frames) {
    ham_error_set(err, "seek target is past end of stream");
    return false;
  }

  player_flush_output(p);
  if (!player_enqueue(p, HAM_PLAYER_CMD_SEEK, frame, err))
    return false;

  return true;
}

b32 ham_player_set_volume(ham_player_t *p, f32 volume) {
  if (!p)
    return false;
  if (!(volume >= 0.0f && volume <= 1.0f))
    return false;

  atomic_store_explicit(&p->volume, volume, memory_order_relaxed);
  if (p->output)
    (void)ham_output_set_volume(p->output, volume);

  return true;
}

b32 ham_player_switch_output(ham_player_t *p, const cstr *app_name,
                             const cstr *stream_name, const cstr *target,
                             ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  if (!p->owns_output) {
    ham_error_set(err, "player does not own its output");
    return false;
  }

  htils_mutex_lock(&p->out_mutex);
  if (!p->output_started) {
    if (!player_validate_text(app_name, false,
                              "output application name is invalid", err) ||
        !player_validate_text(stream_name, false,
                              "output stream name is invalid", err) ||
        !player_validate_text(target, true, "output target is invalid", err)) {
      htils_mutex_unlock(&p->out_mutex);
      return false;
    }

    if (!ham_output_set_name(p->output, app_name, stream_name, err) ||
        !ham_output_set_target(p->output, target, err)) {
      htils_mutex_unlock(&p->out_mutex);
      return false;
    }

    htils_mutex_unlock(&p->out_mutex);
    return true;
  }

  b32 ok = ham_output_switch(p->output, app_name, stream_name, target, err);
  htils_mutex_unlock(&p->out_mutex);
  return ok;
}

b32 ham_player_set_latency_offset(ham_player_t *p, i32 frames) {
  if (!p || !p->output)
    return false;

  return ham_output_set_latency_offset(p->output, frames);
}

b32 ham_player_state(const ham_player_t *p, ham_player_status_t *status) {
  if (!status)
    return false;

  *status = (ham_player_status_t){0};
  if (!p)
    return false;

  ham_player_t *mp = (ham_player_t *)p;
  player_refresh_audible(mp);

  htils_mutex_lock(&mp->mutex);
  ham_output_stats_t out_stats = {0};
  ham_output_stats(mp->output, &out_stats);
  ham_player_state_t state = mp->state;
  u64 anchor_source = mp->anchor_source;
  u64 anchor_played = mp->anchor_played;
  ham_stream_info_t info = mp->tracks[mp->audible].info;
  ham_output_format_t format = mp->format;
  f32 volume = atomic_load_explicit(&mp->volume, memory_order_relaxed);
  ham_error_t error = mp->error;
  htils_mutex_unlock(&mp->mutex);

  u64 position = player_position_from(anchor_source, anchor_played,
                                      out_stats.frames_played, &info, &format);
  status->state = state;
  status->position_frames = position;
  status->position_seconds =
      info.sample_rate ? (f64)position / (f64)info.sample_rate : 0.0;
  status->duration_frames = info.duration_frames;
  status->has_duration = info.has_duration;
  status->sample_rate = info.sample_rate;
  status->channels = info.channels;
  status->volume = volume;
  status->underruns = out_stats.underruns;
  status->output_latency_frames = out_stats.latency_frames;
  status->output_measured_latency_frames = out_stats.measured_latency_frames;
  status->output_latency_offset_frames = out_stats.latency_offset_frames;
  status->error = error;
  return true;
}

b32 ham_player_metadata(const ham_player_t *p, ham_metadata_t *out) {
  if (!out)
    return false;

  *out = (ham_metadata_t){0};
  if (!p)
    return false;

  ham_player_t *mp = (ham_player_t *)p;
  player_refresh_audible(mp);

  htils_mutex_lock(&mp->mutex);
  b32 valid = mp->tracks[mp->audible].loaded;
  if (valid)
    *out = mp->tracks[mp->audible].metadata;

  htils_mutex_unlock(&mp->mutex);
  return valid;
}

i32 ham_player_tap_read(ham_player_t *p, f32 *dst, u32 max_frames,
                        ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return -1;
  }

  if (!dst) {
    ham_error_set(err, "tap output buffer is null");
    return -1;
  }

  if (max_frames == 0u) {
    ham_error_set(err, "tap frame count is invalid");
    return -1;
  }

  htils_mutex_lock(&p->mutex);
  b32 open =
      p->thread_started && !p->stop_worker && p->tracks[p->audible].loaded;
  if (!open) {
    htils_mutex_unlock(&p->mutex);
    ham_error_set(err, "player has no open source");
    return -1;
  }

  i32 got = ham_output_tap_read(p->output, dst, max_frames, err);
  htils_mutex_unlock(&p->mutex);
  return got;
}

void ham_player_destroy(ham_player_t *p) {
  if (!p)
    return;

  player_join_worker(p);

  player_track_t old[2] = {0};
  htils_mutex_lock(&p->mutex);
  old[0] = p->tracks[0];
  old[1] = p->tracks[1];
  p->tracks[0] = (player_track_t){0};
  p->tracks[1] = (player_track_t){0};
  htils_mutex_unlock(&p->mutex);
  player_track_release(&old[0]);
  player_track_release(&old[1]);

  if (p->owns_output && p->output) {
    ham_output_stop(p->output);
    ham_output_close(p->output);
    p->output = null;
  } else if (p->owns_tap && p->output)
    ham_output_tap_close(p->output);

  p->owns_tap = false;
  player_release_primitives(p);
}
