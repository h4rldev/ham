/***********************************/

#include <assert.h>
#include <math.h>
#include <string.h>

#include <htils/arena.h>
#include <htils/basictypes.h>
#include <htils/stringmap.h>

#include <ham/error.h>
#include <ham/metadata.h>
#include <ham/processing.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Assert two floats stay within processing tolerance.
 *
 * @param actual Actual value.
 * @param expected Expected value.
 */
static void check_close(f32 actual, f32 expected) {
  f32 diff = actual - expected;
  assert(diff > -0.0001f && diff < 0.0001f);
}

//
//
//

/**
 * @brief Add one normalized single-value metadata tag for a test.
 *
 * @param arena Arena owning the tag values array.
 * @param metadata Metadata snapshot to update.
 * @param key Lowercase tag key.
 * @param value Tag text.
 */
static void add_tag(arena_t *arena, ham_metadata_t *metadata, const cstr *key,
                    const cstr *value) {
  if (!metadata->tags)
    metadata->tags = sm_new(arena, 0);

  const cstr **values = arena_alloc(arena, const cstr *, 1);
  assert(values != null);
  values[0] = value;
  ham_tag_values_t tag = {.values = values, .count = 1u};
  sm_insert(metadata->tags, string_from_cstr(arena, key), &tag);
}

//
//
//

int main(void) {
  arena_t *arena = arena_new(MiB(16), MiB(1));
  assert(arena != null);
  ham_error_t err = {0};
  ham_processing_config_t cfg = {0};
  ham_processing_t proc = {0};

  // Validation: null arguments, out-of-range, non-finite pregain, bad mode.
  assert(!ham_processing_resolve(null, &cfg, null, &err));
  assert(err.message != null);
  assert(!ham_processing_resolve(&proc, null, null, &err));
  assert(proc.pregain_gain == 0.0f && err.message != null);
  cfg.pregain_db = 25.0f;
  assert(!ham_processing_resolve(&proc, &cfg, null, &err));
  assert(err.message != null);
  cfg.pregain_db = -121.0f;
  assert(!ham_processing_resolve(&proc, &cfg, null, &err));
  assert(err.message != null);
  cfg.pregain_db = NAN;
  assert(!ham_processing_resolve(&proc, &cfg, null, &err));
  assert(err.message != null);
  cfg.pregain_db = INFINITY;
  assert(!ham_processing_resolve(&proc, &cfg, null, &err));
  assert(err.message != null);
  cfg.pregain_db = 0.0f;
  cfg.replaygain = (ham_replaygain_mode_t)7;
  assert(!ham_processing_resolve(&proc, &cfg, null, &err));
  assert(err.message != null);
  cfg.replaygain = HAM_REPLAYGAIN_OFF;

  // Disabled config resolves to unity and apply leaves samples bit-identical.
  assert(ham_processing_resolve(&proc, &cfg, null, &err));
  assert(err.message == null);
  assert(proc.pregain_gain == 1.0f && proc.replaygain_gain == 1.0f);
  assert(!proc.prevent_clipping);
  f32 pcm[4] = {0.125f, -0.25f, 1.5f, -2.0f};
  f32 original[4];
  memcpy(original, pcm, sizeof(pcm));
  ham_processing_apply(&proc, pcm, 2u, 2u);
  assert(memcmp(pcm, original, sizeof(pcm)) == 0);
  ham_processing_apply(null, pcm, 2u, 2u);
  ham_processing_apply(&proc, null, 2u, 2u);
  ham_processing_apply(&proc, pcm, 0u, 2u);
  ham_processing_apply(&proc, pcm, 2u, 0u);
  assert(memcmp(pcm, original, sizeof(pcm)) == 0);

  // Pregain boundaries and linear conversion.
  cfg.pregain_db = -120.0f;
  assert(ham_processing_resolve(&proc, &cfg, null, &err));
  assert(proc.pregain_gain > 0.0f && proc.pregain_gain < 0.00001f);
  cfg.pregain_db = 24.0f;
  assert(ham_processing_resolve(&proc, &cfg, null, &err));
  check_close(proc.pregain_gain, 15.848932f);
  cfg.pregain_db = 6.020599913f;
  assert(ham_processing_resolve(&proc, &cfg, null, &err));
  check_close(proc.pregain_gain, 2.0f);
  check_close(proc.replaygain_gain, 1.0f);
  pcm[0] = 0.125f;
  pcm[1] = -0.25f;
  ham_processing_apply(&proc, pcm, 1u, 2u);
  check_close(pcm[0], 0.25f);
  check_close(pcm[1], -0.5f);

  // Stage order: clamp runs after both gains rather than after pregain.
  ham_metadata_t order_meta = {0};
  add_tag(arena, &order_meta, "replaygain_track_gain", "-12.041199826 dB");
  cfg = (ham_processing_config_t){
      .pregain_db = 12.041199826f,
      .replaygain = HAM_REPLAYGAIN_TRACK,
      .prevent_clipping = true,
  };
  assert(ham_processing_resolve(&proc, &cfg, &order_meta, &err));
  check_close(proc.pregain_gain, 4.0f);
  check_close(proc.replaygain_gain, 0.25f);
  pcm[0] = 0.5f;
  ham_processing_apply(&proc, pcm, 1u, 1u);
  check_close(pcm[0], 0.5f);

  // Track and album tag selection with matching peaks.
  ham_metadata_t meta = {0};
  add_tag(arena, &meta, "replaygain_track_gain", " -6.020599913 dB ");
  add_tag(arena, &meta, "replaygain_track_peak", "0.8");
  add_tag(arena, &meta, "replaygain_album_gain", "-12.041199826 dB");
  add_tag(arena, &meta, "replaygain_album_peak", "0.4");
  cfg = (ham_processing_config_t){.replaygain = HAM_REPLAYGAIN_TRACK};
  assert(ham_processing_resolve(&proc, &cfg, &meta, &err));
  check_close(proc.replaygain_gain, 0.5f);
  cfg.replaygain = HAM_REPLAYGAIN_ALBUM;
  assert(ham_processing_resolve(&proc, &cfg, &meta, &err));
  check_close(proc.replaygain_gain, 0.25f);

  // Fallbacks: track -> album, album -> track, then unity when absent.
  ham_metadata_t album_only = {0};
  add_tag(arena, &album_only, "replaygain_album_gain", "-6.020599913 dB");
  add_tag(arena, &album_only, "replaygain_album_peak", "0.5");
  cfg.replaygain = HAM_REPLAYGAIN_TRACK;
  assert(ham_processing_resolve(&proc, &cfg, &album_only, &err));
  check_close(proc.replaygain_gain, 0.5f);

  ham_metadata_t track_only = {0};
  add_tag(arena, &track_only, "replaygain_track_gain", "-12.041199826 dB");
  cfg.replaygain = HAM_REPLAYGAIN_ALBUM;
  assert(ham_processing_resolve(&proc, &cfg, &track_only, &err));
  check_close(proc.replaygain_gain, 0.25f);

  ham_metadata_t malformed_track = {0};
  add_tag(arena, &malformed_track, "replaygain_track_gain", "loud");
  add_tag(arena, &malformed_track, "replaygain_album_gain", "-6.020599913 dB");
  cfg.replaygain = HAM_REPLAYGAIN_TRACK;
  assert(ham_processing_resolve(&proc, &cfg, &malformed_track, &err));
  check_close(proc.replaygain_gain, 0.5f);

  cfg.replaygain = HAM_REPLAYGAIN_TRACK;
  assert(ham_processing_resolve(&proc, &cfg, null, &err));
  assert(proc.replaygain_gain == 1.0f);
  cfg.replaygain = HAM_REPLAYGAIN_ALBUM;
  assert(ham_processing_resolve(&proc, &cfg, null, &err));
  assert(proc.replaygain_gain == 1.0f);

  // Malformed peak is ignored while the hard clamp still applies.
  ham_metadata_t bad_peak = {0};
  add_tag(arena, &bad_peak, "replaygain_track_gain", "-6.020599913 dB");
  add_tag(arena, &bad_peak, "replaygain_track_peak", "oops");
  cfg = (ham_processing_config_t){
      .replaygain = HAM_REPLAYGAIN_TRACK,
      .prevent_clipping = true,
  };
  assert(ham_processing_resolve(&proc, &cfg, &bad_peak, &err));
  check_close(proc.replaygain_gain, 0.5f);
  pcm[0] = 0.9f;
  ham_processing_apply(&proc, pcm, 1u, 1u);
  check_close(pcm[0], 0.45f);

  // Peak cap folds total gain into ReplayGain and clips past unity.
  ham_metadata_t peak_meta = {0};
  add_tag(arena, &peak_meta, "replaygain_track_gain", "+12.041199826 dB");
  add_tag(arena, &peak_meta, "replaygain_track_peak", "0.5");
  cfg = (ham_processing_config_t){
      .pregain_db = 6.020599913f,
      .replaygain = HAM_REPLAYGAIN_TRACK,
      .prevent_clipping = true,
  };
  assert(ham_processing_resolve(&proc, &cfg, &peak_meta, &err));
  check_close(proc.pregain_gain, 2.0f);
  check_close(proc.replaygain_gain, 1.0f);
  pcm[0] = 0.25f;
  pcm[1] = 1.0f;
  ham_processing_apply(&proc, pcm, 1u, 2u);
  check_close(pcm[0], 0.5f);
  check_close(pcm[1], 1.0f);

  // Without prevent_clipping, gains apply raw and can exceed unity.
  cfg.prevent_clipping = false;
  assert(ham_processing_resolve(&proc, &cfg, &peak_meta, &err));
  check_close(proc.pregain_gain, 2.0f);
  check_close(proc.replaygain_gain, 4.0f);
  pcm[0] = 0.25f;
  pcm[1] = -0.5f;
  ham_processing_apply(&proc, pcm, 1u, 2u);
  check_close(pcm[0], 2.0f);
  check_close(pcm[1], -4.0f);

  // Clipping without a peak tag still hard-clamps after gain.
  ham_metadata_t boost_only = {0};
  add_tag(arena, &boost_only, "replaygain_track_gain", "+12.041199826 dB");
  cfg = (ham_processing_config_t){
      .replaygain = HAM_REPLAYGAIN_TRACK,
      .prevent_clipping = true,
  };
  assert(ham_processing_resolve(&proc, &cfg, &boost_only, &err));
  check_close(proc.replaygain_gain, 4.0f);
  pcm[0] = 0.5f;
  pcm[1] = -0.5f;
  ham_processing_apply(&proc, pcm, 1u, 2u);
  check_close(pcm[0], 1.0f);
  check_close(pcm[1], -1.0f);

  arena_free(arena);
  return 0;
}
