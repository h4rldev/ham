/***********************************/

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include <htils/arena.h>
#include <htils/atomic_types.h>
#include <htils/basictypes.h>
#include <htils/math.h>
#include <htils/thread.h>

#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>

#include <pipewire/pipewire.h>
#include <spa/param/audio/raw-utils.h>
#include <spa/param/audio/raw.h>
#include <spa/pod/builder.h>

#include <ham/error.h>
#include <ham/ffmpeg_types.h>
#include <ham/output.h>
#include <ham/types.h>

/***********************************/

#define HAM_OUTPUT_RING_FRAMES 65536u
#define HAM_OUTPUT_RING_MASK (HAM_OUTPUT_RING_FRAMES - 1u)
#define HAM_OUTPUT_CONNECT_TIMEOUT_SEC 5
#define HAM_OUTPUT_QUERY_TIMEOUT_SEC 2
#define HAM_OUTPUT_FADE_MS 5u
#define HAM_OUTPUT_DEFAULT_APP_NAME "ham"
#define HAM_OUTPUT_DEFAULT_STREAM_NAME "ham output"

/** @brief Private PCM tap ring state behind @ref ham_output_t. */
typedef struct ham_output_tap {
  f32 *ring;       /**< Interleaved output-format tap storage. */
  u32 capacity;    /**< Frames in @c ring. */
  u32 channels;    /**< Output channel count. */
  atomic_u64 head; /**< Monotonic frames written by pull. */
  atomic_u64 tail; /**< Monotonic frames read by the tap consumer. */
} ham_output_tap_t;

//
//
//

/** @brief One PipeWire backend connection for an output. */
typedef struct output_conn {
  struct ham_output *out;             /**< Owning output. */
  struct pw_thread_loop *loop;        /**< PipeWire thread loop, or null. */
  struct pw_context *context;         /**< PipeWire context, or null. */
  struct pw_core *core;               /**< PipeWire core, or null. */
  struct pw_stream *stream;           /**< Playback stream, or null. */
  struct spa_hook stream_listener;    /**< Stream event hook. */
  enum pw_stream_state connect_state; /**< Last reported stream state. */
  b32 connect_done;                   /**< True once connect wait can end. */
  b32 loop_started;                   /**< True while the thread loop runs. */
  b32 pw_inited;                      /**< True while conn holds pw_init. */
} output_conn_t;

//
//
//

/** @brief State shared with PipeWire registry callbacks during a sink query. */
typedef struct output_sink_query {
  ham_sink_t *items;           /**< Preallocated sink array. */
  u32 count;                   /**< Filled sink entries. */
  int sync_seq;                /**< Core sync sequence to wait for. */
  b32 done;                    /**< True once the core sync completed. */
  b32 failed;                  /**< True on a PipeWire core error. */
  struct pw_thread_loop *loop; /**< Loop to wake on completion. */
} output_sink_query_t;

//
//
//

/** @brief Private output state behind @ref ham_output_t. */
struct ham_output {
  arena_t *arena;             /**< Arena owning the handle and ring storage. */
  ham_output_format_t format; /**< Requested device format. */
  cstr app_name[HAM_OUTPUT_NAME_MAX];    /**< PipeWire application name. */
  cstr stream_name[HAM_OUTPUT_NAME_MAX]; /**< PipeWire stream and node name. */
  cstr target[HAM_OUTPUT_NAME_MAX];      /**< Target sink node or serial. */
  f32 *ring;                             /**< Interleaved F32LE ring storage. */
  f32 *scratch;              /**< Converted chunk before ring copy. */
  swr_context_t *swr;        /**< Converter from caller PCM to device. */
  u32 swr_rate;              /**< Input rate configured in @c swr. */
  u32 swr_channels;          /**< Input channels configured in @c swr. */
  atomic_u64 head;           /**< Monotonic frames written by producer. */
  atomic_u64 tail;           /**< Monotonic frames consumed by pull. */
  atomic_u64 frames_played;  /**< Real frames pulled from the ring. */
  atomic_u64 underruns;      /**< Pulls that had to fill silence. */
  atomic_u32 fade_out_epoch; /**< Bumped when a flush should fade out. */
  atomic_u32 fade_in_epoch;  /**< Bumped on every flush to fade in. */
  u32 fade_frames;           /**< De-click ramp length in output frames. */
  u32 fade_out_seen;         /**< Last fade-out epoch pull observed. */
  u32 fade_in_seen;          /**< Last fade-in epoch pull observed. */
  u32 fade_out_left;         /**< Frames left in the current fade-out. */
  u32 fade_in_left;          /**< Frames left in the current fade-in. */
  f32 fade_anchor[HAM_MAX_CHANNELS]; /**< Last frame before fade-out began. */
  f32 last_frame[HAM_MAX_CHANNELS];  /**< Last output frame, for fading. */
  output_conn_t conns[2]; /**< Alternating backend slots for live switch. */
  output_conn_t *active;  /**< Active backend slot, or null when stopped. */
  atomic_u64 measured_latency;     /**< PipeWire playback latency in frames. */
  atomic_i32 latency_offset;       /**< Manual latency offset in frames. */
  atomic_f32 volume;               /**< Linear output gain at pull time. */
  atomic_b32 paused;               /**< True while pulls suppress underruns. */
  _Atomic(ham_output_tap_t *) tap; /**< Optional pulled-PCM tap, or null. */
};

//
//
//

/** @brief Serializes PipeWire global init and deinit across outputs. */
static htils_mutex_t output_pw_mutex;

/** @brief Spin guard for one-time initialization of @c output_pw_mutex. */
static atomic_b32 output_pw_lock = false;

/** @brief Set once @c output_pw_mutex is initialized. */
static atomic_b32 output_pw_ready = false;

/** @brief Number of outputs holding the PipeWire global init. */
static u32 output_pw_users;

//
//
//

/**
 * @brief Copy a non-empty bounded PipeWire string into @p dst.
 *
 * @param dst Destination storage of size @ref HAM_OUTPUT_NAME_MAX.
 * @param src Source string, non-null.
 *
 * @return True when @p src fits and was copied.
 */
static b32 output_copy_text(cstr *dst, const cstr *src) {
  size_t len = strlen(src);
  if (len == 0 || len >= HAM_OUTPUT_NAME_MAX)
    return false;

  memcpy(dst, src, len + 1u);
  return true;
}

//
//
//

/**
 * @brief Initialize the shared PipeWire mutex exactly once.
 *
 * @return True when the mutex is ready.
 */
static b32 output_pw_init_mutex(void) {
  if (atomic_load_explicit(&output_pw_ready, memory_order_acquire))
    return true;

  while (atomic_exchange_explicit(&output_pw_lock, true, memory_order_acquire))
    ;

  b32 ready = atomic_load_explicit(&output_pw_ready, memory_order_relaxed);
  if (!ready && htils_mutex_init(&output_pw_mutex)) {
    atomic_store_explicit(&output_pw_ready, true, memory_order_release);
    ready = true;
  }

  atomic_store_explicit(&output_pw_lock, false, memory_order_release);
  return ready;
}

//
//
//

/**
 * @brief Acquire the shared PipeWire global initialization.
 *
 * @return True on success, false when the shared mutex cannot be initialized.
 */
static b32 output_pw_acquire(void) {
  if (!output_pw_init_mutex())
    return false;

  htils_mutex_lock(&output_pw_mutex);
  if (output_pw_users == 0)
    pw_init(null, null);
  output_pw_users++;
  htils_mutex_unlock(&output_pw_mutex);
  return true;
}

//
//
//

/** @brief Release the shared PipeWire global initialization. */
static void output_pw_release(void) {
  htils_mutex_lock(&output_pw_mutex);
  if (output_pw_users > 0 && --output_pw_users == 0)
    pw_deinit();
  htils_mutex_unlock(&output_pw_mutex);
}

//
//
//

/**
 * @brief Write pulled output PCM into a tap ring without blocking.
 * @details Runs on the pull thread. Writes only into free space and drops
 * any new frames that do not fit so unread tap frames are never overwritten.
 *
 * @param tap Tap ring to update.
 * @param src Interleaved output-format frames.
 * @param frames Frame count to append.
 */
static void output_tap_write(ham_output_tap_t *tap, const f32 *src,
                             u32 frames) {
  if (!tap || !src || frames == 0)
    return;

  u64 head = atomic_load_explicit(&tap->head, memory_order_relaxed);
  u64 tail = atomic_load_explicit(&tap->tail, memory_order_acquire);
  u64 used = head >= tail ? head - tail : 0;
  if (used > tap->capacity)
    used = tap->capacity;

  u64 free = tap->capacity - used;
  u32 copy = frames;
  if ((u64)copy > free)
    copy = (u32)free;
  if (copy == 0)
    return;

  u32 channels = tap->channels;
  u32 pos = (u32)(head % tap->capacity);
  u32 first = tap->capacity - pos;
  if (first > copy)
    first = copy;

  memcpy(&tap->ring[(size_t)pos * channels], src,
         (size_t)first * channels * sizeof(f32));
  if (copy > first)
    memcpy(&tap->ring[0], src + (size_t)first * channels,
           (size_t)(copy - first) * channels * sizeof(f32));

  atomic_store_explicit(&tap->head, head + copy, memory_order_release);
}

//
//
//

/**
 * @brief Copy a converted chunk into the ring, handling wraparound.
 *
 * @param out The open output.
 * @param pos Monotonic start frame for the write.
 * @param src Interleaved output-format frames.
 * @param frames Frame count to copy.
 */
static void ring_write(ham_output_t *out, u64 pos, const f32 *src, u32 frames) {
  u32 channels = out->format.channels;
  u32 start = (u32)(pos & HAM_OUTPUT_RING_MASK);
  u32 first = HAM_OUTPUT_RING_FRAMES - start;
  if (first > frames)
    first = frames;

  memcpy(&out->ring[(size_t)start * channels], src,
         (size_t)first * channels * sizeof(f32));
  if (frames > first)
    memcpy(&out->ring[0], src + (size_t)first * channels,
           (size_t)(frames - first) * channels * sizeof(f32));
}

//
//
//

/**
 * @brief Copy a chunk out of the ring, handling wraparound.
 *
 * @param out The open output.
 * @param pos Monotonic start frame for the read.
 * @param dst Writable interleaved output-format buffer.
 * @param frames Frame count to copy.
 */
static void ring_read(const ham_output_t *out, u64 pos, f32 *dst, u32 frames) {
  u32 channels = out->format.channels;
  u32 start = (u32)(pos & HAM_OUTPUT_RING_MASK);
  u32 first = HAM_OUTPUT_RING_FRAMES - start;
  if (first > frames)
    first = frames;

  memcpy(dst, &out->ring[(size_t)start * channels],
         (size_t)first * channels * sizeof(f32));
  if (frames > first)
    memcpy(dst + (size_t)first * channels, &out->ring[0],
           (size_t)(frames - first) * channels * sizeof(f32));
}

//
//
//

/**
 * @brief Rebuild the resampler for a new caller PCM format.
 *
 * @param out The open output.
 * @param in_rate Caller sample rate in Hz.
 * @param in_channels Caller channel count.
 * @param err Optional error string, or null.
 *
 * @return True on success, false with @p err set on FFmpeg failure.
 */
static b32 output_configure_swr(ham_output_t *out, u32 in_rate, u32 in_channels,
                                ham_error_t *err) {
  if (out->swr && out->swr_rate == in_rate && out->swr_channels == in_channels)
    return true;

  swr_context_t *swr = null;
  av_channel_layout_t in_layout;
  av_channel_layout_t out_layout;
  av_channel_layout_default(&in_layout, (i32)in_channels);
  av_channel_layout_default(&out_layout, (i32)out->format.channels);

  i32 res = swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_FLT,
                                out->format.sample_rate, &in_layout,
                                AV_SAMPLE_FMT_FLT, in_rate, 0, null);
  av_channel_layout_uninit(&in_layout);
  av_channel_layout_uninit(&out_layout);
  if (res < 0 || !swr) {
    ham_error_set(err, "failed to configure output resampler");
    return false;
  }

  if (in_channels == 1 && out->format.channels == 2) {
    const double matrix[2] = {1.0, 1.0};
    if (swr_set_matrix(swr, matrix, 1) < 0) {
      swr_free(&swr);
      ham_error_set(err, "failed to configure output channel matrix");
      return false;
    }
  }

  if (swr_init(swr) < 0) {
    swr_free(&swr);
    ham_error_set(err, "failed to initialize output resampler");
    return false;
  }

  swr_free(&out->swr);
  out->swr = swr;
  out->swr_rate = in_rate;
  out->swr_channels = in_channels;
  return true;
}

//
//
//

/**
 * @brief Fill SPA channel positions for common layouts.
 *
 * @param info Audio info to annotate.
 * @param channels Channel count.
 */
static void output_set_positions(struct spa_audio_info_raw *info,
                                 u32 channels) {
  switch (channels) {
  case 1:
    info->position[0] = SPA_AUDIO_CHANNEL_MONO;
    break;

  case 2:
    info->position[0] = SPA_AUDIO_CHANNEL_FL;
    info->position[1] = SPA_AUDIO_CHANNEL_FR;
    break;

  case 4:
    info->position[0] = SPA_AUDIO_CHANNEL_FL;
    info->position[1] = SPA_AUDIO_CHANNEL_FR;
    info->position[2] = SPA_AUDIO_CHANNEL_RL;
    info->position[3] = SPA_AUDIO_CHANNEL_RR;
    break;

  case 6:
    info->position[0] = SPA_AUDIO_CHANNEL_FL;
    info->position[1] = SPA_AUDIO_CHANNEL_FR;
    info->position[2] = SPA_AUDIO_CHANNEL_FC;
    info->position[3] = SPA_AUDIO_CHANNEL_LFE;
    info->position[4] = SPA_AUDIO_CHANNEL_SL;
    info->position[5] = SPA_AUDIO_CHANNEL_SR;
    break;

  default:
    info->flags |= SPA_AUDIO_FLAG_UNPOSITIONED;
    break;
  }
}

//
//
//

/**
 * @brief PipeWire stream state callback.
 *
 * @param data The @ref output_conn_t owning the stream.
 * @param old Previous stream state.
 * @param state New stream state.
 * @param error Optional PipeWire error text.
 */
static void output_state_changed(void *data, enum pw_stream_state old,
                                 enum pw_stream_state state,
                                 const cstr *error) {
  (void)old;
  (void)error;

  output_conn_t *conn = data;
  conn->connect_state = state;
  if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_PAUSED ||
      state == PW_STREAM_STATE_STREAMING) {
    conn->connect_done = true;
    if (conn->loop)
      pw_thread_loop_signal(conn->loop, false);
  }
}

//
//
//

/**
 * @brief Refresh the measured PipeWire playback latency estimate.
 * @details Reads the stream time, extrapolates its graph delay to the current
 * time, converts that delay to output frames, and adds queued and resampler
 * buffered frames. Stores zero when stream time is unavailable. Safe from the
 * real-time process callback and from the control thread.
 *
 * @param out The output whose estimate is updated.
 * @param stream The stream to query.
 */
static void output_update_latency(ham_output_t *out, struct pw_stream *stream) {
  if (!out || !stream)
    return;

  struct pw_time time = {0};
  if (pw_stream_get_time_n(stream, &time, sizeof(time)) < 0) {
    atomic_store_explicit(&out->measured_latency, 0, memory_order_relaxed);
    return;
  }

  f64 delay = (f64)time.delay;
  if (time.rate.num != 0 && time.rate.denom != 0) {
    u64 now = pw_stream_get_nsec(stream);
    if (time.now > 0 && now > (u64)time.now) {
      f64 diff = (f64)(now - (u64)time.now);
      delay -=
          diff * (f64)time.rate.denom / ((f64)time.rate.num * 1000000000.0);
    }

    delay = delay * (f64)out->format.sample_rate * (f64)time.rate.num /
            (f64)time.rate.denom;
  } else
    delay = 0.0;

  f64 total = (f64)time.queued + (f64)time.buffered + delay;
  u64 frames = 0;
  if (total >= (f64)UINT64_MAX)
    frames = UINT64_MAX;
  else if (total > 0.0)
    frames = (u64)total;

  atomic_store_explicit(&out->measured_latency, frames, memory_order_relaxed);
}

//
//
//

/**
 * @brief PipeWire real-time process callback.
 * @details Pulls PCM from the ring into the dequeued PipeWire buffer, pads
 * with silence on underrun, and queues the buffer back. Does not allocate,
 * lock, log, or call user code.
 *
 * @param data The @ref output_conn_t owning the stream.
 */
static void output_process(void *data) {
  output_conn_t *conn = data;
  ham_output_t *out = conn->out;
  struct pw_stream *stream = conn->stream;
  struct pw_buffer *buffer = pw_stream_dequeue_buffer(stream);
  if (!buffer)
    return;

  struct spa_buffer *buf = buffer->buffer;
  if (!buf || buf->n_datas == 0 || !buf->datas[0].data ||
      !buf->datas[0].chunk) {
    pw_stream_queue_buffer(stream, buffer);
    return;
  }

  u32 stride = out->format.channels * (u32)sizeof(f32);
  u32 frames = buf->datas[0].maxsize / stride;
  if (buffer->requested > 0 && buffer->requested < frames)
    frames = (u32)buffer->requested;

  ham_output_pull(out, (f32 *)buf->datas[0].data, frames);
  buf->datas[0].chunk->offset = 0;
  buf->datas[0].chunk->stride = stride;
  buf->datas[0].chunk->size = frames * stride;
  buffer->size = frames;
  pw_stream_queue_buffer(stream, buffer);
  output_update_latency(out, stream);
}

//
//
//

/**
 * @brief Disconnect and destroy one PipeWire backend connection.
 *
 * @param conn The connection to tear down; zeroed afterward.
 */
static void output_backend_release(output_conn_t *conn) {
  if (!conn)
    return;

  struct pw_thread_loop *loop = conn->loop;
  if (loop) {
    if (conn->loop_started) {
      pw_thread_loop_stop(loop);
      conn->loop_started = false;
    }

    pw_thread_loop_lock(loop);
    if (conn->stream) {
      pw_stream_destroy(conn->stream);
      conn->stream = null;
    }

    if (conn->core) {
      pw_core_disconnect(conn->core);
      conn->core = null;
    }

    if (conn->context) {
      pw_context_destroy(conn->context);
      conn->context = null;
    }

    pw_thread_loop_unlock(loop);
    pw_thread_loop_destroy(loop);
    conn->loop = null;
  }

  if (conn->pw_inited) {
    output_pw_release();
    conn->pw_inited = false;
  }

  *conn = (output_conn_t){0};
}

//
//
//

/**
 * @brief Build and connect one PipeWire backend connection.
 *
 * @param out The owning output.
 * @param conn Connection slot to populate, zeroed on failure.
 * @param app_name PipeWire application name.
 * @param stream_name PipeWire stream and node name.
 * @param target Target sink node or serial, or empty to clear.
 * @param inactive True to connect inactive until explicitly activated.
 * @param err Optional error string, or null.
 *
 * @return True when the backend connected, false after releasing it with
 * @p err set.
 */
static b32 output_backend_build(ham_output_t *out, output_conn_t *conn,
                                const cstr *app_name, const cstr *stream_name,
                                const cstr *target, b32 inactive,
                                ham_error_t *err) {
  *conn = (output_conn_t){0};
  conn->out = out;
  conn->connect_state = PW_STREAM_STATE_UNCONNECTED;
  conn->connect_done = false;

  if (!output_pw_acquire()) {
    ham_error_set(err, "failed to initialize PipeWire");
    return false;
  }

  conn->pw_inited = true;
  struct pw_thread_loop *loop = pw_thread_loop_new("ham-output", null);
  if (!loop) {
    output_backend_release(conn);
    ham_error_set(err, "failed to create PipeWire thread loop");
    return false;
  }

  conn->loop = loop;
  pw_thread_loop_lock(loop);
  struct pw_context *context =
      pw_context_new(pw_thread_loop_get_loop(loop), null, 0);
  if (!context) {
    pw_thread_loop_unlock(loop);
    output_backend_release(conn);
    ham_error_set(err, "failed to create PipeWire context");
    return false;
  }

  conn->context = context;
  struct pw_core *core = pw_context_connect(context, null, 0);
  if (!core) {
    pw_thread_loop_unlock(loop);
    output_backend_release(conn);
    ham_error_set(err, "failed to connect to PipeWire");
    return false;
  }

  conn->core = core;
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
      PW_KEY_MEDIA_ROLE, "Music", PW_KEY_NODE_NAME, stream_name,
      PW_KEY_NODE_DESCRIPTION, stream_name, PW_KEY_MEDIA_NAME, stream_name,
      PW_KEY_APP_NAME, app_name, null);
  if (!props) {
    pw_thread_loop_unlock(loop);
    output_backend_release(conn);
    ham_error_set(err, "failed to create PipeWire stream properties");
    return false;
  }

  if (target[0] != '\0' &&
      pw_properties_set(props, PW_KEY_TARGET_OBJECT, target) < 0) {
    pw_properties_free(props);
    pw_thread_loop_unlock(loop);
    output_backend_release(conn);
    ham_error_set(err, "failed to select PipeWire target sink");
    return false;
  }

  struct pw_stream *stream = pw_stream_new(core, stream_name, props);
  if (!stream) {
    pw_thread_loop_unlock(loop);
    output_backend_release(conn);
    ham_error_set(err, "failed to create PipeWire stream");
    return false;
  }

  conn->stream = stream;
  static const struct pw_stream_events events = {
      .version = PW_VERSION_STREAM_EVENTS,
      .state_changed = output_state_changed,
      .process = output_process,
  };

  pw_stream_add_listener(stream, &conn->stream_listener, &events, conn);
  u8 pod_buffer[1024];
  struct spa_pod_builder builder =
      SPA_POD_BUILDER_INIT(pod_buffer, sizeof(pod_buffer));
  struct spa_audio_info_raw info = {0};
  info.format = SPA_AUDIO_FORMAT_F32_LE;
  info.rate = out->format.sample_rate;
  info.channels = out->format.channels;
  output_set_positions(&info, out->format.channels);

  const struct spa_pod *params[1];
  params[0] = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
  if (!params[0]) {
    pw_thread_loop_unlock(loop);
    output_backend_release(conn);
    ham_error_set(err, "failed to build PipeWire format parameters");
    return false;
  }

  enum pw_stream_flags flags = PW_STREAM_FLAG_AUTOCONNECT |
                               PW_STREAM_FLAG_MAP_BUFFERS |
                               PW_STREAM_FLAG_RT_PROCESS;
  if (inactive)
    flags |= PW_STREAM_FLAG_INACTIVE;

  i32 res = pw_stream_connect(stream, PW_DIRECTION_OUTPUT, PW_ID_ANY, flags,
                              params, 1);
  pw_thread_loop_unlock(loop);
  if (res < 0) {
    output_backend_release(conn);
    ham_error_set(err, "failed to connect PipeWire stream");
    return false;
  }

  if (pw_thread_loop_start(loop) < 0) {
    output_backend_release(conn);
    ham_error_set(err, "failed to start PipeWire thread loop");
    return false;
  }

  conn->loop_started = true;
  pw_thread_loop_lock(loop);
  while (!conn->connect_done) {
    i32 wait_res =
        pw_thread_loop_timed_wait(loop, HAM_OUTPUT_CONNECT_TIMEOUT_SEC);
    if (wait_res != 0)
      break;
  }

  b32 connected = conn->connect_done &&
                  conn->connect_state != PW_STREAM_STATE_ERROR &&
                  conn->connect_state != PW_STREAM_STATE_UNCONNECTED;
  pw_thread_loop_unlock(loop);

  if (!connected) {
    output_backend_release(conn);
    ham_error_set(err, "PipeWire output connection failed or timed out");
    return false;
  }

  if (!inactive)
    output_update_latency(out, conn->stream);

  return true;
}

//
//
//

/** @brief Copy a property string truncated to @p dst's capacity. */
static void output_copy_truncated(cstr *dst, u32 cap, const cstr *src) {
  size_t len = strlen(src);
  if (len >= cap)
    len = cap - 1u;
  memcpy(dst, src, len);
  dst[len] = '\0';
}

//
//
//

/** @brief Compare two sinks by display description then node name. */
static i32 output_sink_compare(const ham_sink_t *a, const ham_sink_t *b) {
  i32 cmp = strcmp(a->description, b->description);
  return cmp != 0 ? cmp : strcmp(a->name, b->name);
}

//
//
//

/** @brief Registry global callback that records Audio/Sink nodes. */
static void output_sink_global(void *data, u32 id, u32 permissions,
                               const cstr *type, u32 version,
                               const struct spa_dict *props) {
  (void)id;
  (void)permissions;
  (void)version;
  output_sink_query_t *query = data;
  if (!props || !type || strcmp(type, PW_TYPE_INTERFACE_Node) != 0 ||
      query->count >= HAM_SINK_MAX)
    return;

  const cstr *media = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
  if (!media || strcmp(media, "Audio/Sink") != 0)
    return;

  const cstr *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
  if (!name || !output_copy_text(query->items[query->count].name, name))
    return;

  const cstr *description = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
  if (!description || description[0] == '\0')
    description = spa_dict_lookup(props, PW_KEY_NODE_NICK);
  if (!description || description[0] == '\0')
    description = name;

  output_copy_truncated(query->items[query->count].description,
                        HAM_OUTPUT_NAME_MAX, description);
  query->count++;
}

//
//
//

/** @brief Registry global_remove callback, unused for point-in-time queries. */
static void output_sink_global_remove(void *data, u32 id) {
  (void)data;
  (void)id;
}

//
//
//

/** @brief Core done callback that ends the sink query wait. */
static void output_sink_done(void *data, u32 id, int seq) {
  (void)id;
  output_sink_query_t *query = data;
  if (seq != query->sync_seq)
    return;

  query->done = true;
  if (query->loop)
    pw_thread_loop_signal(query->loop, false);
}

//
//
//

/** @brief Core error callback that aborts the sink query wait. */
static void output_sink_error(void *data, u32 id, int seq, int res,
                              const cstr *message) {
  (void)id;
  (void)seq;
  (void)res;
  (void)message;
  output_sink_query_t *query = data;
  query->failed = true;
  query->done = true;
  if (query->loop)
    pw_thread_loop_signal(query->loop, false);
}

//
//
//

b32 ham_output_open(ham_output_t **out, arena_t *arena,
                    const ham_output_format_t *format, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output handle is null");
    return false;
  }

  *out = null;
  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (!format) {
    ham_error_set(err, "output format is null");
    return false;
  }

  if (format->sample_rate == 0 || format->sample_rate > HAM_MAX_SAMPLE_RATE) {
    ham_error_set(err, "output sample rate is invalid");
    return false;
  }

  if (format->channels == 0 || format->channels > HAM_MAX_CHANNELS) {
    ham_error_set(err, "output channel count is invalid");
    return false;
  }

  ham_output_t *dec = arena_alloc_zeroed(arena, ham_output_t, 1);
  if (!dec) {
    ham_error_set(err, "failed to allocate output");
    return false;
  }

  dec->arena = arena;
  dec->format = *format;
  memcpy(dec->app_name, HAM_OUTPUT_DEFAULT_APP_NAME,
         sizeof(HAM_OUTPUT_DEFAULT_APP_NAME));
  memcpy(dec->stream_name, HAM_OUTPUT_DEFAULT_STREAM_NAME,
         sizeof(HAM_OUTPUT_DEFAULT_STREAM_NAME));
  dec->target[0] = '\0';
  atomic_init(&dec->tap, null);
  u64 samples = (u64)HAM_OUTPUT_RING_FRAMES * format->channels;
  dec->ring = arena_alloc(arena, f32, samples);
  dec->scratch = arena_alloc(arena, f32, samples);

  atomic_init(&dec->head, 0);
  atomic_init(&dec->tail, 0);
  atomic_init(&dec->frames_played, 0);
  atomic_init(&dec->underruns, 0);
  atomic_init(&dec->measured_latency, 0);
  atomic_init(&dec->latency_offset, 0);
  atomic_init(&dec->volume, 1.0f);
  atomic_init(&dec->paused, false);
  u32 fade_frames = (format->sample_rate * HAM_OUTPUT_FADE_MS) / 1000u;
  dec->fade_frames = fade_frames > 1u ? fade_frames : 2u;
  atomic_init(&dec->fade_out_epoch, 0);
  atomic_init(&dec->fade_in_epoch, 0);

  *out = dec;
  return true;
}

b32 ham_output_query_sinks(arena_t *arena, ham_sink_list_t *out,
                           ham_error_t *err) {
  ham_error_clear(err);
  if (out)
    *out = (ham_sink_list_t){0};

  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (!out) {
    ham_error_set(err, "sink list is null");
    return false;
  }

  if (!output_pw_acquire()) {
    ham_error_set(err, "failed to initialize PipeWire");
    return false;
  }

  ham_sink_t *items = arena_alloc_zeroed(arena, ham_sink_t, HAM_SINK_MAX);
  if (!items) {
    output_pw_release();
    ham_error_set(err, "failed to allocate sink list");
    return false;
  }

  output_sink_query_t query = {.items = items};
  struct pw_thread_loop *loop = pw_thread_loop_new("ham-sinks", null);
  if (!loop) {
    output_pw_release();
    ham_error_set(err, "failed to create PipeWire thread loop");
    return false;
  }

  struct pw_context *context = null;
  struct pw_core *core = null;
  struct pw_registry *registry = null;
  struct spa_hook registry_listener = {0};
  struct spa_hook core_listener = {0};
  b32 loop_started = false;
  b32 registry_watching = false;
  b32 core_watching = false;
  b32 ok = false;

  query.loop = loop;
  pw_thread_loop_lock(loop);
  context = pw_context_new(pw_thread_loop_get_loop(loop), null, 0);
  if (!context) {
    pw_thread_loop_unlock(loop);
    goto cleanup;
  }

  core = pw_context_connect(context, null, 0);
  if (!core) {
    pw_thread_loop_unlock(loop);
    goto cleanup;
  }

  pw_thread_loop_unlock(loop);
  if (pw_thread_loop_start(loop) < 0)
    goto cleanup;

  loop_started = true;
  static const struct pw_registry_events registry_events = {
      .version = PW_VERSION_REGISTRY_EVENTS,
      .global = output_sink_global,
      .global_remove = output_sink_global_remove,
  };

  static const struct pw_core_events core_events = {
      .version = PW_VERSION_CORE_EVENTS,
      .done = output_sink_done,
      .error = output_sink_error,
  };

  pw_thread_loop_lock(loop);
  registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
  if (!registry) {
    pw_thread_loop_unlock(loop);
    goto cleanup;
  }

  pw_registry_add_listener(registry, &registry_listener, &registry_events,
                           &query);
  registry_watching = true;
  pw_core_add_listener(core, &core_listener, &core_events, &query);
  core_watching = true;
  query.sync_seq = pw_core_sync(core, PW_ID_CORE, 0);
  if (query.sync_seq < 0) {
    pw_thread_loop_unlock(loop);
    goto cleanup;
  }

  while (!query.done && !query.failed)
    if (pw_thread_loop_timed_wait(loop, HAM_OUTPUT_QUERY_TIMEOUT_SEC) != 0)
      break;

  ok = query.done && !query.failed;
  pw_thread_loop_unlock(loop);

cleanup:
  if (loop_started)
    pw_thread_loop_stop(loop);

  pw_thread_loop_lock(loop);
  if (registry_watching)
    spa_hook_remove(&registry_listener);
  if (core_watching)
    spa_hook_remove(&core_listener);
  if (core)
    pw_core_disconnect(core);
  if (context)
    pw_context_destroy(context);

  pw_thread_loop_unlock(loop);
  pw_thread_loop_destroy(loop);
  output_pw_release();

  if (!ok) {
    ham_error_set(err, "PipeWire sink query failed or timed out");
    return false;
  }

  for (u32 i = 1; i < query.count; i++) {
    ham_sink_t item = query.items[i];
    u32 j = i;
    while (j > 0 && output_sink_compare(&query.items[j - 1], &item) > 0) {
      query.items[j] = query.items[j - 1];
      j--;
    }

    query.items[j] = item;
  }

  out->items = query.count > 0 ? query.items : null;
  out->count = query.count;
  return true;
}

b32 ham_output_set_name(ham_output_t *out, const cstr *app_name,
                        const cstr *stream_name, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return false;
  }

  if (out->active) {
    ham_error_set(err, "output is already started");
    return false;
  }

  cstr next_app[HAM_OUTPUT_NAME_MAX];
  cstr next_stream[HAM_OUTPUT_NAME_MAX];
  if (app_name) {
    if (!output_copy_text(next_app, app_name)) {
      ham_error_set(err, "output application name is invalid");
      return false;
    }
  } else
    memcpy(next_app, HAM_OUTPUT_DEFAULT_APP_NAME,
           sizeof(HAM_OUTPUT_DEFAULT_APP_NAME));

  if (stream_name) {
    if (!output_copy_text(next_stream, stream_name)) {
      ham_error_set(err, "output stream name is invalid");
      return false;
    }
  } else
    memcpy(next_stream, HAM_OUTPUT_DEFAULT_STREAM_NAME,
           sizeof(HAM_OUTPUT_DEFAULT_STREAM_NAME));

  memcpy(out->app_name, next_app, sizeof(next_app));
  memcpy(out->stream_name, next_stream, sizeof(next_stream));
  return true;
}

b32 ham_output_set_target(ham_output_t *out, const cstr *target,
                          ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return false;
  }

  if (out->active) {
    ham_error_set(err, "output is already started");
    return false;
  }

  cstr next[HAM_OUTPUT_NAME_MAX] = {0};
  if (target && target[0] != '\0' && !output_copy_text(next, target)) {
    ham_error_set(err, "output target is invalid");
    return false;
  }

  memcpy(out->target, next, sizeof(next));
  return true;
}

b32 ham_output_start(ham_output_t *out, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return false;
  }

  if (out->active) {
    ham_error_set(err, "output is already started");
    return false;
  }

  if (!output_backend_build(out, &out->conns[0], out->app_name,
                            out->stream_name, out->target, false, err))
    return false;

  out->active = &out->conns[0];
  atomic_store_explicit(&out->paused, false, memory_order_relaxed);
  return true;
}

b32 ham_output_set_paused(ham_output_t *out, b32 paused, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return false;
  }

  b32 want = paused ? true : false;
  output_conn_t *conn = out->active;
  if (!conn) {
    atomic_store_explicit(&out->paused, want, memory_order_relaxed);
    return true;
  }

  if (atomic_load_explicit(&out->paused, memory_order_relaxed) == want)
    return true;

  if (want)
    atomic_store_explicit(&out->paused, true, memory_order_relaxed);

  pw_thread_loop_lock(conn->loop);
  i32 res = pw_stream_set_active(conn->stream, !want);
  pw_thread_loop_unlock(conn->loop);
  if (res < 0) {
    if (want)
      atomic_store_explicit(&out->paused, false, memory_order_relaxed);

    ham_error_set(err, want ? "failed to pause PipeWire stream"
                            : "failed to resume PipeWire stream");
    return false;
  }

  if (!want) {
    atomic_store_explicit(&out->paused, false, memory_order_relaxed);
    output_update_latency(out, conn->stream);
  }

  return true;
}

b32 ham_output_switch(ham_output_t *out, const cstr *app_name,
                      const cstr *stream_name, const cstr *target,
                      ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return false;
  }

  if (!out->active) {
    ham_error_set(err, "output is not started");
    return false;
  }

  cstr next_app[HAM_OUTPUT_NAME_MAX] = {0};
  cstr next_stream[HAM_OUTPUT_NAME_MAX] = {0};
  cstr next_target[HAM_OUTPUT_NAME_MAX] = {0};
  if (app_name) {
    if (!output_copy_text(next_app, app_name)) {
      ham_error_set(err, "output application name is invalid");
      return false;
    }
  } else
    memcpy(next_app, HAM_OUTPUT_DEFAULT_APP_NAME,
           sizeof(HAM_OUTPUT_DEFAULT_APP_NAME));

  if (stream_name) {
    if (!output_copy_text(next_stream, stream_name)) {
      ham_error_set(err, "output stream name is invalid");
      return false;
    }
  } else
    memcpy(next_stream, HAM_OUTPUT_DEFAULT_STREAM_NAME,
           sizeof(HAM_OUTPUT_DEFAULT_STREAM_NAME));

  if (target && target[0] != '\0' && !output_copy_text(next_target, target)) {
    ham_error_set(err, "output target is invalid");
    return false;
  }

  output_conn_t *next =
      out->active == &out->conns[0] ? &out->conns[1] : &out->conns[0];
  if (!output_backend_build(out, next, next_app, next_stream, next_target, true,
                            err))
    return false;

  b32 paused = atomic_load_explicit(&out->paused, memory_order_relaxed);
  output_conn_t *old = out->active;
  pw_thread_loop_lock(old->loop);
  pw_stream_set_active(old->stream, false);
  pw_thread_loop_unlock(old->loop);
  pw_thread_loop_stop(old->loop);
  old->loop_started = false;

  if (!paused) {
    pw_thread_loop_lock(next->loop);
    i32 active_res = pw_stream_set_active(next->stream, true);
    pw_thread_loop_unlock(next->loop);
    if (active_res < 0) {
      if (pw_thread_loop_start(old->loop) == 0) {
        old->loop_started = true;
        pw_thread_loop_lock(old->loop);
        pw_stream_set_active(old->stream, true);
        pw_thread_loop_unlock(old->loop);
      } else {
        output_backend_release(old);
        out->active = null;
      }

      output_backend_release(next);
      ham_error_set(err, "failed to activate PipeWire stream");
      return false;
    }
  }

  out->active = next;
  memcpy(out->app_name, next_app, sizeof(next_app));
  memcpy(out->stream_name, next_stream, sizeof(next_stream));
  memcpy(out->target, next_target, sizeof(next_target));
  output_backend_release(old);
  if (!paused)
    output_update_latency(out, next->stream);

  return true;
}

i32 ham_output_push(ham_output_t *out, const ham_pcm_t *pcm, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return -1;
  }

  if (!pcm || !pcm->samples) {
    ham_error_set(err, "PCM samples are null");
    return -1;
  }

  if (pcm->frames == 0) {
    ham_error_set(err, "PCM has no frames");
    return -1;
  }

  if (pcm->frames > HAM_MAX_FRAMES_PER_READ) {
    ham_error_set(err, "PCM frame count is too large");
    return -1;
  }

  if (pcm->sample_rate == 0 || pcm->sample_rate > HAM_MAX_SAMPLE_RATE) {
    ham_error_set(err, "PCM sample rate is invalid");
    return -1;
  }

  if (pcm->channels == 0 || pcm->channels > HAM_MAX_CHANNELS) {
    ham_error_set(err, "PCM channel count is invalid");
    return -1;
  }

  u64 head = atomic_load_explicit(&out->head, memory_order_relaxed);
  u64 tail = atomic_load_explicit(&out->tail, memory_order_acquire);
  if (head < tail || head - tail > HAM_OUTPUT_RING_FRAMES) {
    ham_error_set(err, "output ring state is invalid");
    return -1;
  }

  u64 free = HAM_OUTPUT_RING_FRAMES - (head - tail);
  if (pcm->sample_rate == out->format.sample_rate &&
      pcm->channels == out->format.channels) {
    if (free < pcm->frames)
      return 0;

    ring_write(out, head, pcm->samples, pcm->frames);
    atomic_store_explicit(&out->head, head + pcm->frames, memory_order_release);
    return (i32)pcm->frames;
  }

  if (!output_configure_swr(out, pcm->sample_rate, pcm->channels, err))
    return -1;

  i32 max_out = swr_get_out_samples(out->swr, (i32)pcm->frames);
  if (max_out < 0) {
    ham_error_set(err, "failed to size output conversion");
    return -1;
  }

  if ((u64)max_out > HAM_OUTPUT_RING_FRAMES) {
    ham_error_set(err, "PCM chunk exceeds output ring capacity");
    return -1;
  }

  if (free < (u64)max_out)
    return 0;

  u8 *out_data[1] = {(u8 *)out->scratch};
  const u8 *in_data[1] = {(const u8 *)pcm->samples};
  i32 converted =
      swr_convert(out->swr, out_data, max_out, in_data, (i32)pcm->frames);
  if (converted < 0) {
    ham_error_set(err, "failed to convert output PCM");
    return -1;
  }

  if (converted > 0)
    ring_write(out, head, out->scratch, (u32)converted);

  atomic_store_explicit(&out->head, head + (u64)converted,
                        memory_order_release);
  return (i32)pcm->frames;
}

void ham_output_pull(ham_output_t *out, f32 *dst, u32 frames) {
  if (!out || !dst || frames == 0)
    return;

  u32 channels = out->format.channels;
  u32 fade_out_epoch =
      atomic_load_explicit(&out->fade_out_epoch, memory_order_acquire);
  if (fade_out_epoch != out->fade_out_seen) {
    out->fade_out_seen = fade_out_epoch;
    out->fade_out_left = out->fade_frames;
    memcpy(out->fade_anchor, out->last_frame, (size_t)channels * sizeof(f32));
  }

  u32 written = 0;
  if (out->fade_out_left > 0) {
    u32 n = htils_min(out->fade_out_left, frames);
    f32 denom = (f32)(out->fade_frames - 1u);
    for (u32 i = 0; i < n; i++) {
      f32 gain = (f32)(out->fade_out_left - i - 1u) / denom;
      f32 *frame = dst + (size_t)i * channels;
      for (u32 ch = 0; ch < channels; ch++)
        frame[ch] = out->fade_anchor[ch] * gain;
    }

    memcpy(out->last_frame, dst + (size_t)(n - 1u) * channels,
           (size_t)channels * sizeof(f32));
    out->fade_out_left -= n;
    written = n;
  }

  u32 fade_in_epoch =
      atomic_load_explicit(&out->fade_in_epoch, memory_order_acquire);
  if (fade_in_epoch != out->fade_in_seen) {
    out->fade_in_seen = fade_in_epoch;
    out->fade_in_left = out->fade_frames;
  }

  u32 copied = 0;
  if (written < frames) {
    u32 need = frames - written;
    f32 *dst_rest = dst + (size_t)written * channels;
    for (;;) {
      u64 head = atomic_load_explicit(&out->head, memory_order_acquire);
      u64 tail = atomic_load_explicit(&out->tail, memory_order_relaxed);
      u64 available = head >= tail ? head - tail : 0;
      if (available > HAM_OUTPUT_RING_FRAMES)
        available = HAM_OUTPUT_RING_FRAMES;

      copied = available < need ? (u32)available : need;
      if (copied == 0)
        break;

      ring_read(out, tail, dst_rest, copied);
      if (atomic_compare_exchange_strong_explicit(
              &out->tail, &tail, tail + copied, memory_order_release,
              memory_order_relaxed)) {
        atomic_fetch_add_explicit(&out->frames_played, copied,
                                  memory_order_relaxed);
        break;
      }
    }

    if (copied > 0) {
      u32 ramp = copied < out->fade_in_left ? copied : out->fade_in_left;
      u32 base = out->fade_frames - out->fade_in_left;
      for (u32 i = 0; i < copied; i++) {
        f32 *frame = dst_rest + (size_t)i * channels;
        if (i < ramp) {
          f32 gain = (f32)(base + i + 1u) / (f32)out->fade_frames;
          for (u32 ch = 0; ch < channels; ch++)
            frame[ch] *= gain;
        }
        memcpy(out->last_frame, frame, (size_t)channels * sizeof(f32));
      }

      out->fade_in_left -= ramp;
      written += copied;
    }
  }

  if (written < frames) {
    memset(dst + (size_t)written * channels, 0,
           (size_t)(frames - written) * channels * sizeof(f32));
    memset(out->last_frame, 0, (size_t)channels * sizeof(f32));
    if (!atomic_load_explicit(&out->paused, memory_order_relaxed))
      atomic_fetch_add_explicit(&out->underruns, 1, memory_order_relaxed);
  }

  f32 volume = atomic_load_explicit(&out->volume, memory_order_relaxed);
  if (volume != 1.0f) {
    u64 samples = (u64)frames * channels;
    for (u64 i = 0; i < samples; i++)
      dst[i] *= volume;
  }

  ham_output_tap_t *tap = atomic_load_explicit(&out->tap, memory_order_acquire);
  if (tap)
    output_tap_write(tap, dst, frames);
}

void ham_output_flush(ham_output_t *out) {
  if (!out)
    return;

  u64 head = atomic_load_explicit(&out->head, memory_order_acquire);
  u64 tail = atomic_load_explicit(&out->tail, memory_order_relaxed);
  if (head > tail)
    atomic_store_explicit(&out->tail, head, memory_order_release);

  if (atomic_load_explicit(&out->frames_played, memory_order_relaxed) > 0)
    atomic_fetch_add_explicit(&out->fade_out_epoch, 1u, memory_order_release);

  atomic_fetch_add_explicit(&out->fade_in_epoch, 1u, memory_order_release);
}

b32 ham_output_stats(const ham_output_t *out, ham_output_stats_t *stats) {
  if (!stats)
    return false;

  *stats = (ham_output_stats_t){0};
  if (!out)
    return false;

  u64 head = atomic_load_explicit(&out->head, memory_order_acquire);
  u64 tail = atomic_load_explicit(&out->tail, memory_order_acquire);
  u64 queued = head >= tail ? head - tail : 0;
  if (queued > HAM_OUTPUT_RING_FRAMES)
    queued = HAM_OUTPUT_RING_FRAMES;

  stats->sample_rate = out->format.sample_rate;
  stats->channels = out->format.channels;
  stats->queued_frames = (u32)queued;
  stats->frames_played =
      atomic_load_explicit(&out->frames_played, memory_order_relaxed);
  stats->underruns =
      atomic_load_explicit(&out->underruns, memory_order_relaxed);

  i32 offset = atomic_load_explicit(&out->latency_offset, memory_order_relaxed);
  u64 measured =
      atomic_load_explicit(&out->measured_latency, memory_order_relaxed);
  u64 latency = measured;
  if (offset >= 0) {
    u64 add = (u64)offset;
    latency = measured > UINT64_MAX - add ? UINT64_MAX : measured + add;
  } else {
    u64 sub = (u64)(-((i64)offset));
    latency = measured > sub ? measured - sub : 0;
  }

  stats->latency_frames = latency;
  stats->measured_latency_frames = measured;
  stats->latency_offset_frames = offset;

  return true;
}

b32 ham_output_set_latency_offset(ham_output_t *out, i32 frames) {
  if (!out)
    return false;

  atomic_store_explicit(&out->latency_offset, frames, memory_order_relaxed);
  return true;
}

b32 ham_output_set_volume(ham_output_t *out, f32 volume) {
  if (!out)
    return false;
  if (!(volume >= 0.0f && volume <= 1.0f))
    return false;

  atomic_store_explicit(&out->volume, volume, memory_order_relaxed);
  return true;
}

b32 ham_output_tap_open(ham_output_t *out, u32 frames, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return false;
  }

  if (frames == 0u || frames > HAM_MAX_FRAMES_PER_READ) {
    ham_error_set(err, "tap frame capacity is invalid");
    return false;
  }

  if (atomic_load_explicit(&out->tap, memory_order_acquire)) {
    ham_error_set(err, "output tap is already open");
    return false;
  }

  if (!out->arena) {
    ham_error_set(err, "output arena is null");
    return false;
  }

  ham_output_tap_t *tap = arena_alloc_zeroed(out->arena, ham_output_tap_t, 1);
  if (!tap) {
    ham_error_set(err, "failed to allocate output tap");
    return false;
  }

  tap->capacity = frames;
  tap->channels = out->format.channels;
  tap->ring = arena_alloc(out->arena, f32, (u64)frames * tap->channels);
  if (!tap->ring) {
    ham_error_set(err, "failed to allocate output tap ring");
    return false;
  }

  atomic_init(&tap->head, 0);
  atomic_init(&tap->tail, 0);
  atomic_store_explicit(&out->tap, tap, memory_order_release);
  return true;
}

i32 ham_output_tap_read(ham_output_t *out, f32 *dst, u32 max_frames,
                        ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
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

  ham_output_tap_t *tap = atomic_load_explicit(&out->tap, memory_order_acquire);
  if (!tap) {
    ham_error_set(err, "output tap is not open");
    return -1;
  }

  u64 head = atomic_load_explicit(&tap->head, memory_order_acquire);
  u64 tail = atomic_load_explicit(&tap->tail, memory_order_relaxed);
  u64 available = head >= tail ? head - tail : 0;
  if (available > tap->capacity)
    available = tap->capacity;

  u32 copy = max_frames;
  if ((u64)copy > available)
    copy = (u32)available;
  if (copy == 0)
    return 0;

  u32 channels = tap->channels;
  u32 pos = (u32)(tail % tap->capacity);
  u32 first = tap->capacity - pos;
  if (first > copy)
    first = copy;

  memcpy(dst, &tap->ring[(size_t)pos * channels],
         (size_t)first * channels * sizeof(f32));
  if (copy > first)
    memcpy(dst + (size_t)first * channels, &tap->ring[0],
           (size_t)(copy - first) * channels * sizeof(f32));

  atomic_store_explicit(&tap->tail, tail + copy, memory_order_release);
  return (i32)copy;
}

void ham_output_tap_clear(ham_output_t *out) {
  if (!out)
    return;

  ham_output_tap_t *tap = atomic_load_explicit(&out->tap, memory_order_acquire);
  if (!tap)
    return;

  u64 head = atomic_load_explicit(&tap->head, memory_order_acquire);
  atomic_store_explicit(&tap->tail, head, memory_order_release);
}

void ham_output_tap_close(ham_output_t *out) {
  if (!out)
    return;

  atomic_store_explicit(&out->tap, null, memory_order_release);
}

void ham_output_stop(ham_output_t *out) {
  if (!out)
    return;

  if (out->active) {
    output_backend_release(out->active);
    out->active = null;
  }

  atomic_store_explicit(&out->measured_latency, 0, memory_order_relaxed);
  atomic_store_explicit(&out->paused, false, memory_order_relaxed);
}

void ham_output_close(ham_output_t *out) {
  if (!out)
    return;

  ham_output_tap_close(out);
  ham_output_stop(out);
  swr_free(&out->swr);

  out->ring = null;
  out->scratch = null;
}
