#ifndef HAM_PROCESSING_H
#define HAM_PROCESSING_H

/**
 * @file processing.h
 * @brief Opt-in pregain and ReplayGain playback processing.
 */

/***********************************/

#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Resolve processing configuration into fixed linear stage gains.
 * @details Validates @p cfg and resolves ReplayGain tags from @p metadata,
 * which may be null to treat all tags as absent. Pregain is a finite dB value
 * in [-120, 24] converted with `10^(dB / 20)`. ReplayGain selects the track
 * or album gain and matching peak from lowercase tags
 * `replaygain_track_gain`, `replaygain_track_peak`,
 * `replaygain_album_gain`, and `replaygain_album_peak`; malformed or missing
 * gains are treated as absent. Track mode falls back from track to album gain
 * and then 0 dB, album mode falls back from album to track gain and then
 * 0 dB. Values may carry a trailing dB suffix. When @c prevent_clipping is
 * true and the selected peak is valid, total gain is capped so
 * `peak * total_gain <= 1`; the cap is folded into @c replaygain_gain. The
 * resolved gains are applied pregain first and ReplayGain second, before the
 * player output volume. Resolution does not allocate and never modifies
 * @p metadata.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p cfg must be valid and cannot be null.
 * - @p metadata may be null; when non-null it must be a valid snapshot.
 * - Any thread may call this on immutable metadata.
 *
 * @param out Receives resolved linear gains and the clipping flag, zeroed on
 * failure.
 * @param cfg Requested pregain, ReplayGain mode, and clipping policy.
 * @param metadata Optional source metadata snapshot, or null.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments or an invalid pregain
 * or ReplayGain mode with @p err set.
 */
b32 ham_processing_resolve(ham_processing_t *out,
                           const ham_processing_config_t *cfg,
                           const ham_metadata_t *metadata, ham_error_t *err);

//
//
//

/**
 * @brief Apply resolved processing gains to interleaved f32 PCM.
 * @details Multiplies each sample by pregain gain first and ReplayGain gain
 * second. When @c prevent_clipping is true, each result is hard-clamped to
 * [-1, 1] after both gains; when false, no clamping is performed. A resolved
 * disabled configuration skips writes entirely, leaving @p samples
 * bit-identical. The call does not allocate, block, or call user code.
 *
 * @pre
 * - @p proc must be resolved and cannot be null.
 * - @p samples must be valid for `frames * channels` interleaved floats and
 *   non-null when @p frames is nonzero.
 * - @p channels must be nonzero when @p frames is nonzero.
 * - Any thread may call this on immutable @p proc with caller-exclusive
 *   @p samples.
 *
 * @param proc Resolved processing state.
 * @param samples Interleaved f32 PCM modified in place.
 * @param frames Per-channel frame count.
 * @param channels Interleaved channel count.
 */
void ham_processing_apply(const ham_processing_t *proc, f32 *samples,
                          u32 frames, u32 channels);

#endif // !HAM_PROCESSING_H
