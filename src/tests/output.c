/***********************************/

#include <assert.h>

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/ffmpeg_types.h>
#include <ham/output.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Assert two float samples stay within 0.0001 of each other.
 *
 * @param actual Actual sample.
 * @param expected Expected sample.
 */
static void check_close(f32 actual, f32 expected) {
  f32 diff = actual - expected;
  assert(diff > -0.0001f && diff < 0.0001f);
}

//
//
//

int main(void) {
  arena_t *arena = arena_new(MiB(16), MiB(1));
  ham_error_t err = {0};
  ham_output_t *out = null;

  ham_output_format_t format = {0, 2};
  assert(!ham_output_open(&out, arena, &format, &err));
  assert(out == null && err.message != null);

  format = (ham_output_format_t){8000, 0};
  assert(!ham_output_open(&out, arena, &format, &err));
  assert(out == null && err.message != null);

  format = (ham_output_format_t){HAM_MAX_SAMPLE_RATE + 1, 2};
  assert(!ham_output_open(&out, arena, &format, &err));
  assert(out == null && err.message != null);

  format = (ham_output_format_t){8000, HAM_MAX_CHANNELS + 1};
  assert(!ham_output_open(&out, arena, &format, &err));
  assert(out == null && err.message != null);

  format = (ham_output_format_t){8000, 2};
  assert(!ham_output_open(null, arena, &format, &err));
  assert(err.message != null);
  assert(!ham_output_open(&out, null, &format, &err));
  assert(out == null && err.message != null);
  assert(!ham_output_open(&out, arena, null, &err));
  assert(out == null && err.message != null);

  assert(ham_output_open(&out, arena, &format, &err));
  assert(out != null && err.message == null);

  assert(!ham_output_set_name(null, "ham-test", "stream", &err));
  assert(err.message != null);
  assert(!ham_output_set_name(out, "", "stream", &err));
  assert(err.message != null);
  assert(!ham_output_set_name(out, "ham-test", "", &err));
  assert(err.message != null);

  cstr long_name[HAM_OUTPUT_NAME_MAX + 1u];
  for (u32 i = 0; i < HAM_OUTPUT_NAME_MAX; i++)
    long_name[i] = 'x';
  long_name[HAM_OUTPUT_NAME_MAX] = '\0';

  assert(!ham_output_set_name(out, long_name, "stream", &err));
  assert(err.message != null);
  assert(!ham_output_set_name(out, "ham-test", long_name, &err));
  assert(err.message != null);
  assert(ham_output_set_name(out, "sandwich", "sandwich playback", &err));
  assert(err.message == null);
  assert(ham_output_set_name(out, null, null, &err));
  assert(err.message == null);

  assert(!ham_output_set_target(null, "sink", &err));
  assert(err.message != null);
  assert(!ham_output_set_target(out, long_name, &err));
  assert(err.message != null);
  assert(ham_output_set_target(out, "alsa_output.test", &err));
  assert(err.message == null);
  assert(ham_output_set_target(out, "", &err));
  assert(err.message == null);
  assert(ham_output_set_target(out, null, &err));
  assert(err.message == null);

  assert(!ham_output_switch(null, "ham-switch", "switch", "sink", &err));
  assert(err.message != null);
  assert(!ham_output_switch(out, "ham-switch", "switch", "sink", &err));
  assert(err.message != null);
  assert(ham_output_set_name(out, "ham-test", "stream", &err));

  ham_output_stats_t stats = {0};
  assert(ham_output_stats(out, &stats));
  assert(stats.sample_rate == 8000u && stats.channels == 2u);
  assert(stats.queued_frames == 0);
  assert(stats.frames_played == 0 && stats.underruns == 0);
  assert(stats.latency_frames == 0 && stats.measured_latency_frames == 0 &&
         stats.latency_offset_frames == 0);
  assert(!ham_output_stats(null, &stats));
  assert(stats.sample_rate == 0);
  assert(!ham_output_stats(out, null));

  assert(!ham_output_set_latency_offset(null, 4));
  assert(ham_output_set_latency_offset(out, 12));
  assert(ham_output_stats(out, &stats));
  assert(stats.latency_offset_frames == 12 &&
         stats.measured_latency_frames == 0 && stats.latency_frames == 12);
  assert(ham_output_set_latency_offset(out, -5));
  assert(ham_output_stats(out, &stats));
  assert(stats.latency_offset_frames == -5 &&
         stats.measured_latency_frames == 0 && stats.latency_frames == 0);
  assert(ham_output_set_latency_offset(out, 0));

  f32 input[8] = {1.0f, -1.0f, 0.5f, -0.5f, 0.0f, 0.25f, -0.25f, 2.0f};
  ham_pcm_t pcm = {
      .samples = input,
      .frames = 4,
      .channels = 2,
      .sample_rate = 8000,
  };
  assert(ham_output_push(out, &pcm, &err) == 4);
  assert(err.message == null);
  assert(ham_output_stats(out, &stats) && stats.queued_frames == 4);

  f32 pulled[8] = {0};
  ham_output_pull(out, pulled, 4);
  for (u32 i = 0; i < 8; i++)
    assert(pulled[i] == input[i]);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames == 0 && stats.frames_played == 4);
  assert(stats.underruns == 0);

  for (u32 i = 0; i < 8; i++)
    pulled[i] = 7.0f;
  ham_output_pull(out, pulled, 4);
  for (u32 i = 0; i < 8; i++)
    assert(pulled[i] == 0.0f);
  assert(ham_output_stats(out, &stats));
  assert(stats.frames_played == 4 && stats.underruns == 1);

  f32 partial[4] = {0.125f, -0.125f, 0.75f, -0.75f};
  pcm = (ham_pcm_t){
      .samples = partial,
      .frames = 2,
      .channels = 2,
      .sample_rate = 8000,
  };
  assert(ham_output_push(out, &pcm, &err) == 2);
  for (u32 i = 0; i < 8; i++)
    pulled[i] = 9.0f;
  ham_output_pull(out, pulled, 4);
  for (u32 i = 0; i < 4; i++)
    assert(pulled[i] == partial[i]);
  for (u32 i = 4; i < 8; i++)
    assert(pulled[i] == 0.0f);
  assert(ham_output_stats(out, &stats));
  assert(stats.frames_played == 6 && stats.underruns == 2);

  assert(ham_output_push(out, null, &err) == -1);
  assert(err.message != null);
  pcm = (ham_pcm_t){
      .samples = null,
      .frames = 1,
      .channels = 2,
      .sample_rate = 8000,
  };
  assert(ham_output_push(out, &pcm, &err) == -1);
  assert(err.message != null);
  pcm.samples = input;
  pcm.frames = 0;
  assert(ham_output_push(out, &pcm, &err) == -1);
  assert(err.message != null);
  pcm.frames = HAM_MAX_FRAMES_PER_READ + 1;
  assert(ham_output_push(out, &pcm, &err) == -1);
  assert(err.message != null);
  pcm.frames = 1;
  pcm.channels = 0;
  assert(ham_output_push(out, &pcm, &err) == -1);
  assert(err.message != null);
  pcm.channels = 2;
  pcm.sample_rate = 0;
  assert(ham_output_push(out, &pcm, &err) == -1);
  assert(err.message != null);

  const u32 ring_frames = 65536u;
  f32 *big = arena_alloc(arena, f32, (u64)ring_frames * 2u);
  assert(big != null);
  for (u32 i = 0; i < ring_frames * 2u; i++)
    big[i] = (f32)(i % 17u) * 0.0625f;

  pcm = (ham_pcm_t){
      .samples = big,
      .frames = 4096,
      .channels = 2,
      .sample_rate = 8000,
  };

  for (u32 i = 0; i < ring_frames / 4096u; i++)
    assert(ham_output_push(out, &pcm, &err) == 4096);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames == ring_frames);

  pcm.frames = 1;
  assert(ham_output_push(out, &pcm, &err) == 0);
  assert(err.message == null);

  f32 drain[200];
  ham_output_pull(out, drain, 100);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames == ring_frames - 100u);

  pcm.frames = 100;
  assert(ham_output_push(out, &pcm, &err) == 100);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames == ring_frames);

  ham_output_pull(out, big, ring_frames);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames == 0);
  assert(stats.underruns == 2);

  assert(!ham_output_set_volume(null, 0.5f));
  assert(!ham_output_set_volume(out, -0.1f));
  assert(!ham_output_set_volume(out, 1.1f));
  pcm = (ham_pcm_t){
      .samples = input,
      .frames = 4,
      .channels = 2,
      .sample_rate = 8000,
  };
  assert(ham_output_push(out, &pcm, &err) == 4);
  assert(ham_output_set_volume(out, 0.5f));
  ham_output_pull(out, pulled, 4);
  for (u32 i = 0; i < 8; i++)
    assert(pulled[i] == input[i] * 0.5f);
  assert(ham_output_set_volume(out, 1.0f));

  f32 mono[8] = {0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f};
  pcm = (ham_pcm_t){
      .samples = mono,
      .frames = 8,
      .channels = 1,
      .sample_rate = 8000,
  };
  assert(ham_output_push(out, &pcm, &err) == 8);
  assert(ham_output_stats(out, &stats) && stats.queued_frames == 8);
  f32 converted[16] = {0};
  ham_output_pull(out, converted, 8);
  for (u32 i = 0; i < 16; i++)
    check_close(converted[i], 0.25f);

  f32 mono64[64];
  for (u32 i = 0; i < 64; i++)
    mono64[i] = 0.25f;
  pcm = (ham_pcm_t){
      .samples = mono64,
      .frames = 64,
      .channels = 1,
      .sample_rate = 4000,
  };
  assert(ham_output_push(out, &pcm, &err) == 64);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames > 0 && stats.queued_frames <= 128);
  u32 queued = stats.queued_frames;
  assert(queued <= 256u);
  f32 rate_buffer[256u * 2u];
  ham_output_pull(out, rate_buffer, queued);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames == 0);
  assert(stats.underruns == 2);
  check_close(rate_buffer[(size_t)(queued - 1u) * 2u], 0.25f);
  check_close(rate_buffer[(size_t)(queued - 1u) * 2u + 1u], 0.25f);

  const u32 fade_frames = 40u;
  f32 old_pcm[8] = {0.5f, -0.5f, 0.25f, -0.25f, 0.125f, -0.125f, 0.25f, -0.25f};
  pcm = (ham_pcm_t){
      .samples = old_pcm,
      .frames = 4,
      .channels = 2,
      .sample_rate = 8000,
  };
  assert(ham_output_push(out, &pcm, &err) == 4);
  ham_output_pull(out, drain, 4);
  u64 played = 0;
  u64 underruns = 0;
  assert(ham_output_stats(out, &stats));
  played = stats.frames_played;
  underruns = stats.underruns;

  assert(ham_output_push(out, &pcm, &err) == 4);
  ham_output_flush(out);
  assert(ham_output_stats(out, &stats));
  assert(stats.queued_frames == 0);
  assert(stats.frames_played == played && stats.underruns == underruns);

  f32 fade_pcm[128] = {0};
  for (u32 i = 0; i < fade_frames * 2u; i++)
    fade_pcm[i] = 9.0f;
  ham_output_pull(out, fade_pcm, fade_frames);
  for (u32 i = 0; i < fade_frames; i++) {
    f32 gain = (f32)(fade_frames - i - 1u) / (f32)(fade_frames - 1u);
    check_close(fade_pcm[i * 2u], old_pcm[6] * gain);
    check_close(fade_pcm[i * 2u + 1u], old_pcm[7] * gain);
  }

  assert(ham_output_stats(out, &stats));
  assert(stats.frames_played == played && stats.underruns == underruns);

  f32 new_pcm[2u * 128u + 2u];
  for (u32 i = 0; i < fade_frames * 2u + 2u; i++)
    new_pcm[i] = 1.0f;
  pcm = (ham_pcm_t){
      .samples = new_pcm,
      .frames = fade_frames + 1u,
      .channels = 2,
      .sample_rate = 8000,
  };

  assert(ham_output_push(out, &pcm, &err) == (i32)(fade_frames + 1u));
  f32 pulled_new[2u * 128u] = {0};
  ham_output_pull(out, pulled_new, fade_frames + 1u);
  for (u32 i = 0; i < fade_frames; i++) {
    f32 gain = (f32)(i + 1u) / (f32)fade_frames;
    check_close(pulled_new[i * 2u], gain);
    check_close(pulled_new[i * 2u + 1u], gain);
  }

  check_close(pulled_new[fade_frames * 2u], 1.0f);
  check_close(pulled_new[fade_frames * 2u + 1u], 1.0f);
  assert(ham_output_stats(out, &stats));
  assert(stats.frames_played == played + fade_frames + 1u);
  assert(stats.underruns == underruns);

  assert(!ham_output_set_paused(null, true, &err));
  assert(err.message != null);
  assert(ham_output_set_paused(out, true, &err));
  u64 paused_underruns = stats.underruns;
  f32 paused_pcm[8] = {0};
  ham_output_pull(out, paused_pcm, 4);
  assert(ham_output_stats(out, &stats));
  assert(stats.underruns == paused_underruns);
  assert(ham_output_set_paused(out, true, &err));
  assert(ham_output_set_paused(out, false, &err));
  ham_output_pull(out, paused_pcm, 4);
  assert(ham_output_stats(out, &stats));
  assert(stats.underruns == paused_underruns + 1u);

  ham_output_stop(out);
  ham_output_stop(out);
  ham_output_close(out);
  ham_output_close(null);
  ham_output_stop(null);

  ham_sink_list_t sinks = {.items = (ham_sink_t *)&sinks, .count = 9};
  assert(!ham_output_query_sinks(null, &sinks, &err));
  assert(err.message != null);
  assert(sinks.items == null && sinks.count == 0);
  assert(!ham_output_query_sinks(arena, null, &err));
  assert(err.message != null);

  return 0;
}
