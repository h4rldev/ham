#ifndef HAM_FFT_H
#define HAM_FFT_H

/**
 * @file fft.h
 * @brief Caller-driven complex FFT and real DFT plans.
 */

/***********************************/

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Create a transform plan for one length, kind, and direction.
 *
 * @details Allocates the opaque plan and any scratch in @p arena and
 * initializes the backend transform internally. A complex plan transforms
 * @p length @ref ham_complex_t values; a real forward plan transforms
 * @p length @c f32 samples into `length / 2 + 1` complex bins; a real inverse
 * plan transforms `length / 2 + 1` complex bins into @p length @c f32
 * samples. Forward transforms are unnormalized and inverse transforms are
 * scaled by `1 / length`, so an inverse round trip returns the input. Lengths
 * are not limited to powers of two; real plans require a multiple of 4. The
 * plan must be closed with @ref ham_fft_close before @p arena is released.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p arena may be null only when failure is expected.
 * - @p length must be in `1..HAM_FFT_MAX_LENGTH`; real plans additionally
 *   require `length % 4 == 0`.
 * - Any thread may call this; it allocates only in @p arena.
 *
 * @param out Receives the plan, or null on failure.
 * @param arena Arena that owns the plan and its scratch buffers.
 * @param kind Complex FFT or real DFT.
 * @param inverse True for an inverse transform, false for forward.
 * @param length Transform length in samples.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments, unsupported length,
 * or backend initialization failure with @p err set.
 */
b32 ham_fft_create(ham_fft_t **out, arena_t *arena, ham_fft_kind_t kind,
                   b32 inverse, u32 length, ham_error_t *err);

//
//
//

/**
 * @brief Execute a transform over caller-owned buffers.
 *
 * @details Writes the transform of @p in into @p out without allocating and
 * without modifying @p in. Buffer extents follow the plan: a complex plan
 * takes @p length @ref ham_complex_t values for both @p in and @p out; a real
 * forward plan takes @p length @c f32 samples in @p in and
 * `length / 2 + 1` @ref ham_complex_t bins in @p out; a real inverse plan
 * takes `length / 2 + 1` @ref ham_complex_t bins in @p in and @p length
 * @c f32 samples in @p out. Forward output is unnormalized and inverse output
 * is scaled by `1 / length`. @p out and @p in must not overlap. A single plan
 * is not internally synchronized for concurrent calls.
 *
 * @pre
 * - @p plan must be open and not closed.
 * - @p out and @p in must be valid, non-overlapping, and large enough for the
 *   plan's kind, direction, and length.
 * - Any thread may call this on a plan it does not share concurrently.
 *
 * @param plan Open transform plan.
 * @param out Output buffer.
 * @param in Input buffer, left unmodified.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on a null or closed plan or a null buffer
 * with @p err set.
 */
b32 ham_fft_transform(ham_fft_t *plan, void *out, const void *in,
                      ham_error_t *err);

//
//
//

/**
 * @brief Close a plan and release its backend transform context.
 *
 * @details Calls the backend cleanup for the transform context created by
 * @ref ham_fft_create. The plan's arena memory is not freed here; releasing
 * @p arena reclaims it. Passing null does nothing.
 *
 * @pre @p plan may be null. It must not be in use by another thread.
 *
 * @param plan Plan to close, or null.
 */
void ham_fft_close(ham_fft_t *plan);

#endif // !HAM_FFT_H
