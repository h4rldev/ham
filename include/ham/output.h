#ifndef HAM_OUTPUT_H
#define HAM_OUTPUT_H

/**
 * @file output.h
 * @brief PipeWire-backed PCM output to the default sink.
 */

/***********************************/

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Prepare an output with the requested format and ring buffer.
 *
 * @details Validates the requested F32LE device format, allocates the output
 * handle, ring buffer, and conversion scratch storage in @p arena, and
 * sizes the single-producer/single-consumer ring up front. No PipeWire
 * connection is made until @ref ham_output_start; before then the ring can
 * be driven headlessly through @ref ham_output_push and @ref ham_output_pull.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p arena must be valid and cannot be null.
 * - @p format must not be null, and its sample rate and channel count must
 *   be nonzero and within @ref HAM_MAX_SAMPLE_RATE and
 *   @ref HAM_MAX_CHANNELS.
 * - Any thread may call this; the output is not shared yet.
 *
 * @param out Receives the output handle, or null on failure.
 * @param arena Arena that owns the output handle and its buffers.
 * @param format Requested device sample rate and channel count.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments with @p err set.
 */
b32 ham_output_open(ham_output_t **out, arena_t *arena,
                    const ham_output_format_t *format, ham_error_t *err);

//
//
//

/**
 * @brief Connect the output to PipeWire's default sink.
 *
 * @details Creates a PipeWire thread loop, context, core, and playback
 * stream, negotiates F32LE with the requested sample rate and channels,
 * connects to the default sink, and waits up to five seconds for the stream
 * to leave the connecting state. The process callback pulls from the ring
 * through @ref ham_output_pull on PipeWire's real-time thread. Calling this
 * while already started fails; after @ref ham_output_stop it may be called
 * again.
 *
 * @pre
 * - @p out must be an open output.
 * - Call from the caller's control thread, not from the audio callback and
 *   not while another thread closes the output.
 *
 * @param out The open output to start.
 * @param err Optional error string, or null.
 *
 * @return True when connected, false on an invalid argument, PipeWire
 * failure, or connection timeout with @p err set.
 */
b32 ham_output_start(ham_output_t *out, ham_error_t *err);

//
//
//

/**
 * @brief Convert and enqueue interleaved f32 PCM.
 *
 * @details Converts @p pcm from its sample rate and channel count to the
 * output format through libswresample and queues the whole chunk into the
 * ring buffer. The conversion context is created or reconfigured on the
 * calling thread when the input format changes; the audio callback never
 * allocates or blocks. Input frames are limited to
 * @ref HAM_MAX_FRAMES_PER_READ, and the converted chunk must fit both the
 * preallocated scratch buffer and the free ring space. When the ring lacks
 * room the call queues nothing and returns zero accepted input frames, so
 * the caller can retry after the device consumes more.
 *
 * @pre
 * - @p out must be an open output.
 * - @p pcm must be valid, with non-null @c samples and a sample rate,
 *   channel count, and frame count within the caps when nonzero.
 * - Only one producer thread may call this at a time; it may run concurrently
 *   with @ref ham_output_pull and @ref ham_output_stats, but not with
 *   @ref ham_output_close.
 *
 * @param out The open output.
 * @param pcm Interleaved f32 PCM at any supported rate and channel count.
 * @param err Optional error string, or null.
 *
 * @return Number of input frames accepted (all or zero), or -1 on invalid
 * input or conversion failure with @p err set.
 */
i32 ham_output_push(ham_output_t *out, const ham_pcm_t *pcm, ham_error_t *err);

//
//
//

/**
 * @brief Fill a device buffer from the ring, padding underruns with silence.
 *
 * @details Audio callback entry point. Copies up to @p frames interleaved
 * f32 frames from the ring into @p dst at the output channel count, applies
 * an active flush fade-out or fade-in ramp, and zero-fills the remainder
 * when the ring has fewer frames. A pull that fills silence increments the
 * underrun counter once. The call never waits, locks, allocates, logs, or
 * calls user code, so it is safe for PipeWire's real-time process callback
 * and for a fake process callback in headless tests.
 *
 * @pre
 * - @p out must be an open output.
 * - @p dst must have room for `frames * channels` floats when @p frames is
 *   nonzero; it may be null only when @p frames is zero.
 * - May run concurrently with one @ref ham_output_push producer and with
 *   @ref ham_output_stats; must not run concurrently with
 *   @ref ham_output_stop or @ref ham_output_close.
 *
 * @param out The open output.
 * @param dst Device buffer for interleaved f32 output.
 * @param frames Device frames to write.
 */
void ham_output_pull(ham_output_t *out, f32 *dst, u32 frames);

//
//
//

/**
 * @brief Discard PCM queued in the output ring without disconnecting.
 *
 * @details Advances the consumer position to the current producer position so
 * queued frames are skipped; the conversion state and played-frame and
 * underrun counters are kept. Pulls fade out from the last emitted frame and
 * fade the next queued audio in over a short de-click ramp; the fade-out
 * frames are synthesized and do not count as played frames. Safe against a
 * concurrent pull callback, which observes the flush through its atomic
 * position update. The caller must ensure no producer is inside
 * @ref ham_output_push when flushing.
 *
 * @pre
 * - @p out may be null.
 * - Call from the caller's control thread; not concurrently with
 *   @ref ham_output_push.
 *
 * @param out The output to flush, or null.
 */
void ham_output_flush(ham_output_t *out);

//
//
//

/**
 * @brief Read polled counters from the output.
 *
 * @details Loads the ring position, played-frame, and underrun counters with
 * atomic loads; it never touches PipeWire and never blocks. Safe to call
 * from the caller's frame loop while the audio callback runs.
 *
 * @pre
 * - @p out must be an open output; it may be null only when failure is
 *   expected.
 * - @p stats must be valid and cannot be null.
 *
 * @param out The open output.
 * @param stats Receives the current snapshot.
 *
 * @return True on success, false on a null argument with @p stats zeroed.
 */
b32 ham_output_stats(const ham_output_t *out, ham_output_stats_t *stats);

//
//
//

/**
 * @brief Disconnect the PipeWire stream and stop its thread loop.
 *
 * @details Joins the PipeWire thread loop before destroying the stream, core,
 * context, and loop, so no callback can run after it returns. Does nothing
 * when the output is not started. The ring and conversion state are kept so
 * @ref ham_output_start can connect again; @ref ham_output_close still
 * releases everything.
 *
 * @pre
 * - @p out may be null.
 * - Call from the caller's control thread, not from the audio callback and
 *   not while a push or pull is in progress.
 *
 * @param out The output to stop, or null.
 */
void ham_output_stop(ham_output_t *out);

//
//
//

/**
 * @brief Stop and release all output resources.
 *
 * @details Stops the backend if needed and frees the resampler. The handle,
 * ring, and scratch storage stay in the caller's arena until the arena is
 * reset or freed; the output must not be used afterward. Passing null does
 * nothing.
 *
 * @pre @p out may be null.
 *
 * @param out The output to close, or null.
 */
void ham_output_close(ham_output_t *out);

#endif // !HAM_OUTPUT_H
