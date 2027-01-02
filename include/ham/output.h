#ifndef HAM_OUTPUT_H
#define HAM_OUTPUT_H

/**
 * @file output.h
 * @brief PipeWire-backed PCM output to a selectable sink.
 */

/***********************************/

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Prepare an output with the requested format and ring buffer.
 * @details Validates the requested F32LE device format, allocates the output
 * handle, ring buffer, and conversion scratch storage in @p arena, and
 * sizes the single-producer/single-consumer ring up front. No PipeWire
 * connection is made until @ref ham_output_start; before then the ring can
 * be driven headlessly through @ref ham_output_push and @ref ham_output_pull.
 * The output starts with application name @c "ham", stream name
 * @c "ham output", and no target override; use @ref ham_output_set_name and
 * @ref ham_output_set_target to change them before starting.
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
 * @brief Query PipeWire output sinks into an arena-owned list.
 * @details Connects a short-lived PipeWire client, enumerates registry nodes
 * whose @c media.class is @c "Audio/Sink", and copies each node's
 * @c node.name and human-readable description into @p arena. Entries are
 * sorted by description then name, and at most @ref HAM_SINK_MAX sinks are
 * returned. The call is synchronous and waits a bounded time for the
 * registry sync; it does not start an output or alter existing outputs.
 *
 * @pre
 * - @p arena and @p out must be valid and cannot be null.
 * - Any thread may call this; it blocks while connecting to PipeWire.
 *
 * @param arena Arena that owns the returned sink list.
 * @param out Receives the sink list, zeroed on failure.
 * @param err Optional error string, or null.
 *
 * @return True when enumeration completed, false on invalid arguments or a
 * PipeWire connection or sync failure with @p err set.
 */
b32 ham_output_query_sinks(arena_t *arena, ham_sink_list_t *out,
                           ham_error_t *err);

//
//
//

/**
 * @brief Set the PipeWire application and stream names.
 * @details Copies @p app_name and @p stream_name into the output for use on
 * the next @ref ham_output_start. The names are reported as the PipeWire
 * application name, media name, node name, and node description. Passing null
 * for a name restores its default value, @c "ham" or @c "ham output". A
 * non-null name must be non-empty and shorter than @ref HAM_OUTPUT_NAME_MAX.
 * Changing names while the output is started fails.
 *
 * @pre
 * - @p out may be null when failure is expected.
 * - Call from the caller's control thread, not concurrently with
 *   @ref ham_output_start, @ref ham_output_stop, or @ref ham_output_close.
 *
 * @param out The output to configure.
 * @param app_name PipeWire application name, or null for @c "ham".
 * @param stream_name PipeWire stream and node name, or null for
 *   @c "ham output".
 * @param err Optional error string, or null.
 *
 * @return True on success, false on a null output, a started output, an
 * empty or over-cap name, with @p err set.
 */
b32 ham_output_set_name(ham_output_t *out, const cstr *app_name,
                        const cstr *stream_name, ham_error_t *err);

//
//
//

/**
 * @brief Select the PipeWire target sink by node name or serial.
 * @details Copies @p target into the output and sets PipeWire's
 * @c target.object property when the stream connects, so the next
 * @ref ham_output_start links to that sink instead of the default sink.
 * Passing null or an empty string clears the target and restores the default
 * sink. The target is not checked for existence until @ref ham_output_start.
 * Changing the target while the output is started fails; stop the output
 * first, change it, and start again.
 *
 * @pre
 * - @p out may be null when failure is expected.
 * - Call from the caller's control thread, not concurrently with
 *   @ref ham_output_start, @ref ham_output_stop, or @ref ham_output_close.
 *
 * @param out The output to configure.
 * @param target Target sink node name or object serial, or null for the
 *   default sink.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on a null output, a started output, or an
 * over-cap target with @p err set.
 */
b32 ham_output_set_target(ham_output_t *out, const cstr *target,
                          ham_error_t *err);

//
//
//

/**
 * @brief Connect the output to the selected or default PipeWire sink.
 * @details Creates a PipeWire thread loop, context, core, and playback
 * stream, negotiates F32LE with the requested sample rate and channels,
 * connects to the configured target sink or the default sink when no target
 * was set, and waits up to five seconds for the stream to leave the
 * connecting state. The configured application name and stream name are
 * applied to the stream. The process callback pulls from the ring through
 * @ref ham_output_pull on PipeWire's real-time thread. Calling this while
 * already started fails; after @ref ham_output_stop it may be called again.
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
 * @brief Pause or resume the active PipeWire stream.
 * @details Deactivates the active PipeWire stream while @p paused is true so
 * its process callback stops pulling and silence fill is not counted as an
 * underrun. On false the stream is reactivated and latency reporting resumes.
 * Pending ring audio, fades, counters, tap state, and configuration are kept.
 * When the output is not started, the paused flag is recorded for manual
 * pulls. Starting an output clears the paused flag. Live switch preserves it.
 *
 * @pre
 * - @p out may be null when failure is expected.
 * - Call from the caller's control thread; pulls may run concurrently, but do
 *   not call concurrently with @ref ham_output_start, @ref ham_output_stop,
 *   @ref ham_output_close, @ref ham_output_switch, or another set-paused call.
 *
 * @param out The output to pause or resume.
 * @param paused True to pause, false to resume.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on a null output or PipeWire activation
 * failure with @p err set.
 */
b32 ham_output_set_paused(ham_output_t *out, b32 paused, ham_error_t *err);

//
//
//

/**
 * @brief Switch the running PipeWire backend to a new identity and target.
 * @details Builds and connects a second inactive PipeWire stream with the
 * candidate identity and target while the current stream keeps playing. The
 * candidate reaches connected state before any state is swapped; on success
 * the old stream is stopped and destroyed, the new stream is activated, and
 * the output continues with its ring, conversion state, fades, counters, tap,
 * and latency offset untouched. A paused output keeps the replacement stream
 * inactive until @ref ham_output_set_paused resumes it. On failure the current
 * stream and identity remain active and unchanged. A null @p app_name or
 * @p stream_name restores the default name; a null or empty @p target clears
 * target routing.
 *
 * @pre
 * - @p out may be null when failure is expected.
 * - The output must be started with @ref ham_output_start.
 * - Call from the caller's control thread; pushes may continue concurrently,
 *   but do not call concurrently with stop, close, @ref ham_output_set_paused,
 *   or another switch.
 *
 * @param out The started output to switch.
 * @param app_name New PipeWire application name, or null for the default.
 * @param stream_name New PipeWire stream and node name, or null for the
 * default.
 * @param target New target sink node name or serial, or null/empty to clear.
 * @param err Optional error string, or null.
 *
 * @return True when the new backend is active, false when the output is null,
 * not started, either name is invalid, or backend construction fails with
 * @p err set and the old stream preserved.
 */
b32 ham_output_switch(ham_output_t *out, const cstr *app_name,
                      const cstr *stream_name, const cstr *target,
                      ham_error_t *err);

//
//
//

/**
 * @brief Convert and enqueue interleaved f32 PCM.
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
 * @details Audio callback entry point. Copies up to @p frames interleaved
 * f32 frames from the ring into @p dst at the output channel count, applies
 * the current output volume and any active flush fade-out or fade-in ramp,
 * and zero-fills the remainder when the ring has fewer frames. A pull that
 * fills silence increments the underrun counter once unless the output is
 * paused with @ref ham_output_set_paused. The call never waits, locks,
 * allocates, logs, or calls user code, so it is safe for PipeWire's real-time
 * process callback and for a fake process callback in headless tests.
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
 * @brief Set a manual playback latency offset.
 * @details Stores a signed frame trim added to the PipeWire latency estimate
 * reported by @ref ham_output_stats and @ref ham_player_state. Positive
 * values add latency and negative values trim it; effective latency is
 * clamped to zero when the offset is more negative than the estimate. The
 * offset persists across start and stop and does not delay or buffer audio.
 *
 * @pre
 * - @p out may be null when failure is expected.
 * - May be called from any thread; the value is stored atomically.
 *
 * @param out The output to update.
 * @param frames Signed latency offset in output frames.
 *
 * @return True on success, false on a null output.
 */
b32 ham_output_set_latency_offset(ham_output_t *out, i32 frames);

//
//
//

/**
 * @brief Set the linear output volume applied when PCM is pulled.
 * @details Scales every frame read from the output ring by a linear gain in
 * [0, 1] on the next @ref ham_output_pull, including audio already queued,
 * so changes take effect without waiting for the ring to drain. The value
 * persists across start, stop, and live output switch. This applies no other
 * automatic gain, normalization, or tone processing.
 *
 * @pre
 * - @p out may be null when failure is expected.
 * - @p volume must be finite and within [0, 1].
 * - May be called from any thread; the value is stored atomically.
 *
 * @param out The output to update.
 * @param volume Linear gain in [0, 1].
 *
 * @return True on success, false on a null output or out-of-range volume.
 */
b32 ham_output_set_volume(ham_output_t *out, f32 volume);

//
//
//

/**
 * @brief Open a PCM tap ring fed by the output pull path.
 * @details Allocates a tap handle and ring in the arena that owns @p out.
 * The tap captures interleaved output-format f32 frames as
 * @ref ham_output_pull delivers them to the device, including fades and
 * underrun silence, so consumers see the PCM actually pulled for playback.
 * The ring holds up to @p frames frames; when it is full, new frames beyond
 * the free space are dropped rather than overwriting unread data. Only one
 * tap may be open on an output at a time.
 *
 * @pre
 * - @p out must be an open output.
 * - @p frames must be in `1..HAM_MAX_FRAMES_PER_READ`.
 * - Call from the caller's control thread, not concurrently with
 *   @ref ham_output_tap_close or another @ref ham_output_tap_open.
 *
 * @param out The output to tap.
 * @param frames Tap ring capacity in output frames.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments, an existing tap, or
 * allocation failure with @p err set.
 */
b32 ham_output_tap_open(ham_output_t *out, u32 frames, ham_error_t *err);

//
//
//

/**
 * @brief Drain captured output PCM from the tap ring.
 * @details Copies up to @p max_frames interleaved output-format f32 frames,
 * oldest first, and advances the tap read position. Returns 0 when no frames
 * are available. The caller supplies a buffer with room for
 * `max_frames * output_channels` floats; output channels and sample rate are
 * reported by @ref ham_output_stats or @ref ham_player_state. Safe to call
 * while @ref ham_output_pull runs; serialize calls to this function and
 * @ref ham_output_tap_clear from one consumer thread.
 *
 * @pre
 * - @p out must be an open output with an open tap.
 * - @p dst must be valid and non-null when @p max_frames is nonzero.
 * - @p max_frames must be greater than zero.
 * - May be called from any thread; do not call concurrently with
 *   @ref ham_output_tap_clear.
 *
 * @param out The tapped output.
 * @param dst Writable interleaved output-format buffer.
 * @param max_frames Maximum frames to copy.
 * @param err Optional error string, or null.
 *
 * @return Frames copied, 0 when empty, or -1 on an invalid argument, absent
 * tap, or closed tap with @p err set.
 */
i32 ham_output_tap_read(ham_output_t *out, f32 *dst, u32 max_frames,
                        ham_error_t *err);

//
//
//

/**
 * @brief Discard unread frames in the output tap ring.
 * @details Advances the tap read position to the current write position so
 * queued tap frames are skipped. The output ring and pull path are not
 * affected. Do not call concurrently with @ref ham_output_tap_read.
 *
 * @pre
 * - @p out may be null.
 * - @p out must have an open tap for frames to be discarded.
 * - Call from the consumer thread; not concurrently with
 *   @ref ham_output_tap_read.
 *
 * @param out The tapped output, or null.
 */
void ham_output_tap_clear(ham_output_t *out);

//
//
//

/**
 * @brief Detach and disable the output tap ring.
 * @details Clears the output's tap pointer so subsequent pulls stop writing
 * to it and @ref ham_output_tap_read reports no tap. Memory stays in the
 * output's arena; the output may continue playing without a tap. Passing null
 * or an untapped output does nothing.
 *
 * @pre
 * - @p out may be null.
 * - Call from the caller's control thread; pulls may still be running and
 *   observe the detach atomically.
 * - Do not call concurrently with @ref ham_output_tap_open.
 *
 * @param out The tapped output, or null.
 */
void ham_output_tap_close(ham_output_t *out);

//
//
//

/**
 * @brief Disconnect the PipeWire stream and stop its thread loop.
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
