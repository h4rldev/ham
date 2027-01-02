/***********************************/

#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <time.h>

#include <htils/arena.h>
#include <htils/basictypes.h>
#include <htils/thread.h>

#include <libavutil/log.h>

#include <ham/output.h>
#include <ham/player.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

/** Frames in the 5ms de-click ramp at the 8kHz test rate. */
#define PLAYER_TEST_FADE_FRAMES 40u

/** Frames in the 8-frame next-track fixture. */
#define NEXT_FIXTURE_FRAMES 8u

/** Cross-fade length that exceeds HAM_MAX_FRAMES_PER_READ for push slicing. */
#define LONG_FADE_FRAMES 66000u

/** Frames in the generated long WAV fixture. */
#define LONG_WAV_FRAMES 70000u

/**
 * @brief Embedded 16-frame 8 kHz stereo 16-bit WAV fixture for player tests.
 */
static const u8 wav_fixture[] = {
    0x52, 0x49, 0x46, 0x46, 0x64, 0x00, 0x00, 0x00, 0x57, 0x41, 0x56, 0x45,
    0x66, 0x6d, 0x74, 0x20, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00,
    0x40, 0x1f, 0x00, 0x00, 0x00, 0x7d, 0x00, 0x00, 0x04, 0x00, 0x10, 0x00,
    0x64, 0x61, 0x74, 0x61, 0x40, 0x00, 0x00, 0x00, 0xc0, 0xe0, 0x40, 0x1f,
    0xa8, 0xe4, 0x4c, 0x1d, 0x90, 0xe8, 0x58, 0x1b, 0x78, 0xec, 0x64, 0x19,
    0x60, 0xf0, 0x70, 0x17, 0x48, 0xf4, 0x7c, 0x15, 0x30, 0xf8, 0x88, 0x13,
    0x18, 0xfc, 0x94, 0x11, 0x00, 0x00, 0xa0, 0x0f, 0xe8, 0x03, 0xac, 0x0d,
    0xd0, 0x07, 0xb8, 0x0b, 0xb8, 0x0b, 0xc4, 0x09, 0xa0, 0x0f, 0xd0, 0x07,
    0x88, 0x13, 0xdc, 0x05, 0x70, 0x17, 0xe8, 0x03, 0x58, 0x1b, 0xf4, 0x01,
};

//
//
//

/**
 * @brief Embedded 8-frame 8 kHz stereo 16-bit WAV fixture for next-track tests.
 */
static const u8 next_wav_fixture[] = {
    0x52, 0x49, 0x46, 0x46, 0x44, 0x00, 0x00, 0x00, 0x57, 0x41, 0x56,
    0x45, 0x66, 0x6d, 0x74, 0x20, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x02, 0x00, 0x40, 0x1f, 0x00, 0x00, 0x00, 0x7d, 0x00, 0x00, 0x04,
    0x00, 0x10, 0x00, 0x64, 0x61, 0x74, 0x61, 0x20, 0x00, 0x00, 0x00,
    0xb8, 0x0b, 0x48, 0xf4, 0x80, 0x0c, 0xe4, 0xf3, 0x48, 0x0d, 0x80,
    0xf3, 0x10, 0x0e, 0x1c, 0xf3, 0xd8, 0x0e, 0xb8, 0xf2, 0xa0, 0x0f,
    0x54, 0xf2, 0x68, 0x10, 0xf0, 0xf1, 0x30, 0x11, 0x8c, 0xf1,
};

//
//
//

/**
 * @brief Expected float sample from the embedded WAV fixture.
 *
 * @param frame Frame index in the fixture.
 * @param channel Channel index, 0 for left and 1 for right.
 *
 * @return Signed 16-bit sample scaled by 1/32768.
 */
static f32 expected_sample(u32 frame, u32 channel) {
  i32 value = channel == 0 ? (i32)frame * 1000 - 8000 : 8000 - (i32)frame * 500;
  return (f32)value / 32768.0f;
}

//
//
//

/**
 * @brief Expected float sample from the next-track WAV fixture.
 *
 * @param frame Frame index in the second fixture.
 * @param channel Channel index, 0 for left and 1 for right.
 *
 * @return Signed 16-bit sample scaled by 1/32768.
 */
static f32 expected_next_sample(u32 frame, u32 channel) {
  i32 value = channel == 0 ? 3000 + (i32)frame * 200 : -3000 - (i32)frame * 100;
  return (f32)value / 32768.0f;
}

//
//
//

/**
 * @brief Build a long silent stereo 16-bit WAV fixture from the small header.
 *
 * @param arena Arena owning the returned bytes.
 * @param frames Frame count to generate.
 *
 * @return WAV bytes with a patched RIFF and data chunk size.
 */
static u8 *build_long_wav(arena_t *arena, u32 frames) {
  size_t data_size = (size_t)frames * 4u;
  size_t total = 44u + data_size;
  u8 *wav = arena_alloc(arena, u8, total);
  assert(wav);
  memcpy(wav, wav_fixture, 44u);
  u32 riff = (u32)(36u + data_size);
  wav[4] = (u8)riff;
  wav[5] = (u8)(riff >> 8);
  wav[6] = (u8)(riff >> 16);
  wav[7] = (u8)(riff >> 24);
  u32 data = (u32)data_size;
  wav[40] = (u8)data;
  wav[41] = (u8)(data >> 8);
  wav[42] = (u8)(data >> 16);
  wav[43] = (u8)(data >> 24);
  memset(wav + 44u, 0, data_size);
  return wav;
}

//
//
//

/**
 * @brief Compare two float samples within conversion tolerance.
 *
 * @param actual Decoded sample.
 * @param expected Expected sample.
 *
 * @return True when the values differ by less than 1e-4.
 */
static b32 close_enough(f32 actual, f32 expected) {
  f32 delta = actual - expected;
  return delta < 1e-4f && delta > -1e-4f;
}

//
//
//

/**
 * @brief Sleep for a small polling interval.
 *
 * @param ms Milliseconds to sleep.
 */
static void sleep_ms(u32 ms) {
  struct timespec ts = {.tv_sec = (time_t)(ms / 1000u),
                        .tv_nsec = (long)(ms % 1000u) * 1000000L};
  nanosleep(&ts, null);
}

//
//
//

/** @brief Background metadata reader state. */
typedef struct metadata_reader {
  ham_player_t *player;  /**< Player to query. */
  atomic_int stop;       /**< Set to stop the reader. */
  atomic_int reads;      /**< Completed queries. */
  htils_thread_t thread; /**< Reader thread. */
} metadata_reader_t;

//
//
//

/** @brief Repeatedly query metadata while playback runs. */
static void metadata_reader_thread(void *arg) {
  metadata_reader_t *reader = arg;
  while (!atomic_load(&reader->stop)) {
    ham_metadata_t metadata = {0};
    assert(ham_player_metadata(reader->player, &metadata));
    assert(metadata.tags != null && metadata.tags->count == 0u);
    assert(metadata.known.title == null);
    assert(metadata.artwork == null && metadata.artwork_count == 0u);
    assert(!metadata.truncated);
    assert(metadata.technical.sample_rate == 8000u);
    assert(metadata.technical.channels == 2u);
    assert(metadata.technical.duration_frames == 16u);
    assert(metadata.technical.has_duration);
    assert(metadata.technical.seekable);
    atomic_fetch_add(&reader->reads, 1);
    sleep_ms(1);
  }
}

//
//
//

/**
 * @brief Poll the player until it reports the requested state.
 *
 * @param p Open player.
 * @param state Expected state.
 */
static void wait_state(ham_player_t *p, ham_player_state_t state) {
  ham_player_status_t status = {0};
  for (u32 i = 0; i < 2000u; i++) {
    assert(ham_player_state(p, &status));
    if (status.state == state)
      return;
    assert(status.state != HAM_PLAYER_ERROR);
    sleep_ms(1);
  }
  assert(0 && "timed out waiting for player state");
}

//
//
//

/**
 * @brief Poll the player until it reports the requested native position.
 *
 * @param p Open player.
 * @param position Expected native frame position.
 */
static void wait_position(ham_player_t *p, u64 position) {
  ham_player_status_t status = {0};
  for (u32 i = 0; i < 2000u; i++) {
    assert(ham_player_state(p, &status));
    if (status.position_frames == position)
      return;
    assert(status.state != HAM_PLAYER_ERROR);
    sleep_ms(1);
  }
  assert(0 && "timed out waiting for player position");
}

//
//
//

/**
 * @brief Poll the fake output until at least @p frames are queued.
 *
 * @param out Open output used as the fake sink.
 * @param frames Minimum queued frames.
 */
static void wait_queued(ham_output_t *out, u32 frames) {
  ham_output_stats_t stats = {0};
  for (u32 i = 0; i < 2000u; i++) {
    assert(ham_output_stats(out, &stats));
    if (stats.queued_frames >= frames)
      return;
    sleep_ms(1);
  }
  assert(0 && "timed out waiting for output frames");
}

//
//
//

/**
 * @brief Check a range of pulled interleaved stereo frames.
 *
 * @param pcm Pulled stereo f32 samples.
 * @param first First fixture frame index.
 * @param frames Frame count.
 * @param gain Linear gain expected.
 */
static void check_frames(const f32 *pcm, u32 first, u32 frames, f32 gain) {
  for (u32 i = 0; i < frames; i++) {
    f32 fade = (f32)(i + 1u) / (f32)PLAYER_TEST_FADE_FRAMES;
    assert(
        close_enough(pcm[i * 2u], expected_sample(first + i, 0) * gain * fade));
    assert(close_enough(pcm[i * 2u + 1u],
                        expected_sample(first + i, 1) * gain * fade));
  }
}

//
//
//

/**
 * @brief Check gapless output frames across a track boundary.
 *
 * @param pcm Pulled stereo f32 samples.
 * @param audible_first Global output frame index within the fade-in ramp.
 * @param next_track True for the second fixture, false for the first.
 * @param track_first Frame index within the chosen fixture.
 * @param frames Frame count to check.
 * @param gain Linear gain expected.
 */
static void check_gapless_frames(const f32 *pcm, u32 audible_first,
                                 b32 next_track, u32 track_first, u32 frames,
                                 f32 gain) {
  for (u32 i = 0; i < frames; i++) {
    f32 fade = (f32)(audible_first + i + 1u) / (f32)PLAYER_TEST_FADE_FRAMES;
    for (u32 ch = 0; ch < 2u; ch++) {
      f32 expected = next_track ? expected_next_sample(track_first + i, ch)
                                : expected_sample(track_first + i, ch);
      assert(close_enough(pcm[i * 2u + ch], expected * gain * fade));
    }
  }
}

//
//
//

/**
 * @brief Check the equal-power cross-fade overlap frames.
 *
 * @param pcm Pulled stereo f32 samples.
 * @param global_first Global output frame index of the overlap.
 * @param overlap Cross-fade frame count.
 */
static void check_crossfade_frames(const f32 *pcm, u32 global_first,
                                   u32 overlap) {
  const f32 half_pi = 1.5707963267948966f;
  for (u32 i = 0; i < overlap; i++) {
    f32 t = overlap > 1u ? (f32)i / (f32)(overlap - 1u) : 0.5f;
    f32 out_gain = cosf(t * half_pi);
    f32 in_gain = sinf(t * half_pi);
    f32 fade = (f32)(global_first + i + 1u) / (f32)PLAYER_TEST_FADE_FRAMES;
    for (u32 ch = 0; ch < 2u; ch++) {
      f32 mixed = expected_sample(i + NEXT_FIXTURE_FRAMES, ch) * out_gain +
                  expected_next_sample(i, ch) * in_gain;
      assert(close_enough(pcm[i * 2u + ch], mixed * fade));
    }
  }
}

//
//
//

/**
 * @brief Pull through the synthetic de-click fade-out after a flush.
 *
 * @param out Open output used as the fake sink.
 */
static void drain_flush(ham_output_t *out) {
  f32 pcm[PLAYER_TEST_FADE_FRAMES * 2u];
  ham_output_pull(out, pcm, PLAYER_TEST_FADE_FRAMES);
}

//
//
//

int main(void) {
  av_log_set_level(AV_LOG_QUIET);

  arena_t *arena = arena_new(MiB(32), MiB(1));
  ham_error_t err = {0};

  ham_output_format_t format = {8000, 2};
  ham_output_t *out = null;
  assert(ham_output_open(&out, arena, &format, &err));

  ham_player_config_t bad_tap_cfg = {
      .format = format,
      .output = out,
      .tap_frames = HAM_MAX_FRAMES_PER_READ + 1u,
  };
  ham_player_t *bad_player = null;
  assert(!ham_player_create(&bad_player, arena, &bad_tap_cfg, &err));
  assert(bad_player == null && err.message != null);

  ham_player_config_t bad_proc_cfg = {
      .format = format,
      .output = out,
      .processing = {.pregain_db = 25.0f},
  };
  assert(!ham_player_create(&bad_player, arena, &bad_proc_cfg, &err));
  assert(bad_player == null && err.message != null);

  cstr long_name[HAM_OUTPUT_NAME_MAX + 1u];
  for (u32 i = 0; i < HAM_OUTPUT_NAME_MAX; i++)
    long_name[i] = 'x';
  long_name[HAM_OUTPUT_NAME_MAX] = '\0';

  ham_player_config_t bad_name_cfg = {
      .format = format,
      .output = out,
      .app_name = long_name,
  };
  assert(!ham_player_create(&bad_player, arena, &bad_name_cfg, &err));
  assert(bad_player == null && err.message != null);

  bad_name_cfg.app_name = null;
  bad_name_cfg.stream_name = long_name;
  assert(!ham_player_create(&bad_player, arena, &bad_name_cfg, &err));
  assert(bad_player == null && err.message != null);

  bad_name_cfg.stream_name = null;
  bad_name_cfg.target = long_name;
  assert(!ham_player_create(&bad_player, arena, &bad_name_cfg, &err));
  assert(bad_player == null && err.message != null);

  ham_player_config_t bad_fade_cfg = {
      .format = format,
      .output = out,
      .crossfade_frames = HAM_MAX_CROSSFADE_FRAMES + 1u,
  };
  assert(!ham_player_create(&bad_player, arena, &bad_fade_cfg, &err));
  assert(bad_player == null && err.message != null);

  ham_player_config_t cfg = {
      .format = format,
      .output = out,
  };
  ham_player_t *p = null;
  assert(ham_player_create(&p, arena, &cfg, &err));
  assert(p != null && err.message == null);

  assert(ham_player_play(p, &err) == false);
  assert(err.message != null);
  assert(ham_player_pause(p, &err) == false);
  assert(err.message != null);
  assert(ham_player_stop(p, &err) == false);
  assert(err.message != null);
  assert(ham_player_seek(p, 0, &err) == false);
  assert(err.message != null);

  assert(ham_player_set_volume(p, -0.1f) == false);
  assert(ham_player_set_volume(p, 1.1f) == false);
  assert(ham_player_set_volume(p, 1.0f));

  assert(!ham_player_switch_output(null, "app", "stream", "sink", &err));
  assert(err.message != null);
  assert(!ham_player_switch_output(p, "app", "stream", "sink", &err));
  assert(err.message != null);

  ham_player_t *owned = null;
  ham_player_config_t owned_cfg = {.format = format};
  assert(ham_player_create(&owned, arena, &owned_cfg, &err));
  assert(ham_player_switch_output(owned, "ham-switch", "switch-stream",
                                  "fake-sink", &err));
  assert(err.message == null);
  assert(!ham_player_switch_output(owned, long_name, null, null, &err));
  assert(err.message != null);
  assert(!ham_player_switch_output(owned, null, null, long_name, &err));
  assert(err.message != null);
  assert(ham_player_switch_output(owned, null, null, null, &err));
  assert(err.message == null);
  ham_player_destroy(owned);

  ham_metadata_t metadata = {0};
  assert(ham_player_metadata(null, &metadata) == false);
  assert(metadata.tags == null);
  assert(ham_player_metadata(p, null) == false);
  assert(ham_player_metadata(p, &metadata) == false);
  assert(metadata.tags == null);

  ham_source_t source = {0};
  assert(
      ham_source_init_memory(&source, wav_fixture, sizeof(wav_fixture), &err));
  assert(ham_player_open(p, &source, &err));
  assert(err.message == null);

  ham_player_status_t status = {0};
  assert(ham_player_state(p, &status));
  assert(status.state == HAM_PLAYER_STOPPED);
  assert(status.position_frames == 0);
  assert(status.position_seconds == 0.0);
  assert(status.duration_frames == 16u);
  assert(status.has_duration);
  assert(status.sample_rate == 8000u);
  assert(status.channels == 2u);
  assert(status.volume == 1.0f);
  assert(status.output_latency_frames == 0);
  assert(status.output_measured_latency_frames == 0);
  assert(status.output_latency_offset_frames == 0);
  assert(status.error.message == null);

  assert(!ham_player_set_latency_offset(null, 3));
  assert(ham_player_set_latency_offset(p, 9));
  assert(ham_player_state(p, &status));
  assert(status.output_latency_frames == 9);
  assert(status.output_measured_latency_frames == 0);
  assert(status.output_latency_offset_frames == 9);
  assert(ham_player_set_latency_offset(p, -4));
  assert(ham_player_state(p, &status));
  assert(status.output_latency_frames == 0);
  assert(status.output_measured_latency_frames == 0);
  assert(status.output_latency_offset_frames == -4);
  assert(ham_player_set_latency_offset(p, 0));
  assert(ham_player_state(p, &status));
  assert(status.output_latency_frames == 0);
  assert(status.output_measured_latency_frames == 0);
  assert(status.output_latency_offset_frames == 0);

  assert(ham_player_metadata(p, &metadata));
  assert(metadata.tags != null && metadata.tags->count == 0u);
  assert(metadata.known.title == null);
  assert(metadata.artwork == null && metadata.artwork_count == 0u);
  assert(!metadata.truncated);
  assert(metadata.technical.sample_rate == 8000u);
  assert(metadata.technical.channels == 2u);
  assert(metadata.technical.duration_frames == 16u);
  assert(metadata.technical.has_duration);
  assert(metadata.technical.seekable);
  assert(strcmp(metadata.technical.codec, "pcm_s16le") == 0);
  assert(strcmp(metadata.technical.container, "wav") == 0);

  metadata_reader_t reader = {.player = p};
  atomic_init(&reader.stop, 0);
  atomic_init(&reader.reads, 0);
  assert(htils_thread_start(&reader.thread, metadata_reader_thread, &reader));

  assert(ham_player_seek(p, 17, &err) == false);
  assert(err.message != null);

  f32 pcm[16u * 2u];

  assert(ham_player_play(p, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_queued(out, 16u);
  ham_output_pull(out, pcm, 4u);
  check_frames(pcm, 0, 4, 1.0f);
  wait_position(p, 4u);

  assert(ham_player_pause(p, &err));
  wait_state(p, HAM_PLAYER_PAUSED);
  wait_position(p, 4u);
  assert(ham_player_state(p, &status));
  u64 paused_underruns = status.underruns;
  drain_flush(out);

  for (u32 i = 0; i < 8u; i++)
    pcm[i] = 5.0f;
  ham_output_pull(out, pcm, 4u);
  for (u32 i = 0; i < 8u; i++)
    assert(pcm[i] == 0.0f);
  assert(ham_player_state(p, &status));
  assert(status.position_frames == 4u);
  assert(status.underruns == paused_underruns);

  assert(ham_player_play(p, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_queued(out, 12u);
  ham_output_pull(out, pcm, 12u);
  check_frames(pcm, 4, 12, 1.0f);
  wait_state(p, HAM_PLAYER_ENDED);
  wait_position(p, 16u);
  assert(ham_player_state(p, &status));
  assert(close_enough((f32)status.position_seconds, 16.0f / 8000.0f));
  assert(ham_player_play(p, &err) == false);
  assert(err.message != null);

  assert(ham_player_seek(p, 8, &err));
  wait_state(p, HAM_PLAYER_PAUSED);
  wait_position(p, 8u);
  drain_flush(out);

  assert(ham_player_play(p, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_queued(out, 8u);
  ham_output_pull(out, pcm, 8u);
  check_frames(pcm, 8, 8, 1.0f);
  wait_state(p, HAM_PLAYER_ENDED);
  wait_position(p, 16u);

  assert(ham_player_seek(p, 0, &err));
  wait_state(p, HAM_PLAYER_PAUSED);
  wait_position(p, 0u);
  drain_flush(out);
  assert(ham_player_set_volume(p, 0.5f));
  assert(ham_player_play(p, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_queued(out, 16u);
  ham_output_pull(out, pcm, 2u);
  check_frames(pcm, 0, 2, 0.5f);
  wait_position(p, 2u);
  assert(ham_player_set_volume(p, 1.0f));

  assert(ham_player_seek(p, 8, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_position(p, 8u);
  wait_queued(out, 8u);
  drain_flush(out);
  ham_output_pull(out, pcm, 8u);
  check_frames(pcm, 8, 8, 1.0f);
  wait_state(p, HAM_PLAYER_ENDED);
  wait_position(p, 16u);

  assert(ham_player_seek(p, 0, &err));
  wait_state(p, HAM_PLAYER_PAUSED);
  drain_flush(out);
  assert(ham_player_play(p, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_queued(out, 16u);
  ham_output_pull(out, pcm, 3u);
  check_frames(pcm, 0, 3, 1.0f);
  wait_position(p, 3u);

  assert(ham_player_stop(p, &err));
  wait_state(p, HAM_PLAYER_STOPPED);
  wait_position(p, 0u);
  drain_flush(out);
  for (u32 i = 0; i < 8u; i++)
    pcm[i] = 5.0f;
  ham_output_pull(out, pcm, 4u);
  for (u32 i = 0; i < 8u; i++)
    assert(pcm[i] == 0.0f);

  assert(ham_player_play(p, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_queued(out, 16u);
  ham_output_pull(out, pcm, 16u);
  check_frames(pcm, 0, 16, 1.0f);
  wait_state(p, HAM_PLAYER_ENDED);
  wait_position(p, 16u);

  assert(ham_player_seek(p, 16, &err));
  wait_state(p, HAM_PLAYER_PAUSED);
  wait_position(p, 16u);

  assert(ham_player_set_volume(p, 0.25f));
  assert(ham_player_state(p, &status));
  assert(status.volume == 0.25f);

  atomic_store(&reader.stop, 1);
  htils_thread_join(&reader.thread);
  assert(atomic_load(&reader.reads) > 0);

  u64 used = arena_get_stats(arena).used;
  for (u32 i = 0; i < 3u; i++) {
    assert(ham_player_open(p, &source, &err));
    assert(arena_get_stats(arena).used == used);
  }
  assert(ham_player_metadata(p, &metadata));
  assert(metadata.tags != null && metadata.tags->count == 0u);
  assert(metadata.technical.sample_rate == 8000u);

  static const u8 garbage[16] = {0};
  assert(ham_source_init_memory(&source, garbage, sizeof(garbage), &err));
  assert(ham_player_open(p, &source, &err) == false);
  assert(err.message != null);
  assert(ham_player_state(p, &status));
  assert(status.state == HAM_PLAYER_STOPPED);
  assert(status.position_frames == 0);
  assert(status.duration_frames == 0 && !status.has_duration);
  assert(ham_player_play(p, &err) == false);
  assert(err.message != null);

  assert(ham_player_metadata(p, &metadata) == false);
  assert(metadata.tags == null);
  assert(ham_player_metadata(null, &metadata) == false);
  assert(metadata.tags == null);
  assert(ham_player_metadata(p, null) == false);

  ham_player_destroy(p);
  ham_player_destroy(null);
  assert(ham_player_state(null, &status) == false);
  assert(ham_player_set_volume(null, 1.0f) == false);

  ham_output_close(out);

  // PCM tap: fed by pulls, drops newest frames on overflow, clears on
  // transport flushes, and reports disabled or invalid use.
  assert(
      ham_source_init_memory(&source, wav_fixture, sizeof(wav_fixture), &err));
  ham_output_t *tap_out = null;
  assert(ham_output_open(&tap_out, arena, &format, &err));

  ham_player_config_t tap_cfg = {
      .format = format,
      .output = tap_out,
      .tap_frames = 8u,
  };
  ham_player_t *tp = null;
  assert(ham_player_create(&tp, arena, &tap_cfg, &err));

  f32 tap_pcm[8u * 2u] = {0};
  assert(ham_player_tap_read(null, tap_pcm, 1u, &err) == -1);
  assert(err.message != null);
  assert(ham_player_tap_read(tp, null, 1u, &err) == -1);
  assert(err.message != null);
  assert(ham_player_tap_read(tp, tap_pcm, 0u, &err) == -1);
  assert(err.message != null);
  assert(ham_player_tap_read(tp, tap_pcm, 1u, &err) == -1);
  assert(err.message != null);

  assert(ham_player_open(tp, &source, &err));
  assert(ham_player_tap_read(tp, tap_pcm, 1u, &err) == 0);

  assert(ham_player_play(tp, &err));
  wait_state(tp, HAM_PLAYER_PLAYING);
  wait_queued(tap_out, 16u);
  assert(ham_player_tap_read(tp, tap_pcm, 1u, &err) == 0);

  ham_output_pull(tap_out, pcm, 4u);
  check_frames(pcm, 0, 4, 1.0f);
  assert(ham_player_tap_read(tp, tap_pcm, 4u, &err) == 4);
  for (u32 i = 0; i < 8u; i++)
    assert(tap_pcm[i] == pcm[i]);
  assert(ham_player_tap_read(tp, tap_pcm, 1u, &err) == 0);

  ham_output_pull(tap_out, pcm, 12u);
  assert(ham_player_tap_read(tp, tap_pcm, 8u, &err) == 8);
  for (u32 i = 0; i < 16u; i++)
    assert(tap_pcm[i] == pcm[i]);
  assert(ham_player_tap_read(tp, tap_pcm, 1u, &err) == 0);

  wait_state(tp, HAM_PLAYER_ENDED);
  wait_position(tp, 16u);
  assert(ham_player_seek(tp, 0, &err));
  wait_state(tp, HAM_PLAYER_PAUSED);
  wait_position(tp, 0u);
  assert(ham_player_tap_read(tp, tap_pcm, 8u, &err) == 0);

  assert(ham_player_play(tp, &err));
  wait_state(tp, HAM_PLAYER_PLAYING);
  wait_queued(tap_out, 16u);
  ham_output_pull(tap_out, pcm, 2u);
  assert(ham_player_tap_read(tp, tap_pcm, 2u, &err) == 2);
  assert(ham_player_seek(tp, 8, &err));
  wait_position(tp, 8u);
  assert(ham_player_tap_read(tp, tap_pcm, 8u, &err) == 0);

  wait_queued(tap_out, 8u);
  ham_output_pull(tap_out, pcm, 2u);
  assert(ham_player_tap_read(tp, tap_pcm, 2u, &err) == 2);
  assert(ham_player_pause(tp, &err));
  wait_state(tp, HAM_PLAYER_PAUSED);
  assert(ham_player_tap_read(tp, tap_pcm, 8u, &err) == 0);

  assert(ham_player_play(tp, &err));
  wait_state(tp, HAM_PLAYER_PLAYING);
  wait_queued(tap_out, 6u);
  ham_output_pull(tap_out, pcm, 2u);
  assert(ham_player_tap_read(tp, tap_pcm, 2u, &err) == 2);
  assert(ham_player_stop(tp, &err));
  wait_state(tp, HAM_PLAYER_STOPPED);
  assert(ham_player_tap_read(tp, tap_pcm, 8u, &err) == 0);
  ham_player_destroy(tp);

  ham_player_config_t no_tap_cfg = {
      .format = format,
      .output = tap_out,
  };
  ham_player_t *nt = null;
  assert(ham_player_create(&nt, arena, &no_tap_cfg, &err));
  assert(ham_player_open(nt, &source, &err));
  assert(ham_player_tap_read(nt, tap_pcm, 1u, &err) == -1);
  assert(err.message != null);
  ham_player_destroy(nt);

  ham_output_close(tap_out);

  // Opt-in processing: pregain then player volume is visible through the tap.
  ham_output_t *proc_out = null;
  assert(ham_output_open(&proc_out, arena, &format, &err));
  ham_player_config_t proc_cfg = {
      .format = format,
      .output = proc_out,
      .tap_frames = 8u,
      .processing = {.pregain_db = -6.020599913f},
  };
  ham_player_t *pp = null;
  assert(ham_player_create(&pp, arena, &proc_cfg, &err));
  assert(ham_player_open(pp, &source, &err));
  assert(ham_player_set_volume(pp, 0.5f));
  assert(ham_player_play(pp, &err));
  wait_state(pp, HAM_PLAYER_PLAYING);
  wait_queued(proc_out, 16u);
  ham_output_pull(proc_out, pcm, 4u);
  check_frames(pcm, 0, 4, 0.25f);
  assert(ham_player_tap_read(pp, tap_pcm, 4u, &err) == 4);
  for (u32 i = 0; i < 8u; i++)
    assert(tap_pcm[i] == pcm[i]);
  ham_player_destroy(pp);
  ham_output_close(proc_out);

  // Multiple concurrent players run independently with distinct output names.
  ham_output_t *multi_out_a = null;
  ham_output_t *multi_out_b = null;
  assert(ham_output_open(&multi_out_a, arena, &format, &err));
  assert(ham_output_open(&multi_out_b, arena, &format, &err));
  assert(ham_output_set_name(multi_out_a, "ham-test", "stream-a", &err));
  assert(ham_output_set_target(multi_out_a, "fake-sink-a", &err));

  ham_source_t multi_source_a = {0};
  ham_source_t multi_source_b = {0};
  assert(ham_source_init_memory(&multi_source_a, wav_fixture,
                                sizeof(wav_fixture), &err));
  assert(ham_source_init_memory(&multi_source_b, wav_fixture,
                                sizeof(wav_fixture), &err));

  ham_player_config_t multi_cfg_a = {
      .format = format,
      .output = multi_out_a,
      .tap_frames = 8u,
  };
  ham_player_config_t multi_cfg_b = {
      .format = format,
      .output = multi_out_b,
      .tap_frames = 8u,
      .app_name = "ham-test",
      .stream_name = "stream-b",
      .target = "fake-sink-b",
  };
  ham_player_t *mp_a = null;
  ham_player_t *mp_b = null;
  assert(ham_player_create(&mp_a, arena, &multi_cfg_a, &err));
  assert(ham_player_create(&mp_b, arena, &multi_cfg_b, &err));
  assert(ham_player_open(mp_a, &multi_source_a, &err));
  assert(ham_player_open(mp_b, &multi_source_b, &err));
  assert(ham_player_set_volume(mp_b, 0.5f));
  assert(ham_player_play(mp_a, &err));
  assert(ham_player_play(mp_b, &err));
  wait_state(mp_a, HAM_PLAYER_PLAYING);
  wait_state(mp_b, HAM_PLAYER_PLAYING);
  wait_queued(multi_out_a, 16u);
  wait_queued(multi_out_b, 8u);

  f32 multi_pcm_a[8u * 2u] = {0};
  f32 multi_pcm_b[8u * 2u] = {0};
  ham_output_pull(multi_out_a, multi_pcm_a, 8u);
  ham_output_pull(multi_out_b, multi_pcm_b, 8u);
  for (u32 i = 0; i < 8u; i++) {
    f32 fade = (f32)(i + 1u) / (f32)PLAYER_TEST_FADE_FRAMES;
    for (u32 ch = 0; ch < 2u; ch++) {
      assert(close_enough(multi_pcm_a[i * 2u + ch],
                          expected_sample(i, ch) * fade));
      assert(close_enough(multi_pcm_b[i * 2u + ch],
                          expected_sample(i, ch) * 0.5f * fade));
    }
  }

  assert(ham_player_pause(mp_a, &err));
  wait_state(mp_a, HAM_PLAYER_PAUSED);
  assert(ham_player_state(mp_b, &status));
  assert(status.state == HAM_PLAYER_PLAYING);
  assert(ham_player_pause(mp_b, &err));
  wait_state(mp_b, HAM_PLAYER_PAUSED);
  assert(ham_player_state(mp_a, &status));
  assert(status.state == HAM_PLAYER_PAUSED);
  ham_player_destroy(mp_a);
  ham_player_destroy(mp_b);
  ham_output_close(multi_out_a);
  ham_output_close(multi_out_b);

  // Gapless handoff: queued next audio plays behind the remainder without a
  // gap, while status and metadata switch at the audible boundary.
  ham_source_t next_source = {0};
  assert(ham_source_init_memory(&next_source, next_wav_fixture,
                                sizeof(next_wav_fixture), &err));
  ham_output_t *gap_out = null;
  assert(ham_output_open(&gap_out, arena, &format, &err));
  ham_player_config_t gap_cfg = {
      .format = format,
      .output = gap_out,
  };
  ham_player_t *gp = null;
  assert(ham_player_create(&gp, arena, &gap_cfg, &err));
  assert(ham_player_set_next(gp, &next_source, &err) == false);
  assert(err.message != null);
  assert(ham_player_set_next(null, &next_source, &err) == false);
  assert(err.message != null);
  assert(ham_player_clear_next(null, &err) == false);
  assert(err.message != null);
  assert(
      ham_source_init_memory(&source, wav_fixture, sizeof(wav_fixture), &err));
  assert(ham_player_open(gp, &source, &err));
  ham_source_t zero_source = {0};
  assert(ham_player_set_next(gp, null, &err) == false);
  assert(err.message != null);
  assert(ham_player_set_next(gp, &zero_source, &err) == false);
  assert(err.message != null);
  assert(ham_player_set_next(gp, &next_source, &err));
  assert(ham_player_set_next(gp, &next_source, &err) == false);
  assert(err.message != null);

  assert(ham_player_play(gp, &err));
  wait_state(gp, HAM_PLAYER_PLAYING);
  wait_queued(gap_out, 24u);
  assert(ham_player_state(gp, &status));
  assert(status.state == HAM_PLAYER_PLAYING);
  assert(status.duration_frames == 16u && status.sample_rate == 8000u);
  assert(status.position_frames == 0u);
  assert(ham_player_metadata(gp, &metadata));
  assert(metadata.technical.duration_frames == 16u);

  ham_output_pull(gap_out, pcm, 8u);
  check_gapless_frames(pcm, 0u, false, 0u, 8u, 1.0f);
  assert(ham_player_state(gp, &status));
  assert(status.duration_frames == 16u && status.position_frames == 8u);
  assert(ham_player_metadata(gp, &metadata));
  assert(metadata.technical.duration_frames == 16u);

  ham_output_pull(gap_out, pcm, 8u);
  check_gapless_frames(pcm, 8u, false, 8u, 8u, 1.0f);
  assert(ham_player_state(gp, &status));
  assert(status.duration_frames == NEXT_FIXTURE_FRAMES);
  assert(status.position_frames == 0u);
  assert(ham_player_metadata(gp, &metadata));
  assert(metadata.technical.duration_frames == NEXT_FIXTURE_FRAMES);

  ham_output_pull(gap_out, pcm, 8u);
  check_gapless_frames(pcm, 16u, true, 0u, 8u, 1.0f);
  assert(ham_player_state(gp, &status));
  assert(status.duration_frames == NEXT_FIXTURE_FRAMES);
  assert(status.position_frames == NEXT_FIXTURE_FRAMES);
  wait_state(gp, HAM_PLAYER_ENDED);
  assert(ham_player_clear_next(gp, &err));
  ham_player_destroy(gp);
  ham_output_close(gap_out);

  // Clearing a queued next track before playback leaves only the first track.
  assert(ham_output_open(&gap_out, arena, &format, &err));
  gap_cfg.output = gap_out;
  assert(ham_player_create(&gp, arena, &gap_cfg, &err));
  assert(ham_player_open(gp, &source, &err));
  assert(ham_player_set_next(gp, &next_source, &err));
  assert(ham_player_clear_next(gp, &err));
  sleep_ms(5u);
  assert(ham_player_play(gp, &err));
  wait_state(gp, HAM_PLAYER_PLAYING);
  wait_queued(gap_out, 16u);
  ham_output_pull(gap_out, pcm, 8u);
  check_gapless_frames(pcm, 0u, false, 0u, 8u, 1.0f);
  ham_output_pull(gap_out, pcm, 8u);
  check_gapless_frames(pcm, 8u, false, 8u, 8u, 1.0f);
  wait_state(gp, HAM_PLAYER_ENDED);
  ham_player_destroy(gp);
  ham_output_close(gap_out);

  // A bad next source fails at the current track's end without interrupting it.
  static const u8 bad_next[16] = {0};
  ham_source_t bad_next_source = {0};
  assert(ham_source_init_memory(&bad_next_source, bad_next, sizeof(bad_next),
                                &err));
  assert(ham_output_open(&gap_out, arena, &format, &err));
  gap_cfg.output = gap_out;
  assert(ham_player_create(&gp, arena, &gap_cfg, &err));
  assert(ham_player_open(gp, &source, &err));
  assert(ham_player_set_next(gp, &bad_next_source, &err));
  assert(ham_player_play(gp, &err));
  wait_queued(gap_out, 16u);
  ham_output_pull(gap_out, pcm, 16u);
  check_gapless_frames(pcm, 0u, false, 0u, 8u, 1.0f);
  check_gapless_frames(pcm + 16u, 8u, false, 8u, 8u, 1.0f);
  wait_state(gp, HAM_PLAYER_ERROR);
  assert(ham_player_state(gp, &status));
  assert(status.error.message != null);
  ham_player_destroy(gp);
  ham_output_close(gap_out);

  // Pause during a handoff rewinds the audible track and requeues the next one.
  assert(ham_output_open(&gap_out, arena, &format, &err));
  gap_cfg.output = gap_out;
  assert(ham_player_create(&gp, arena, &gap_cfg, &err));
  assert(ham_player_open(gp, &source, &err));
  assert(ham_player_set_next(gp, &next_source, &err));
  assert(ham_player_play(gp, &err));
  wait_state(gp, HAM_PLAYER_PLAYING);
  wait_queued(gap_out, 24u);
  ham_output_pull(gap_out, pcm, 4u);
  check_gapless_frames(pcm, 0u, false, 0u, 4u, 1.0f);
  assert(ham_player_pause(gp, &err));
  wait_state(gp, HAM_PLAYER_PAUSED);
  wait_position(gp, 4u);
  drain_flush(gap_out);
  assert(ham_player_play(gp, &err));
  wait_state(gp, HAM_PLAYER_PLAYING);
  wait_queued(gap_out, 20u);
  ham_output_pull(gap_out, pcm, 12u);
  check_gapless_frames(pcm, 0u, false, 4u, 12u, 1.0f);
  assert(ham_player_state(gp, &status));
  assert(status.duration_frames == NEXT_FIXTURE_FRAMES);
  assert(status.position_frames == 0u);
  ham_output_pull(gap_out, pcm, 8u);
  check_gapless_frames(pcm, 12u, true, 0u, 8u, 1.0f);
  wait_state(gp, HAM_PLAYER_ENDED);
  ham_player_destroy(gp);
  ham_output_close(gap_out);

  // Cross-fade overlap mixes the tail of the first track with the head of
  // the second and shortens total playback by the overlap.
  ham_output_t *fade_out = null;
  assert(ham_output_open(&fade_out, arena, &format, &err));
  ham_player_config_t fade_cfg = {
      .format = format,
      .output = fade_out,
      .crossfade_frames = NEXT_FIXTURE_FRAMES,
  };
  assert(ham_player_create(&gp, arena, &fade_cfg, &err));
  assert(ham_player_open(gp, &source, &err));
  assert(ham_player_set_next(gp, &next_source, &err));
  assert(ham_player_play(gp, &err));
  wait_state(gp, HAM_PLAYER_PLAYING);
  wait_queued(fade_out, 16u);
  ham_output_pull(fade_out, pcm, 8u);
  check_gapless_frames(pcm, 0u, false, 0u, 8u, 1.0f);
  ham_output_pull(fade_out, pcm, 8u);
  check_crossfade_frames(pcm, NEXT_FIXTURE_FRAMES, NEXT_FIXTURE_FRAMES);
  wait_state(gp, HAM_PLAYER_ENDED);
  ham_player_destroy(gp);
  ham_output_close(fade_out);

  // Long cross-fades exceed one output push block and must be sliced.
  ham_output_t *long_out = null;
  assert(ham_output_open(&long_out, arena, &format, &err));
  u8 *long_wav = build_long_wav(arena, LONG_WAV_FRAMES);
  ham_source_t long_source = {0};
  assert(ham_source_init_memory(&long_source, long_wav,
                                44u + (size_t)LONG_WAV_FRAMES * 4u, &err));
  ham_player_config_t long_cfg = {
      .format = format,
      .output = long_out,
      .crossfade_frames = LONG_FADE_FRAMES,
  };
  assert(ham_player_create(&gp, arena, &long_cfg, &err));
  ham_source_t long_next = {0};
  assert(ham_source_init_memory(&long_next, long_wav,
                                44u + (size_t)LONG_WAV_FRAMES * 4u, &err));
  assert(ham_player_open(gp, &long_source, &err));
  assert(ham_player_set_next(gp, &long_next, &err));
  assert(ham_player_play(gp, &err));
  b32 long_ended = false;
  f32 long_pcm[2048u * 2u];
  for (u32 i = 0; i < 2000u && !long_ended; i++) {
    ham_output_pull(long_out, long_pcm, 2048u);
    assert(ham_player_state(gp, &status));
    assert(status.state != HAM_PLAYER_ERROR);
    long_ended = status.state == HAM_PLAYER_ENDED;
    if (!long_ended)
      sleep_ms(1u);
  }

  assert(long_ended);
  ham_player_destroy(gp);
  ham_output_close(long_out);

  arena_free(arena);
  return 0;
}
