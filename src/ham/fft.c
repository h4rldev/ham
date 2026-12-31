/***********************************/

#include <string.h>

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/ffmpeg_types.h>
#include <ham/fft.h>
#include <ham/types.h>

/***********************************/

/** @brief Private FFT state behind @ref ham_fft_t. */
struct ham_fft {
  av_tx_context_t *ctx;   /**< Backend transform context. */
  av_tx_fn_t fn;          /**< Backend transform function. */
  ham_complex_t *scratch; /**< Copy of real inverse input, or null. */
  u32 length;             /**< Transform length in samples. */
  u32 bins;               /**< Complex bins for a real plan. */
  ham_fft_kind_t kind;    /**< Complex FFT or real DFT. */
  b32 inverse;            /**< True for inverse transform. */
  f32 scale;              /**< Inverse normalization factor. */
};

//
//
//

_Static_assert(sizeof(ham_complex_t) == sizeof(av_complex_float_t),
               "ham_complex_t must match AVComplexFloat");

//
//
//

b32 ham_fft_create(ham_fft_t **out, arena_t *arena, ham_fft_kind_t kind,
                   b32 inverse, u32 length, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "fft output is null");
    return false;
  }

  *out = null;
  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (kind != HAM_FFT_COMPLEX && kind != HAM_FFT_REAL) {
    ham_error_set(err, "fft kind is invalid");
    return false;
  }

  if (length == 0u || length > HAM_FFT_MAX_LENGTH) {
    ham_error_set(err, "fft length is invalid");
    return false;
  }

  if (kind == HAM_FFT_REAL && (length % 4u) != 0u) {
    ham_error_set(err, "fft real length must be a multiple of 4");
    return false;
  }

  ham_fft_t *plan = arena_alloc_zeroed(arena, ham_fft_t, 1);
  if (!plan) {
    ham_error_set(err, "failed to allocate fft plan");
    return false;
  }

  plan->length = length;
  plan->kind = kind;
  plan->inverse = inverse;
  plan->scale = 1.0f / (f32)length;
  if (kind == HAM_FFT_REAL)
    plan->bins = length / 2u + 1u;

  if (kind == HAM_FFT_REAL && inverse) {
    plan->scratch = arena_alloc(arena, ham_complex_t, (size_t)plan->bins);
    if (!plan->scratch) {
      ham_error_set(err, "failed to allocate fft scratch");
      return false;
    }
  }

  av_tx_type_t type =
      kind == HAM_FFT_COMPLEX ? AV_TX_FLOAT_FFT : AV_TX_FLOAT_RDFT;
  f32 scale = (kind == HAM_FFT_REAL && inverse) ? plan->scale : 1.0f;
  if (av_tx_init(&plan->ctx, &plan->fn, type, inverse ? 1 : 0, (int)length,
                 &scale, AV_TX_UNALIGNED) < 0) {
    ham_error_set(err, "failed to initialize fft transform");
    return false;
  }

  *out = plan;
  return true;
}

b32 ham_fft_transform(ham_fft_t *plan, void *out, const void *in,
                      ham_error_t *err) {
  ham_error_clear(err);
  if (!plan) {
    ham_error_set(err, "fft plan is null");
    return false;
  }

  if (!plan->ctx || !plan->fn) {
    ham_error_set(err, "fft plan is closed");
    return false;
  }

  if (!out) {
    ham_error_set(err, "fft output is null");
    return false;
  }

  if (!in) {
    ham_error_set(err, "fft input is null");
    return false;
  }

  if (plan->kind == HAM_FFT_REAL && plan->inverse) {
    memcpy(plan->scratch, in, (size_t)plan->bins * sizeof(ham_complex_t));
    plan->fn(plan->ctx, out, plan->scratch, (ptrdiff_t)sizeof(ham_complex_t));
    return true;
  }

  if (plan->kind == HAM_FFT_REAL) {
    plan->fn(plan->ctx, out, (void *)in, (ptrdiff_t)sizeof(f32));
    return true;
  }

  plan->fn(plan->ctx, out, (void *)in, (ptrdiff_t)sizeof(ham_complex_t));
  if (plan->inverse) {
    ham_complex_t *values = out;
    for (u32 i = 0; i < plan->length; i++) {
      values[i].re *= plan->scale;
      values[i].im *= plan->scale;
    }
  }

  return true;
}

void ham_fft_close(ham_fft_t *plan) {
  if (!plan)
    return;

  if (plan->ctx)
    av_tx_uninit(&plan->ctx);

  plan->fn = null;
}
