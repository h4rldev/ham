/***********************************/

#include <assert.h>

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/fft.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Assert two floats stay within transform tolerance.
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
 * @brief Assert a complex value stays within transform tolerance.
 *
 * @param actual Actual value.
 * @param re Expected real part.
 * @param im Expected imaginary part.
 */
static void check_complex(ham_complex_t actual, f32 re, f32 im) {
  check_close(actual.re, re);
  check_close(actual.im, im);
}

//
//
//

int main(void) {
  arena_t *arena = arena_new(MiB(16), MiB(1));
  assert(arena != null);
  ham_error_t err = {0};
  ham_fft_t *plan = null;

  assert(!ham_fft_create(null, arena, HAM_FFT_COMPLEX, false, 8u, &err));
  assert(err.message != null);
  assert(!ham_fft_create(&plan, null, HAM_FFT_COMPLEX, false, 8u, &err));
  assert(plan == null && err.message != null);
  assert(!ham_fft_create(&plan, arena, (ham_fft_kind_t)7, false, 8u, &err));
  assert(plan == null && err.message != null);
  assert(!ham_fft_create(&plan, arena, HAM_FFT_COMPLEX, false, 0u, &err));
  assert(plan == null && err.message != null);
  assert(!ham_fft_create(&plan, arena, HAM_FFT_COMPLEX, false,
                         HAM_FFT_MAX_LENGTH + 1u, &err));
  assert(plan == null && err.message != null);
  assert(!ham_fft_create(&plan, arena, HAM_FFT_REAL, false, 6u, &err));
  assert(plan == null && err.message != null);
  assert(!ham_fft_create(&plan, arena, HAM_FFT_REAL, true, 10u, &err));
  assert(plan == null && err.message != null);

  // Complex impulse at length 5, non-power-of-two.
  const u32 impulse_len = 5u;
  assert(
      ham_fft_create(&plan, arena, HAM_FFT_COMPLEX, false, impulse_len, &err));
  assert(plan != null && err.message == null);
  ham_complex_t impulse_in[5] = {0};
  ham_complex_t impulse_out[5] = {0};
  impulse_in[0] = (ham_complex_t){1.0f, 0.0f};
  assert(ham_fft_transform(plan, impulse_out, impulse_in, &err));
  for (u32 i = 0; i < impulse_len; i++)
    check_complex(impulse_out[i], 1.0f, 0.0f);
  ham_fft_close(plan);

  // Complex single tone lands in one bin at unnormalized amplitude N.
  const u32 tone_len = 4u;
  assert(ham_fft_create(&plan, arena, HAM_FFT_COMPLEX, false, tone_len, &err));
  ham_complex_t tone_in[4] = {
      {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}, {0.0f, -1.0f}};
  ham_complex_t tone_out[4] = {0};
  assert(ham_fft_transform(plan, tone_out, tone_in, &err));
  check_complex(tone_out[0], 0.0f, 0.0f);
  check_complex(tone_out[1], 4.0f, 0.0f);
  check_complex(tone_out[2], 0.0f, 0.0f);
  check_complex(tone_out[3], 0.0f, 0.0f);
  ham_fft_close(plan);

  // Complex inverse round trip is unnormalized forward then 1/N inverse.
  const u32 round_len = 12u;
  ham_complex_t round_in[12];
  for (u32 i = 0; i < round_len; i++) {
    round_in[i].re = (f32)i * 0.25f - 1.0f;
    round_in[i].im = (f32)(round_len - i) * 0.125f;
  }
  ham_complex_t round_mid[12] = {0};
  ham_complex_t round_out[12] = {0};
  assert(ham_fft_create(&plan, arena, HAM_FFT_COMPLEX, false, round_len, &err));
  assert(ham_fft_transform(plan, round_mid, round_in, &err));
  ham_fft_close(plan);
  ham_complex_t round_saved[12];
  for (u32 i = 0; i < round_len; i++)
    round_saved[i] = round_mid[i];
  assert(ham_fft_create(&plan, arena, HAM_FFT_COMPLEX, true, round_len, &err));
  assert(ham_fft_transform(plan, round_out, round_mid, &err));
  for (u32 i = 0; i < round_len; i++) {
    check_complex(round_out[i], round_in[i].re, round_in[i].im);
    check_complex(round_mid[i], round_saved[i].re, round_saved[i].im);
  }
  ham_fft_close(plan);

  // Real forward impulse at non-power-of-two length 12 yields unit bins.
  const u32 real_len = 12u;
  const u32 bins = real_len / 2u + 1u;
  f32 real_impulse[12] = {0};
  ham_complex_t real_bins[7] = {0};
  real_impulse[0] = 1.0f;
  assert(ham_fft_create(&plan, arena, HAM_FFT_REAL, false, real_len, &err));
  assert(ham_fft_transform(plan, real_bins, real_impulse, &err));
  for (u32 i = 0; i < bins; i++)
    check_complex(real_bins[i], 1.0f, 0.0f);
  ham_fft_close(plan);

  // Real single tone [1, 0, -1, 0] repeated lands in bin 3 with amplitude 6.
  f32 real_tone[12];
  for (u32 i = 0; i < real_len; i++) {
    u32 phase = i % 4u;
    real_tone[i] = phase == 0u ? 1.0f : (phase == 2u ? -1.0f : 0.0f);
  }
  assert(ham_fft_create(&plan, arena, HAM_FFT_REAL, false, real_len, &err));
  assert(ham_fft_transform(plan, real_bins, real_tone, &err));
  for (u32 i = 0; i < bins; i++)
    check_complex(real_bins[i], i == 3u ? 6.0f : 0.0f, 0.0f);
  ham_fft_close(plan);

  // Real inverse round trip preserves the input and returns the original.
  f32 real_in[12];
  for (u32 i = 0; i < real_len; i++)
    real_in[i] = (f32)i * 0.125f - 0.5f;
  f32 real_saved[12];
  for (u32 i = 0; i < real_len; i++)
    real_saved[i] = real_in[i];
  ham_complex_t real_spectrum[7] = {0};
  ham_complex_t real_spectrum_saved[7] = {0};
  f32 real_out[12] = {0};
  assert(ham_fft_create(&plan, arena, HAM_FFT_REAL, false, real_len, &err));
  assert(ham_fft_transform(plan, real_spectrum, real_in, &err));
  for (u32 i = 0; i < real_len; i++)
    assert(real_in[i] == real_saved[i]);
  for (u32 i = 0; i < bins; i++)
    real_spectrum_saved[i] = real_spectrum[i];
  ham_fft_close(plan);
  assert(ham_fft_create(&plan, arena, HAM_FFT_REAL, true, real_len, &err));
  assert(ham_fft_transform(plan, real_out, real_spectrum, &err));
  for (u32 i = 0; i < real_len; i++)
    check_close(real_out[i], real_in[i]);
  for (u32 i = 0; i < bins; i++)
    check_complex(real_spectrum[i], real_spectrum_saved[i].re,
                  real_spectrum_saved[i].im);

  // Transform validation, including closed plans, and close(null) safety.
  assert(!ham_fft_transform(null, real_out, real_spectrum, &err));
  assert(err.message != null);
  assert(!ham_fft_transform(plan, null, real_spectrum, &err));
  assert(err.message != null);
  assert(!ham_fft_transform(plan, real_out, null, &err));
  assert(err.message != null);
  ham_fft_close(plan);
  assert(!ham_fft_transform(plan, real_out, real_spectrum, &err));
  assert(err.message != null);
  ham_fft_close(plan);
  ham_fft_close(null);

  arena_free(arena);
  return 0;
}
