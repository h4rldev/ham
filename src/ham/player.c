/***********************************/

#include <stdatomic.h>
#include <stdint.h>
#include <time.h>

#include <htils/arena.h>
#include <htils/atomic_types.h>
#include <htils/basictypes.h>
#include <htils/thread.h>

#include <ham/decode.h>
#include <ham/error.h>
#include <ham/output.h>
#include <ham/player.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

#define HAM_PLAYER_CHUNK_FRAMES 2048u
#define HAM_PLAYER_CMD_CAPACITY 16u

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

/** @brief Private player state behind @ref ham_player_t. */
struct ham_player {
  arena_t *arena;             /**< Caller arena owning the handle. */
  arena_t *session;           /**< Per-open arena, cleared on each open. */
  ham_output_t *output;       /**< Owned or borrowed output backend. */
  b32 owns_output;            /**< True when destroy closes @c output. */
  b32 output_started;         /**< True once owned output started. */
  ham_output_format_t format; /**< Output sample rate and channels. */
  ham_decoder_t *decoder;     /**< Open decoder, or null. */
  ham_stream_info_t info;     /**< Stream parameters of @c decoder. */
  ham_metadata_t metadata;    /**< Snapshot of the open source. */
  b32 metadata_valid;         /**< True when @c metadata is current. */
  f32 *chunk;                 /**< Preallocated interleaved PCM scratch. */
  u32 chunk_capacity;         /**< Frames in @c chunk. */

  htils_mutex_t mutex;      /**< Guards state, anchors, command queue. */
  htils_cond_t cond;        /**< Wakes the decode worker. */
  htils_mutex_t push_mutex; /**< Serializes push and flush on the output. */
  b32 mutex_init;           /**< True when @c mutex was initialized. */
  b32 cond_init;            /**< True when @c cond was initialized. */
  b32 push_init;            /**< True when @c push_mutex was initialized. */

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
  atomic_f32 volume;        /**< Linear gain applied to decoded chunks. */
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
}

//
//
//

/**
 * @brief Read the current native position from the output counter.
 *
 * @param p The player to inspect.
 *
 * @return Current native frame position.
 */
static u64 player_current_position(ham_player_t *p) {
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  htils_mutex_lock(&p->mutex);
  u64 anchor_source = p->anchor_source;
  u64 anchor_played = p->anchor_played;
  ham_stream_info_t info = p->info;
  ham_output_format_t format = p->format;
  htils_mutex_unlock(&p->mutex);

  return player_position_from(anchor_source, anchor_played, stats.frames_played,
                              &info, &format);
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
 * @brief Handle a pause command by flushing and rewinding the decoder.
 *
 * @param p The player to pause.
 */
static void player_handle_pause(ham_player_t *p) {
  player_flush_output(p);
  u64 position = player_current_position(p);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  u64 actual = position;
  ham_error_t err = {0};
  if (!ham_decoder_seek(p->decoder, position, &actual, &err)) {
    player_fail(p, err.message);
    return;
  }

  htils_mutex_lock(&p->mutex);
  p->anchor_source = actual;
  p->anchor_played = stats.frames_played;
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
  player_flush_output(p);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  u64 actual = 0;
  ham_error_t err = {0};
  if (!ham_decoder_seek(p->decoder, 0, &actual, &err)) {
    player_fail(p, err.message);
    return;
  }

  htils_mutex_lock(&p->mutex);
  p->anchor_source = actual;
  p->anchor_played = stats.frames_played;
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
 * @param frame Native target frame.
 */
static void player_handle_seek(ham_player_t *p, u64 frame) {
  player_flush_output(p);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  u64 actual = frame;
  ham_error_t err = {0};
  if (!ham_decoder_seek(p->decoder, frame, &actual, &err)) {
    player_fail(p, err.message);
    return;
  }

  htils_mutex_lock(&p->mutex);
  p->anchor_source = actual;
  p->anchor_played = stats.frames_played;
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
 * @brief Wait for the output ring to drain, then publish the ended state.
 *
 * @param p The player that reached decoder EOF.
 */
static void player_finish_eof(ham_player_t *p) {
  for (;;) {
    if (player_should_abort(p))
      return;

    ham_output_stats_t stats = {0};
    if (!ham_output_stats(p->output, &stats)) {
      player_fail(p, "failed to read output state");
      return;
    }

    if (stats.queued_frames == 0) {
      htils_mutex_lock(&p->mutex);
      if (p->state == HAM_PLAYER_PLAYING && !p->stop_worker &&
          p->cmd_head == p->cmd_tail) {
        u64 position =
            player_position_from(p->anchor_source, p->anchor_played,
                                 stats.frames_played, &p->info, &p->format);
        p->anchor_source = position;
        p->anchor_played = stats.frames_played;
        p->state = HAM_PLAYER_ENDED;
      }

      htils_mutex_unlock(&p->mutex);
      return;
    }

    player_sleep();
  }
}

//
//
//

/**
 * @brief Decode one chunk, scale by volume, and push it to the output.
 *
 * @param p The playing player.
 */
static void player_play_step(ham_player_t *p) {
  if (player_should_abort(p))
    return;

  ham_error_t err = {0};
  i32 got = ham_decoder_read(p->decoder, p->chunk, p->chunk_capacity, &err);
  if (got < 0) {
    player_fail(p, err.message);
    return;
  }

  if (got == 0) {
    player_finish_eof(p);
    return;
  }

  u32 frames = (u32)got;
  u32 channels = p->info.channels;
  f32 volume = atomic_load_explicit(&p->volume, memory_order_relaxed);
  if (volume != 1.0f) {
    u64 samples = (u64)frames * channels;
    for (u64 i = 0; i < samples; i++)
      p->chunk[i] *= volume;
  }

  ham_pcm_t pcm = {
      .samples = p->chunk,
      .frames = frames,
      .channels = channels,
      .sample_rate = p->info.sample_rate,
  };

  for (;;) {
    if (player_should_abort(p))
      return;

    htils_mutex_lock(&p->push_mutex);
    if (player_should_abort(p)) {
      htils_mutex_unlock(&p->push_mutex);
      return;
    }

    ham_error_t push_err = {0};
    i32 pushed = ham_output_push(p->output, &pcm, &push_err);
    htils_mutex_unlock(&p->push_mutex);

    if (pushed < 0) {
      player_fail(p, push_err.message);
      return;
    }

    if (pushed == got)
      return;

    player_sleep();
  }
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
    player_cmd_t cmd = {0};
    b32 have_cmd = false;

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
      while (!p->stop_worker && p->cmd_head == p->cmd_tail)
        htils_cond_wait(&p->cond, &p->mutex);

      if (p->stop_worker) {
        htils_mutex_unlock(&p->mutex);
        break;
      }

      cmd = p->cmds[p->cmd_head % HAM_PLAYER_CMD_CAPACITY];
      p->cmd_head++;
      have_cmd = true;
    }

    htils_mutex_unlock(&p->mutex);
    if (have_cmd) {
      player_handle_command(p, &cmd);
      continue;
    }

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
  if (!p->thread_started || p->stop_worker || !p->decoder) {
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

  ham_player_t *p = arena_alloc_zeroed(arena, ham_player_t, 1);
  if (!p) {
    ham_error_set(err, "failed to allocate player");
    return false;
  }

  p->arena = arena;
  p->format = cfg->format;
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

  p->session = arena_new(MiB(64), MiB(1));
  if (!p->session) {
    if (p->owns_output)
      ham_output_close(p->output);
    player_release_primitives(p);
    ham_error_set(err, "failed to allocate player session arena");
    return false;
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
  if (p->decoder) {
    ham_decoder_close(p->decoder);
    p->decoder = null;
  }

  player_flush_output(p);
  ham_output_stats_t stats = {0};
  ham_output_stats(p->output, &stats);

  htils_mutex_lock(&p->mutex);
  p->chunk = null;
  p->chunk_capacity = 0;
  p->info = (ham_stream_info_t){0};
  p->metadata = (ham_metadata_t){0};
  p->metadata_valid = false;
  p->anchor_source = 0;
  p->anchor_played = stats.frames_played;
  p->state = HAM_PLAYER_STOPPED;
  ham_error_clear(&p->error);
  p->cmd_head = 0;
  p->cmd_tail = 0;
  htils_mutex_unlock(&p->mutex);

  arena_clear(p->session);

  ham_decoder_t *decoder = null;
  if (!ham_decoder_open(&decoder, p->session, source, err))
    return false;

  ham_stream_info_t info = {0};
  if (!ham_decoder_info(decoder, &info)) {
    ham_decoder_close(decoder);
    ham_error_set(err, "failed to read stream information");
    return false;
  }

  ham_metadata_t metadata = {0};
  if (!ham_decoder_metadata(decoder, &metadata)) {
    ham_decoder_close(decoder);
    ham_error_set(err, "failed to read metadata");
    return false;
  }

  f32 *chunk = arena_alloc(p->session, f32,
                           (u64)HAM_PLAYER_CHUNK_FRAMES * (u64)info.channels);
  if (!chunk) {
    ham_decoder_close(decoder);
    ham_error_set(err, "failed to allocate player chunk buffer");
    return false;
  }

  htils_mutex_lock(&p->mutex);
  p->decoder = decoder;
  p->info = info;
  p->metadata = metadata;
  p->metadata_valid = true;
  p->chunk = chunk;
  p->chunk_capacity = HAM_PLAYER_CHUNK_FRAMES;
  p->anchor_source = 0;
  p->anchor_played = stats.frames_played;
  p->state = HAM_PLAYER_STOPPED;
  ham_error_clear(&p->error);
  p->cmd_head = 0;
  p->cmd_tail = 0;
  p->stop_worker = false;
  htils_mutex_unlock(&p->mutex);

  if (!htils_thread_start(&p->thread, player_worker, p)) {
    htils_mutex_lock(&p->mutex);
    p->stop_worker = true;
    p->decoder = null;
    p->metadata = (ham_metadata_t){0};
    p->metadata_valid = false;
    p->chunk = null;
    htils_mutex_unlock(&p->mutex);

    ham_decoder_close(decoder);
    ham_error_set(err, "failed to start player thread");
    return false;
  }

  p->thread_started = true;
  return true;
}

b32 ham_player_play(ham_player_t *p, ham_error_t *err) {
  ham_error_clear(err);
  if (!p) {
    ham_error_set(err, "player is null");
    return false;
  }

  htils_mutex_lock(&p->mutex);
  b32 open = p->thread_started && !p->stop_worker && p->decoder;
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
  b32 open = p->thread_started && !p->stop_worker && p->decoder;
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
  b32 open = p->thread_started && !p->stop_worker && p->decoder;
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

  htils_mutex_lock(&p->mutex);
  b32 open = p->thread_started && !p->stop_worker && p->decoder;
  ham_stream_info_t info = p->info;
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
  return true;
}

b32 ham_player_state(const ham_player_t *p, ham_player_status_t *status) {
  if (!status)
    return false;

  *status = (ham_player_status_t){0};
  if (!p)
    return false;

  htils_mutex_lock(&((ham_player_t *)p)->mutex);
  ham_output_stats_t out_stats = {0};
  ham_output_stats(p->output, &out_stats);
  ham_player_state_t state = p->state;
  u64 anchor_source = p->anchor_source;
  u64 anchor_played = p->anchor_played;
  ham_stream_info_t info = p->info;
  ham_output_format_t format = p->format;
  f32 volume =
      atomic_load_explicit(&((ham_player_t *)p)->volume, memory_order_relaxed);
  ham_error_t error = p->error;
  htils_mutex_unlock(&((ham_player_t *)p)->mutex);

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
  status->error = error;
  return true;
}

b32 ham_player_metadata(const ham_player_t *p, ham_metadata_t *out) {
  if (!out)
    return false;

  *out = (ham_metadata_t){0};
  if (!p)
    return false;

  htils_mutex_lock(&((ham_player_t *)p)->mutex);
  b32 valid = p->metadata_valid;
  if (valid)
    *out = p->metadata;
  htils_mutex_unlock(&((ham_player_t *)p)->mutex);
  return valid;
}

void ham_player_destroy(ham_player_t *p) {
  if (!p)
    return;

  player_join_worker(p);
  if (p->decoder) {
    ham_decoder_close(p->decoder);
    p->decoder = null;
  }

  if (p->owns_output && p->output) {
    ham_output_stop(p->output);
    ham_output_close(p->output);
    p->output = null;
  }

  p->chunk = null;
  if (p->session) {
    arena_free(p->session);
    p->session = null;
  }

  player_release_primitives(p);
}
