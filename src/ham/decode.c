/***********************************/

#include <stdio.h>
#include <string.h>

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
#include <libswresample/swresample.h>

#include <ham/decode.h>
#include <ham/error.h>
#include <ham/ffmpeg_types.h>
#include <ham/metadata.h>
#include <ham/types.h>

/***********************************/

#define HAM_AVIO_BUFFER_SIZE 32768
#define HAM_URL_PROBE_BYTES 1048576u
#define HAM_URL_ANALYZE_US 2000000
#define HAM_INITIAL_FRAME_CAPACITY 1024u

/** @brief Borrowed memory position for the custom AVIO callbacks. */
typedef struct ham_memory_io {
  const u8 *bytes; /**< Borrowed encoded bytes. */
  u64 size;        /**< Size of @c bytes in bytes. */
  u64 pos;         /**< Current read position in bytes. */
} ham_memory_io_t;

//
//
//

/** @brief Private decoder state behind @ref ham_decoder_t. */
struct ham_decoder {
  av_format_context_t *fmt_ctx;  /**< Demuxer context. */
  av_io_context_t *avio;         /**< Custom memory AVIO, or null for paths. */
  ham_memory_io_t memory_io;     /**< State for the custom memory AVIO. */
  av_codec_context_t *codec_ctx; /**< Audio decoder context. */
  swr_context_t *swr;            /**< Converter to interleaved f32. */
  av_packet_t *packet;           /**< Reused demuxed packet. */
  av_frame_t *frame;             /**< Reused decoded frame. */
  f32 *pending;                  /**< One converted frame of interleaved f32. */
  u32 pending_capacity;          /**< Capacity of @c pending in frames. */
  u32 pending_frames;            /**< Valid frames in @c pending. */
  u32 pending_pos;               /**< Next unread frame in @c pending. */
  u32 channels;                  /**< Native channel count. */
  u32 sample_rate;               /**< Native sample rate in Hz. */
  u32 audio_stream;              /**< Selected audio stream index. */
  u64 next_start;          /**< Fallback frame position when pts is absent. */
  u64 frame_start;         /**< Native frame position of the last frame. */
  av_rational_t time_base; /**< Selected stream time base. */
  i64 stream_start;        /**< Stream start timestamp in @c time_base. */
  av_sample_format_t input_format; /**< Decoder output sample format. */
  b32 packet_ready;                /**< True when @c packet waits to be sent. */
  b32 draining;                    /**< True after EOF is sent to the codec. */
  b32 eof;                         /**< True after the codec reached EOF. */
  b32 seekable;                    /**< True when the source is seekable. */
  ham_stream_info_t info;  /**< Snapshot returned by ham_decoder_info. */
  ham_metadata_t metadata; /**< Snapshot returned by ham_decoder_metadata. */
};

//
//
//

/**
 * @brief Read encoded bytes from a memory source.
 *
 * @param opaque The @ref ham_memory_io_t for this decoder.
 * @param buf Destination buffer.
 * @param buf_size Writable bytes in @p buf.
 *
 * @return Bytes copied, or a negative AVERROR value.
 */
static i32 memory_read_cb(void *opaque, u8 *buf, i32 buf_size) {
  ham_memory_io_t *io = opaque;
  if (!io || !buf || buf_size <= 0)
    return AVERROR(EINVAL);

  if (io->pos >= io->size)
    return AVERROR_EOF;

  u64 remaining = io->size - io->pos;
  i64 want = (i64)buf_size;
  if ((u64)want > remaining)
    want = (i64)remaining;

  memcpy(buf, io->bytes + (size_t)io->pos, (size_t)want);
  io->pos += (u64)want;
  return (i32)want;
}

//
//
//

/**
 * @brief Seek a memory source.
 *
 * @param opaque The @ref ham_memory_io_t for this decoder.
 * @param offset Signed byte offset.
 * @param whence SEEK_SET, SEEK_CUR, SEEK_END, AVSEEK_SIZE, or AVSEEK_FORCE.
 *
 * @return The new byte position, the size for AVSEEK_SIZE, or a negative
 * AVERROR value.
 */
static i64 memory_seek_cb(void *opaque, i64 offset, i32 whence) {
  ham_memory_io_t *io = opaque;
  if (!io)
    return AVERROR(EINVAL);

  i32 mode = whence & ~AVSEEK_FORCE;
  if (mode == AVSEEK_SIZE) {
    if (io->size > (u64)INT64_MAX)
      return AVERROR(EINVAL);
    return (i64)io->size;
  }

  i64 base = 0;
  switch (mode) {
  case SEEK_SET:
    base = 0;
    break;

  case SEEK_CUR:
    base = (i64)io->pos;
    break;

  case SEEK_END:
    if (io->size > (u64)INT64_MAX)
      return AVERROR(EINVAL);

    base = (i64)io->size;
    break;

  default:
    return AVERROR(EINVAL);
  }

  if (offset > 0 && base > INT64_MAX - offset)
    return AVERROR(EINVAL);
  if (offset < 0 && base < INT64_MIN - offset)
    return AVERROR(EINVAL);

  i64 target = base + offset;
  if (target < 0 || (u64)target > io->size)
    return AVERROR(EINVAL);

  io->pos = (u64)target;
  return target;
}

//
//
//

/**
 * @brief Release all FFmpeg and heap resources held by a decoder.
 *
 * @param dec The decoder to tear down; may be null.
 */
static void decoder_release(ham_decoder_t *dec) {
  if (!dec)
    return;

  if (dec->fmt_ctx)
    avformat_close_input(&dec->fmt_ctx);

  if (dec->avio) {
    av_freep(&dec->avio->buffer);
    avio_context_free(&dec->avio);
  }

  if (dec->frame)
    av_frame_free(&dec->frame);

  if (dec->packet)
    av_packet_free(&dec->packet);

  if (dec->swr)
    swr_free(&dec->swr);

  if (dec->codec_ctx)
    avcodec_free_context(&dec->codec_ctx);

  memset(dec, 0, sizeof(*dec));
}

//
//
//

/**
 * @brief Report whether VOD adaptive streams can seek through their manifest.
 *
 * @details HLS and DASH VOD demuxers seek by reloading segments even when
 * segment URLs report no byte-range seekability. Live manifests have no known
 * duration and stay non-seekable.
 *
 * @param ctx Demuxer context.
 *
 * @return True when the stream is a seekable manifest VOD.
 */
static b32 decoder_manifest_seekable(const av_format_context_t *ctx) {
  if (!ctx || !ctx->iformat || !ctx->iformat->name)
    return false;
  if (strcmp(ctx->iformat->name, "hls") != 0 &&
      strcmp(ctx->iformat->name, "dash") != 0)
    return false;
  return ctx->duration != AV_NOPTS_VALUE && ctx->duration > 0;
}

//
//
//

/**
 * @brief Decode and convert the next frame into the pending buffer.
 *
 * @details Uses the send/receive API, drains the decoder after demux EOF,
 * converts one decoded frame to interleaved f32 through libswresample, and
 * records the frame's native starting position in @c dec->frame_start.
 *
 * @param dec The decoder to advance.
 * @param err Optional error string, or null.
 *
 * @return 1 when a frame was converted, 0 at EOF, -1 on error with @p err
 * set.
 */
static i32 decoder_decode_frame(ham_decoder_t *dec, ham_error_t *err) {
  for (;;) {
    i32 ret = avcodec_receive_frame(dec->codec_ctx, dec->frame);
    if (ret == 0) {
      if (dec->frame->nb_samples <= 0) {
        ham_error_set(err, "decoded frame is empty");
        av_frame_unref(dec->frame);
        return -1;
      }

      if ((u32)dec->frame->nb_samples > HAM_MAX_FRAMES_PER_READ) {
        ham_error_set(err, "decoded frame is too large");
        av_frame_unref(dec->frame);
        return -1;
      }

      if (dec->frame->format != (i32)dec->input_format) {
        ham_error_set(err, "decoder output format changed");
        av_frame_unref(dec->frame);
        return -1;
      }

      u32 frames = (u32)dec->frame->nb_samples;
      if (!dec->pending || frames > dec->pending_capacity) {
        ham_error_set(err, "decoded frame is too large");
        av_frame_unref(dec->frame);
        return -1;
      }

      u8 *out = (u8 *)dec->pending;
      i32 converted = swr_convert(dec->swr, &out, (i32)frames,
                                  (const u8 *const *)dec->frame->extended_data,
                                  (i32)frames);
      if (converted < 0) {
        ham_error_set(err, "failed to convert audio samples");
        av_frame_unref(dec->frame);
        return -1;
      }

      if ((u32)converted != frames) {
        ham_error_set(err, "resampler produced a short frame");
        av_frame_unref(dec->frame);
        return -1;
      }

      u64 start = dec->next_start;
      i64 pts = dec->frame->best_effort_timestamp;
      if (pts == AV_NOPTS_VALUE)
        pts = dec->frame->pts;

      if (pts != AV_NOPTS_VALUE) {
        u64 relative = 0;
        if (pts > dec->stream_start) {
          relative = (u64)pts - (u64)dec->stream_start;
          if (relative > (u64)INT64_MAX)
            relative = (u64)INT64_MAX;
        }

        i64 scaled = av_rescale_q((i64)relative, dec->time_base,
                                  (AVRational){1, (i32)dec->sample_rate});
        start = scaled > 0 ? (u64)scaled : 0;
      }

      dec->frame_start = start;
      dec->next_start = start + frames;
      dec->pending_frames = frames;
      dec->pending_pos = 0;
      av_frame_unref(dec->frame);
      return 1;
    }

    if (ret == AVERROR_EOF) {
      dec->eof = true;
      return 0;
    }

    if (ret != AVERROR(EAGAIN)) {
      ham_error_set(err, "failed to decode audio");
      return -1;
    }

    if (dec->draining) {
      ham_error_set(err, "decoder flush stalled");
      return -1;
    }

    if (!dec->packet_ready) {
      i32 read = av_read_frame(dec->fmt_ctx, dec->packet);
      if (read == AVERROR_EOF) {
        i32 sent = avcodec_send_packet(dec->codec_ctx, null);
        if (sent == 0 || sent == AVERROR_EOF) {
          dec->draining = true;
          continue;
        }

        if (sent == AVERROR(EAGAIN))
          continue;

        ham_error_set(err, "failed to drain audio decoder");
        return -1;
      }

      if (read < 0) {
        ham_error_set(err, "failed to read audio packet");
        return -1;
      }

      if ((u32)dec->packet->stream_index != dec->audio_stream) {
        av_packet_unref(dec->packet);
        continue;
      }

      dec->packet_ready = true;
    }

    i32 sent = avcodec_send_packet(dec->codec_ctx, dec->packet);
    if (sent == 0) {
      av_packet_unref(dec->packet);
      dec->packet_ready = false;
      continue;
    }

    if (sent == AVERROR(EAGAIN))
      continue;

    av_packet_unref(dec->packet);
    dec->packet_ready = false;
    ham_error_set(err, "failed to send audio packet");
    return -1;
  }
}

//
//
//

b32 ham_decoder_open(ham_decoder_t **out, arena_t *arena,
                     const ham_source_t *source, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "decoder output is null");
    return false;
  }

  *out = null;
  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (!source) {
    ham_error_set(err, "source is null");
    return false;
  }

  if (source->kind == HAM_SOURCE_MEMORY) {
    if (!source->data.memory.bytes || source->data.memory.size == 0) {
      ham_error_set(err, "memory source is invalid");
      return false;
    }
  } else if (source->kind == HAM_SOURCE_PATH) {
    if (!source->data.path.path || source->data.path.path[0] == '\0') {
      ham_error_set(err, "source path is invalid");
      return false;
    }
  } else if (source->kind == HAM_SOURCE_URL) {
    if (!source->data.url.url || source->data.url.url[0] == '\0' ||
        source->data.url.timeout_ms == 0) {
      ham_error_set(err, "source url is invalid");
      return false;
    }

    if (source->data.url.headers && source->data.url.headers[0] == '\0') {
      ham_error_set(err, "source headers are invalid");
      return false;
    }
  } else {
    ham_error_set(err, "source kind is unknown");
    return false;
  }

  ham_decoder_t *dec = arena_alloc_zeroed(arena, ham_decoder_t, 1);
  if (source->kind == HAM_SOURCE_MEMORY) {
    dec->memory_io.bytes = source->data.memory.bytes;
    dec->memory_io.size = source->data.memory.size;

    u8 *buffer = av_malloc(HAM_AVIO_BUFFER_SIZE);
    if (!buffer) {
      ham_error_set(err, "failed to allocate input buffer");
      goto fail;
    }

    dec->avio =
        avio_alloc_context(buffer, HAM_AVIO_BUFFER_SIZE, 0, &dec->memory_io,
                           memory_read_cb, null, memory_seek_cb);
    if (!dec->avio) {
      av_free(buffer);
      ham_error_set(err, "failed to allocate input context");
      goto fail;
    }

    dec->avio->seekable = AVIO_SEEKABLE_NORMAL;
    dec->fmt_ctx = avformat_alloc_context();
    if (!dec->fmt_ctx) {
      ham_error_set(err, "failed to allocate demuxer context");
      goto fail;
    }

    dec->fmt_ctx->pb = dec->avio;
    dec->fmt_ctx->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&dec->fmt_ctx, null, null, null) < 0) {
      ham_error_set(err, "failed to open memory source");
      goto fail;
    }
  } else if (source->kind == HAM_SOURCE_PATH) {
    if (avformat_open_input(&dec->fmt_ctx, source->data.path.path, null, null) <
        0) {
      ham_error_set(err, "failed to open source path");
      goto fail;
    }
  } else {
    dec->fmt_ctx = avformat_alloc_context();
    if (!dec->fmt_ctx) {
      ham_error_set(err, "failed to allocate demuxer context");
      goto fail;
    }

    dec->fmt_ctx->probesize = HAM_URL_PROBE_BYTES;
    dec->fmt_ctx->max_analyze_duration = HAM_URL_ANALYZE_US;

    av_dictionary_t *options = null;
    i32 option_result = 0;
    if (source->data.url.headers)
      option_result =
          av_dict_set(&options, "headers", source->data.url.headers, 0);

    if (option_result >= 0) {
      u64 timeout_us = (u64)source->data.url.timeout_ms * 1000u;
      option_result =
          av_dict_set_int(&options, "rw_timeout", (i64)timeout_us, 0);
    }

    if (option_result < 0) {
      av_dict_free(&options);
      ham_error_set(err, "failed to configure source url options");
      goto fail;
    }

    i32 opened = avformat_open_input(&dec->fmt_ctx, source->data.url.url, null,
                                     &options);
    av_dict_free(&options);
    if (opened < 0) {
      ham_error_set(err, "failed to open source url");
      goto fail;
    }
  }

  if (avformat_find_stream_info(dec->fmt_ctx, null) < 0) {
    ham_error_set(err, "failed to read stream information");
    goto fail;
  }

  i32 stream_index =
      av_find_best_stream(dec->fmt_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, null, 0);
  if (stream_index < 0) {
    ham_error_set(err, "no audio stream found");
    goto fail;
  }

  dec->audio_stream = (u32)stream_index;
  AVStream *stream = dec->fmt_ctx->streams[stream_index];
  const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
  if (!codec) {
    ham_error_set(err, "audio codec is not supported");
    goto fail;
  }

  dec->codec_ctx = avcodec_alloc_context3(codec);
  if (!dec->codec_ctx) {
    ham_error_set(err, "failed to allocate decoder context");
    goto fail;
  }

  if (avcodec_parameters_to_context(dec->codec_ctx, stream->codecpar) < 0) {
    ham_error_set(err, "failed to copy audio parameters");
    goto fail;
  }

  if (dec->codec_ctx->ch_layout.nb_channels <= 0 ||
      dec->codec_ctx->ch_layout.nb_channels > (i32)HAM_MAX_CHANNELS) {
    ham_error_set(err, "invalid audio channel count");
    goto fail;
  }

  if (dec->codec_ctx->sample_rate <= 0 ||
      dec->codec_ctx->sample_rate > (i32)HAM_MAX_SAMPLE_RATE) {
    ham_error_set(err, "invalid audio sample rate");
    goto fail;
  }

  if (dec->codec_ctx->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
    i32 channels = dec->codec_ctx->ch_layout.nb_channels;
    av_channel_layout_uninit(&dec->codec_ctx->ch_layout);
    av_channel_layout_default(&dec->codec_ctx->ch_layout, channels);
  }

  dec->channels = (u32)dec->codec_ctx->ch_layout.nb_channels;
  dec->sample_rate = (u32)dec->codec_ctx->sample_rate;
  dec->time_base = stream->time_base;

  if (stream->start_time != AV_NOPTS_VALUE)
    dec->stream_start = stream->start_time;
  else if (dec->fmt_ctx->start_time != AV_NOPTS_VALUE)
    dec->stream_start =
        av_rescale_q(dec->fmt_ctx->start_time, AV_TIME_BASE_Q, dec->time_base);

  u64 pending_samples = (u64)HAM_MAX_FRAMES_PER_READ * (u64)dec->channels;
  if (pending_samples / (u64)dec->channels != (u64)HAM_MAX_FRAMES_PER_READ) {
    ham_error_set(err, "decoded frame buffer is too large");
    goto fail;
  }

  dec->pending = arena_alloc(arena, f32, pending_samples);
  if (!dec->pending) {
    ham_error_set(err, "failed to allocate frame buffer");
    goto fail;
  }

  dec->pending_capacity = HAM_MAX_FRAMES_PER_READ;
  if (avcodec_open2(dec->codec_ctx, codec, null) < 0) {
    ham_error_set(err, "failed to open audio decoder");
    goto fail;
  }

  if (dec->codec_ctx->sample_fmt == AV_SAMPLE_FMT_NONE) {
    ham_error_set(err, "decoder has no sample format");
    goto fail;
  }

  dec->input_format = dec->codec_ctx->sample_fmt;
  if (swr_alloc_set_opts2(
          &dec->swr, &dec->codec_ctx->ch_layout, AV_SAMPLE_FMT_FLT,
          (i32)dec->sample_rate, &dec->codec_ctx->ch_layout,
          dec->codec_ctx->sample_fmt, (i32)dec->sample_rate, 0, null) < 0 ||
      swr_init(dec->swr) < 0) {
    ham_error_set(err, "failed to initialize audio converter");
    goto fail;
  }

  dec->packet = av_packet_alloc();
  dec->frame = av_frame_alloc();
  if (!dec->packet || !dec->frame) {
    ham_error_set(err, "failed to allocate decode buffers");
    goto fail;
  }

  dec->info.sample_rate = dec->sample_rate;
  dec->info.channels = dec->channels;

  const cstr *codec_name = avcodec_get_name(dec->codec_ctx->codec_id);
  if (codec_name)
    snprintf(dec->info.codec, sizeof(dec->info.codec), "%s", codec_name);

  cstr layout[128];
  i32 layout_len = av_channel_layout_describe(&dec->codec_ctx->ch_layout,
                                              layout, sizeof(layout));
  if (layout_len >= 0 && (size_t)layout_len < sizeof(dec->info.channel_layout))
    memcpy(dec->info.channel_layout, layout, (size_t)layout_len + 1);
  else
    snprintf(dec->info.channel_layout, sizeof(dec->info.channel_layout), "%uch",
             (i32)dec->channels);

  if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0) {
    i64 frames = av_rescale_q(stream->duration, stream->time_base,
                              (AVRational){1, (i32)dec->sample_rate});
    if (frames > 0) {
      dec->info.duration_frames = (u64)frames;
      dec->info.has_duration = true;
    }
  }

  if (!dec->info.has_duration && dec->fmt_ctx->duration != AV_NOPTS_VALUE &&
      dec->fmt_ctx->duration > 0) {
    i64 frames =
        av_rescale_q(dec->fmt_ctx->duration, (AVRational){1, AV_TIME_BASE},
                     (AVRational){1, (i32)dec->sample_rate});
    if (frames > 0) {
      dec->info.duration_frames = (u64)frames;
      dec->info.has_duration = true;
    }
  }

  dec->seekable = (dec->fmt_ctx->pb &&
                   (dec->fmt_ctx->pb->seekable & AVIO_SEEKABLE_NORMAL) != 0) ||
                  decoder_manifest_seekable(dec->fmt_ctx);
  dec->info.seekable = dec->seekable;

  ham_metadata_capture(dec->fmt_ctx, dec->audio_stream, dec->sample_rate,
                       dec->channels, arena, &dec->metadata);

  *out = dec;
  return true;

fail:
  decoder_release(dec);
  return false;
}

b32 ham_decoder_info(const ham_decoder_t *dec, ham_stream_info_t *out) {
  if (!out)
    return false;

  *out = (ham_stream_info_t){0};
  if (!dec)
    return false;

  *out = dec->info;
  return true;
}

b32 ham_decoder_metadata(const ham_decoder_t *dec, ham_metadata_t *out) {
  if (!out)
    return false;

  *out = (ham_metadata_t){0};
  if (!dec)
    return false;

  *out = dec->metadata;
  return true;
}

i32 ham_decoder_read(ham_decoder_t *dec, f32 *pcm, u32 max_frames,
                     ham_error_t *err) {
  ham_error_clear(err);
  if (!dec) {
    ham_error_set(err, "decoder is null");
    return -1;
  }

  if (!pcm) {
    ham_error_set(err, "pcm buffer is null");
    return -1;
  }

  if (max_frames == 0 || max_frames > HAM_MAX_FRAMES_PER_READ) {
    ham_error_set(err, "invalid max frames");
    return -1;
  }

  u32 filled = 0;
  while (filled < max_frames) {
    if (dec->pending_pos < dec->pending_frames) {
      u32 available = dec->pending_frames - dec->pending_pos;
      u32 take = max_frames - filled;
      if (take > available)
        take = available;

      size_t samples = (size_t)take * (size_t)dec->channels;
      memcpy(pcm + (size_t)filled * (size_t)dec->channels,
             dec->pending + (size_t)dec->pending_pos * (size_t)dec->channels,
             samples * sizeof(f32));
      filled += take;
      dec->pending_pos += take;
      continue;
    }

    if (dec->eof)
      break;

    i32 got = decoder_decode_frame(dec, err);
    if (got < 0)
      return -1;
    if (got == 0)
      break;
  }

  return (i32)filled;
}

b32 ham_decoder_seek(ham_decoder_t *dec, u64 frame, u64 *actual_frame,
                     ham_error_t *err) {
  ham_error_clear(err);
  if (actual_frame)
    *actual_frame = 0;

  if (!dec) {
    ham_error_set(err, "decoder is null");
    return false;
  }

  if (!dec->seekable) {
    ham_error_set(err, "source is not seekable");
    return false;
  }

  if (frame > (u64)INT64_MAX) {
    ham_error_set(err, "seek target is out of range");
    return false;
  }

  if (dec->info.has_duration && frame > dec->info.duration_frames) {
    ham_error_set(err, "seek target is past end of stream");
    return false;
  }

  i64 relative = av_rescale_q(
      (i64)frame, (AVRational){1, (i32)dec->sample_rate}, dec->time_base);
  if (relative < 0) {
    ham_error_set(err, "seek target is out of range");
    return false;
  }

  if (dec->stream_start > INT64_MAX - relative) {
    ham_error_set(err, "seek target is out of range");
    return false;
  }

  i64 timestamp = dec->stream_start + relative;
  if (av_seek_frame(dec->fmt_ctx, (i32)dec->audio_stream, timestamp,
                    AVSEEK_FLAG_BACKWARD) < 0) {
    ham_error_set(err, "failed to seek source");
    return false;
  }

  avcodec_flush_buffers(dec->codec_ctx);
  av_packet_unref(dec->packet);
  dec->packet_ready = false;
  swr_close(dec->swr);
  if (swr_init(dec->swr) < 0) {
    ham_error_set(err, "failed to reset audio converter");
    return false;
  }

  dec->pending_frames = 0;
  dec->pending_pos = 0;
  dec->draining = false;
  dec->eof = false;
  dec->next_start = frame;

  u64 actual = frame;
  for (;;) {
    i32 got = decoder_decode_frame(dec, err);
    if (got < 0)
      return false;

    if (got == 0) {
      if (dec->info.has_duration && frame == dec->info.duration_frames) {
        actual = frame;
        break;
      }

      ham_error_set(err, "seek target is past end of stream");
      return false;
    }

    u64 start = dec->frame_start;
    u64 count = dec->pending_frames;

    if (start <= frame && count <= frame - start) {
      dec->pending_frames = 0;
      continue;
    }

    if (start < frame) {
      dec->pending_pos = (u32)(frame - start);
      actual = frame;
    } else {
      dec->pending_pos = 0;
      actual = start;
    }

    break;
  }

  if (actual_frame)
    *actual_frame = actual;

  return true;
}

void ham_decoder_close(ham_decoder_t *dec) { decoder_release(dec); }
