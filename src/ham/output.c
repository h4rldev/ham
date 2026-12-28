/***********************************/

#include <htils/math.h>
#include <stdatomic.h>
#include <string.h>

#include <htils/arena.h>
#include <htils/atomic_types.h>
#include <htils/basictypes.h>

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
#define HAM_OUTPUT_FADE_MS 5u

/** @brief Private output state behind @ref ham_output_t. */
struct ham_output {
  ham_output_format_t format; /**< Requested device format. */
  f32 *ring;                  /**< Interleaved F32LE ring storage. */
  f32 *scratch;               /**< Converted chunk before ring copy. */
  swr_context_t *swr;         /**< Converter from caller PCM to device. */
  u32 swr_rate;               /**< Input rate configured in @c swr. */
  u32 swr_channels;           /**< Input channels configured in @c swr. */
  atomic_u64 head;            /**< Monotonic frames written by producer. */
  atomic_u64 tail;            /**< Monotonic frames consumed by pull. */
  atomic_u64 frames_played;   /**< Real frames pulled from the ring. */
  atomic_u64 underruns;       /**< Pulls that had to fill silence. */
  atomic_u32 fade_out_epoch;  /**< Bumped when a flush should fade out. */
  atomic_u32 fade_in_epoch;   /**< Bumped on every flush to fade in. */
  u32 fade_frames;            /**< De-click ramp length in output frames. */
  u32 fade_out_seen;          /**< Last fade-out epoch pull observed. */
  u32 fade_in_seen;           /**< Last fade-in epoch pull observed. */
  u32 fade_out_left;          /**< Frames left in the current fade-out. */
  u32 fade_in_left;           /**< Frames left in the current fade-in. */
  f32 fade_anchor[HAM_MAX_CHANNELS];  /**< Last frame before fade-out began. */
  f32 last_frame[HAM_MAX_CHANNELS];   /**< Last output frame, for fading. */
  struct pw_thread_loop *loop;        /**< PipeWire thread loop, or null. */
  struct pw_context *context;         /**< PipeWire context, or null. */
  struct pw_core *core;               /**< PipeWire core, or null. */
  struct pw_stream *stream;           /**< Playback stream, or null. */
  struct spa_hook stream_listener;    /**< Stream event hook. */
  enum pw_stream_state connect_state; /**< Last reported stream state. */
  b32 connect_done;                   /**< True once connect wait can end. */
  b32 loop_started;                   /**< True while the thread loop runs. */
  b32 pw_inited; /**< True while this output holds pw_init. */
};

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
 * @param data The @ref ham_output_t owning the stream.
 * @param old Previous stream state.
 * @param state New stream state.
 * @param error Optional PipeWire error text.
 */
static void output_state_changed(void *data, enum pw_stream_state old,
                                 enum pw_stream_state state,
                                 const cstr *error) {
  (void)old;
  (void)error;

  ham_output_t *out = data;
  out->connect_state = state;
  if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_PAUSED ||
      state == PW_STREAM_STATE_STREAMING) {
    out->connect_done = true;
    if (out->loop)
      pw_thread_loop_signal(out->loop, false);
  }
}

//
//
//

/**
 * @brief PipeWire real-time process callback.
 *
 * @details Pulls PCM from the ring into the dequeued PipeWire buffer, pads
 * with silence on underrun, and queues the buffer back. Does not allocate,
 * lock, log, or call user code.
 *
 * @param data The @ref ham_output_t owning the stream.
 */
static void output_process(void *data) {
  ham_output_t *out = data;
  struct pw_stream *stream = out->stream;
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
}

//
//
//

/**
 * @brief Disconnect and destroy PipeWire backend objects.
 *
 * @param out The output to tear down.
 */
static void output_backend_release(ham_output_t *out) {
  struct pw_thread_loop *loop = out->loop;
  if (loop) {
    if (out->loop_started) {
      pw_thread_loop_stop(loop);
      out->loop_started = false;
    }

    pw_thread_loop_lock(loop);
    if (out->stream) {
      pw_stream_destroy(out->stream);
      out->stream = null;
    }

    if (out->core) {
      pw_core_disconnect(out->core);
      out->core = null;
    }

    if (out->context) {
      pw_context_destroy(out->context);
      out->context = null;
    }

    pw_thread_loop_unlock(loop);
    pw_thread_loop_destroy(loop);
    out->loop = null;
    out->connect_done = false;
  }

  if (out->pw_inited) {
    pw_deinit();
    out->pw_inited = false;
  }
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

  dec->format = *format;
  u64 samples = (u64)HAM_OUTPUT_RING_FRAMES * format->channels;
  dec->ring = arena_alloc(arena, f32, samples);
  dec->scratch = arena_alloc(arena, f32, samples);

  atomic_init(&dec->head, 0);
  atomic_init(&dec->tail, 0);
  atomic_init(&dec->frames_played, 0);
  atomic_init(&dec->underruns, 0);
  u32 fade_frames = (format->sample_rate * HAM_OUTPUT_FADE_MS) / 1000u;
  dec->fade_frames = fade_frames > 1u ? fade_frames : 2u;
  atomic_init(&dec->fade_out_epoch, 0);
  atomic_init(&dec->fade_in_epoch, 0);

  *out = dec;
  return true;
}

b32 ham_output_start(ham_output_t *out, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "output is null");
    return false;
  }

  if (out->loop) {
    ham_error_set(err, "output is already started");
    return false;
  }

  out->connect_done = false;
  out->connect_state = PW_STREAM_STATE_UNCONNECTED;

  pw_init(null, null);
  out->pw_inited = true;

  struct pw_thread_loop *loop = pw_thread_loop_new("ham-output", null);
  if (!loop) {
    output_backend_release(out);
    ham_error_set(err, "failed to create PipeWire thread loop");
    return false;
  }

  out->loop = loop;
  pw_thread_loop_lock(loop);
  struct pw_context *context =
      pw_context_new(pw_thread_loop_get_loop(loop), null, 0);
  if (!context) {
    pw_thread_loop_unlock(loop);
    output_backend_release(out);
    ham_error_set(err, "failed to create PipeWire context");
    return false;
  }

  out->context = context;
  struct pw_core *core = pw_context_connect(context, null, 0);
  if (!core) {
    pw_thread_loop_unlock(loop);
    output_backend_release(out);
    ham_error_set(err, "failed to connect to PipeWire");
    return false;
  }

  out->core = core;
  struct pw_properties *props = pw_properties_new(
      PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
      PW_KEY_MEDIA_ROLE, "Music", PW_KEY_NODE_NAME, "ham-output",
      PW_KEY_APP_NAME, "ham", null);
  if (!props) {
    pw_thread_loop_unlock(loop);
    output_backend_release(out);
    ham_error_set(err, "failed to create PipeWire stream properties");
    return false;
  }

  struct pw_stream *stream = pw_stream_new(core, "ham output", props);
  if (!stream) {
    pw_thread_loop_unlock(loop);
    output_backend_release(out);
    ham_error_set(err, "failed to create PipeWire stream");
    return false;
  }

  out->stream = stream;
  static const struct pw_stream_events events = {
      .version = PW_VERSION_STREAM_EVENTS,
      .state_changed = output_state_changed,
      .process = output_process,
  };

  pw_stream_add_listener(stream, &out->stream_listener, &events, out);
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
    output_backend_release(out);
    ham_error_set(err, "failed to build PipeWire format parameters");
    return false;
  }

  i32 res = pw_stream_connect(stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                              PW_STREAM_FLAG_AUTOCONNECT |
                                  PW_STREAM_FLAG_MAP_BUFFERS |
                                  PW_STREAM_FLAG_RT_PROCESS,
                              params, 1);
  pw_thread_loop_unlock(loop);
  if (res < 0) {
    output_backend_release(out);
    ham_error_set(err, "failed to connect PipeWire stream");
    return false;
  }

  if (pw_thread_loop_start(loop) < 0) {
    output_backend_release(out);
    ham_error_set(err, "failed to start PipeWire thread loop");
    return false;
  }

  out->loop_started = true;
  pw_thread_loop_lock(loop);
  while (!out->connect_done) {
    i32 wait_res =
        pw_thread_loop_timed_wait(loop, HAM_OUTPUT_CONNECT_TIMEOUT_SEC);
    if (wait_res != 0)
      break;
  }

  b32 connected = out->connect_done &&
                  out->connect_state != PW_STREAM_STATE_ERROR &&
                  out->connect_state != PW_STREAM_STATE_UNCONNECTED;
  pw_thread_loop_unlock(loop);

  if (!connected) {
    output_backend_release(out);
    ham_error_set(err, "PipeWire output connection failed or timed out");
    return false;
  }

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
    atomic_fetch_add_explicit(&out->underruns, 1, memory_order_relaxed);
  }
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

  return true;
}

void ham_output_stop(ham_output_t *out) {
  if (!out)
    return;

  output_backend_release(out);
}

void ham_output_close(ham_output_t *out) {
  if (!out)
    return;

  output_backend_release(out);
  swr_free(&out->swr);

  out->ring = null;
  out->scratch = null;
}
