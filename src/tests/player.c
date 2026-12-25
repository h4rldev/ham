/***********************************/

#include <assert.h>
#include <string.h>
#include <time.h>

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <libavutil/log.h>

#include <ham/output.h>
#include <ham/player.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

/** @brief Embedded 16-frame 8 kHz stereo 16-bit WAV fixture for player tests. */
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
    assert(close_enough(pcm[i * 2u], expected_sample(first + i, 0) * gain));
    assert(
        close_enough(pcm[i * 2u + 1u], expected_sample(first + i, 1) * gain));
  }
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
  assert(status.error.message == null);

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

  for (u32 i = 0; i < 8u; i++)
    pcm[i] = 5.0f;
  ham_output_pull(out, pcm, 4u);
  for (u32 i = 0; i < 8u; i++)
    assert(pcm[i] == 0.0f);
  assert(ham_player_state(p, &status));
  assert(status.position_frames == 4u);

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
  ham_output_pull(out, pcm, 8u);
  check_frames(pcm, 8, 8, 1.0f);
  wait_state(p, HAM_PLAYER_ENDED);
  wait_position(p, 16u);

  assert(ham_player_seek(p, 0, &err));
  wait_state(p, HAM_PLAYER_PAUSED);
  assert(ham_player_play(p, &err));
  wait_state(p, HAM_PLAYER_PLAYING);
  wait_queued(out, 16u);
  ham_output_pull(out, pcm, 3u);
  check_frames(pcm, 0, 3, 1.0f);
  wait_position(p, 3u);

  assert(ham_player_stop(p, &err));
  wait_state(p, HAM_PLAYER_STOPPED);
  wait_position(p, 0u);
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

  ham_player_destroy(p);
  ham_player_destroy(p);
  ham_player_destroy(null);
  assert(ham_player_state(null, &status) == false);
  assert(ham_player_set_volume(null, 1.0f) == false);

  ham_output_close(out);
  arena_free(arena);
  return 0;
}
