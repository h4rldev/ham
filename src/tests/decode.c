/***********************************/

#include <assert.h>
#include <string.h>

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <libavutil/log.h>

#include <ham/decode.h>
#include <ham/error.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

/** @brief Embedded 16-frame 8 kHz stereo 16-bit WAV fixture. */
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
 * @brief Assert that a decoded range matches the fixture.
 *
 * @param pcm Decoded interleaved samples.
 * @param first First frame index in the range.
 * @param frames Number of frames decoded.
 */
static void check_frames(const f32 *pcm, u32 first, u32 frames) {
  for (u32 i = 0; i < frames; i++) {
    assert(close_enough(pcm[i * 2u], expected_sample(first + i, 0)));
    assert(close_enough(pcm[i * 2u + 1u], expected_sample(first + i, 1)));
  }
}

//
//
//

int main(void) {
  av_log_set_level(AV_LOG_QUIET);

  arena_t *arena = arena_new(MiB(16), MiB(1));
  ham_error_t err = {0};
  ham_source_t source = {0};

  assert(ham_source_init_path(&source, null, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_path(&source, "", &err) == false);
  assert(err.message != null);
  assert(ham_source_init_memory(&source, null, 4, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_memory(&source, wav_fixture, 0, &err) == false);
  assert(err.message != null);

  assert(
      ham_source_init_memory(&source, wav_fixture, sizeof(wav_fixture), &err));
  assert(err.message == null);

  ham_decoder_t *dec = null;
  assert(ham_decoder_open(null, arena, &source, &err) == false);
  assert(err.message != null);
  assert(ham_decoder_open(&dec, null, &source, &err) == false);
  assert(dec == null);
  assert(err.message != null);
  assert(ham_decoder_open(&dec, arena, null, &err) == false);
  assert(dec == null);
  assert(err.message != null);
  assert(ham_decoder_open(&dec, arena, &source, &err));
  assert(dec != null);
  assert(err.message == null);

  ham_stream_info_t info = {0};
  assert(ham_decoder_info(dec, &info));
  assert(strcmp(info.codec, "pcm_s16le") == 0);
  assert(info.sample_rate == 8000u);
  assert(info.channels == 2u);
  assert(strcmp(info.channel_layout, "stereo") == 0);
  assert(info.duration_frames == 16u);
  assert(info.has_duration);
  assert(info.seekable);

  ham_metadata_t metadata = {0};
  assert(ham_decoder_metadata(null, &metadata) == false);
  assert(metadata.tags == null);
  assert(ham_decoder_metadata(dec, null) == false);
  assert(ham_decoder_metadata(dec, &metadata));
  assert(metadata.tags != null && metadata.tags->count == 0u);
  assert(metadata.known.title == null);
  assert(metadata.artwork == null && metadata.artwork_count == 0u);
  assert(!metadata.truncated);
  assert(metadata.technical.sample_rate == info.sample_rate);
  assert(metadata.technical.channels == info.channels);
  assert(metadata.technical.duration_frames == info.duration_frames);
  assert(metadata.technical.has_duration == info.has_duration);
  assert(metadata.technical.seekable == info.seekable);
  assert(strcmp(metadata.technical.codec, "pcm_s16le") == 0);
  assert(strcmp(metadata.technical.container, "wav") == 0);

  f32 pcm[16u * 2u];
  assert(ham_decoder_read(dec, pcm, 4, &err) == 4);
  check_frames(pcm, 0, 4);

  assert(ham_decoder_read(dec, pcm, 5, &err) == 5);
  check_frames(pcm, 4, 5);

  assert(ham_decoder_read(dec, pcm, 100, &err) == 7);
  check_frames(pcm, 9, 7);

  assert(ham_decoder_read(dec, pcm, 4, &err) == 0);
  assert(err.message == null);

  assert(ham_decoder_read(dec, pcm, 0, &err) == -1);
  assert(err.message != null);
  assert(ham_decoder_read(dec, pcm, HAM_MAX_FRAMES_PER_READ + 1, &err) == -1);
  assert(err.message != null);
  assert(ham_decoder_info(null, &info) == false);
  assert(ham_decoder_read(null, pcm, 4, &err) == -1);
  assert(err.message != null);
  assert(ham_decoder_read(dec, null, 4, &err) == -1);
  assert(err.message != null);

  u64 actual = 99;
  assert(ham_decoder_seek(null, 0, &actual, &err) == false);
  assert(err.message != null);
  assert(ham_decoder_seek(dec, 8, &actual, &err));
  assert(actual == 8);
  assert(err.message == null);
  assert(ham_decoder_read(dec, pcm, 4, &err) == 4);
  check_frames(pcm, 8, 4);

  assert(ham_decoder_seek(dec, 0, &actual, &err));
  assert(actual == 0);
  assert(ham_decoder_read(dec, pcm, 2, &err) == 2);
  check_frames(pcm, 0, 2);

  assert(ham_decoder_seek(dec, 17, &actual, &err) == false);
  assert(err.message != null);

  ham_metadata_t after_seek = {0};
  assert(ham_decoder_metadata(dec, &after_seek));
  assert(after_seek.tags == metadata.tags);
  assert(after_seek.technical.sample_rate == 8000u);

  ham_decoder_close(dec);

  static const u8 garbage[16] = {0};
  assert(ham_source_init_memory(&source, garbage, sizeof(garbage), &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err) == false);
  assert(dec == null);
  assert(err.message != null);

  assert(ham_source_init_memory(&source, wav_fixture, 20, &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err) == false);
  assert(dec == null);
  assert(err.message != null);

  u8 bad_channels[sizeof(wav_fixture)];
  memcpy(bad_channels, wav_fixture, sizeof(bad_channels));
  bad_channels[22] = 0;
  bad_channels[23] = 0;
  assert(ham_source_init_memory(&source, bad_channels, sizeof(bad_channels),
                                &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err) == false);
  assert(dec == null);
  assert(err.message != null);

  u8 bad_rate[sizeof(wav_fixture)];
  memcpy(bad_rate, wav_fixture, sizeof(bad_rate));
  bad_rate[24] = 0xff;
  bad_rate[25] = 0xff;
  bad_rate[26] = 0xff;
  bad_rate[27] = 0x7f;
  assert(ham_source_init_memory(&source, bad_rate, sizeof(bad_rate), &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err) == false);
  assert(dec == null);
  assert(err.message != null);

  assert(ham_source_init_memory(&source, wav_fixture, 50, &err));
  dec = null;
  if (ham_decoder_open(&dec, arena, &source, &err)) {
    i32 truncated = ham_decoder_read(dec, pcm, 16, &err);
    assert(truncated < 0);
    assert(err.message != null);
    ham_decoder_close(dec);
  } else {
    assert(dec == null);
    assert(err.message != null);
  }

  arena_free(arena);
  return 0;
}
