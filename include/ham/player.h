#ifndef HAM_PLAYER_H
#define HAM_PLAYER_H

/**
 * @file player.h
 * @brief Threaded player composing the decoder and PipeWire output.
 */

/***********************************/

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Create a player and prepare its output backend.
 * @details Initializes the player's mutexes and condition variable, validates
 * @p cfg->format, @p cfg->processing, and @c cfg->crossfade_frames, and either
 * opens a PipeWire output owned by the player or validates and borrows
 * @p cfg->output. No decode thread runs until @ref ham_player_open. Names and
 * @c cfg->target are copied into the player's output before it starts,
 * allowing multiple players to use distinct PipeWire streams and sinks. The
 * player starts at volume 1.0 and state @ref HAM_PLAYER_STOPPED.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p arena must be valid and cannot be null.
 * - @p cfg must not be null, and its format sample rate and channel count
 *   must be nonzero and within @ref HAM_MAX_SAMPLE_RATE and
 *   @ref HAM_MAX_CHANNELS.
 * - A borrowed @p cfg->output must be open and match @p cfg->format.
 * - Call from the player's control thread; the player is not shared yet.
 *
 * @param out Receives the player handle, or null on failure.
 * @param arena Arena that owns the player handle and its buffers.
 * @param cfg Player format, processing, output identity and target, and
 * optional borrowed output.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments or initialization
 * failure with @p err set.
 */
b32 ham_player_create(ham_player_t **out, arena_t *arena,
                      const ham_player_config_t *cfg, ham_error_t *err);

//
//
//

/**
 * @brief Open an audio source and start the player's decode thread.
 * @details Replaces any previously open source and any queued next source:
 * the prior decode thread is joined and its decoders closed before the new
 * source is probed. When processing is configured, its ReplayGain stages are
 * resolved from the opened source's metadata before the decode thread starts.
 * On success the decode thread waits for transport commands, state is
 * @ref HAM_PLAYER_STOPPED, position is zero, and the stream parameters are
 * reported through @ref ham_player_state. A provided source's borrowed memory
 * or path must remain valid until the player opens another source or is
 * destroyed. Opening releases all track storage, so any snapshot previously
 * returned by @ref ham_player_metadata is invalid after this call, even when
 * the open fails.
 *
 * @pre
 * - @p p must be a player created by @ref ham_player_create.
 * - @p source must be initialized.
 * - Call from the player's control thread; do not call concurrently with
 *   @ref ham_player_destroy or another @ref ham_player_open.
 *
 * @param p The player to configure.
 * @param source Source description to open.
 * @param err Optional error string, or null.
 *
 * @return True when the source opened and the decode thread started, false
 * on invalid, malformed, or unreadable input with @p err set.
 */
b32 ham_player_open(ham_player_t *p, const ham_source_t *source,
                    ham_error_t *err);

//
//
//

/**
 * @brief Queue one next source for gapless handoff at end of stream.
 * @details Accepts one pending next source while the current track is open.
 * The decode worker opens and preloads it before the current decoder reaches
 * EOF, resolving its processing stages from its own metadata. At EOF the next
 * track's PCM is queued directly after the remaining current PCM and the
 * reported track parameters, metadata, and position switch when output
 * consumption reaches the handoff boundary. Any source sample rate or channel
 * count is converted by the output backend; matching formats preserve every
 * output frame with no inserted silence or fade. When @c crossfade_frames is
 * nonzero and both tracks share the same native sample rate and channel count,
 * the last and first @c crossfade_frames output frames are overlapped with an
 * equal-power cross-fade instead, shortening total playback by the overlap;
 * mismatched formats still hand off gaplessly without overlap. Buffered
 * cross-fade frames are discarded when transport rewinds, pauses, stops, or
 * opens another source. The queued slot is single:
 * calling this while a next source is pending, preloaded, or already handing
 * off fails without changing it. A malformed or unreadable next source does
 * not interrupt the current track; it moves the player to @ref HAM_PLAYER_ERROR
 * when the current track reaches its end. The source's borrowed memory, path,
 * URL, or headers must remain valid until that track finishes and is replaced,
 * until @ref ham_player_clear_next discards it, until another @ref
 * ham_player_open, or until @ref ham_player_destroy.
 *
 * @pre
 * - @p p must have an open source and no next source queued or handing off.
 * - @p source must be initialized and its backing storage must stay valid as
 *   described.
 * - Call from the player's control thread.
 *
 * @param p The player to configure.
 * @param source Source description for the next track.
 * @param err Optional error string, or null.
 *
 * @return True when the source was queued, false on a null player, no open
 * source, invalid source, an existing queued or handing-off next source, or a
 * full worker command wake with @p err set.
 */
b32 ham_player_set_next(ham_player_t *p, const ham_source_t *source,
                        ham_error_t *err);

//
//
//

/**
 * @brief Cancel a queued next source before handoff starts.
 * @details Discards the pending or preloaded next source without affecting
 * the current track. It is idempotent when no next source is queued and clears
 * a stored next-open error. It fails while handoff is in progress because PCM
 * for the next track may already be queued behind the current audio; pause,
 * stop, seek, another open, or destroy resolves that state. Any
 * @ref ham_player_metadata snapshot for the discarded track is invalid
 * afterward.
 *
 * @pre
 * - @p p may be a player with an open source.
 * - Call from the player's control thread.
 *
 * @param p The player to update.
 * @param err Optional error string, or null.
 *
 * @return True when cleared or already empty, false on a null player, no open
 * source, or an in-progress handoff with @p err set.
 */
b32 ham_player_clear_next(ham_player_t *p, ham_error_t *err);

//
//
//

/**
 * @brief Request playback from the current position.
 * @details When the player owns its output, connects it to PipeWire before
 * queuing the request; a borrowed output is assumed to be managed by the
 * caller. A paused output stream is resumed before the state becomes
 * @ref HAM_PLAYER_PLAYING once the decode thread accepts the request, and
 * decoding continues on that thread. Playback from a paused or stopped
 * position resumes there; an ended or failed player must be seeked or opened
 * again before playing.
 *
 * @pre
 * - @p p must have an open source.
 * - Call from the player's control thread; poll @ref ham_player_state for the
 *   resulting state.
 *
 * @param p The player to start or resume.
 * @param err Optional error string, or null.
 *
 * @return True when the request was accepted, false on a null player, no open
 * source, ended or failed state, or owned-output startup failure with @p err
 * set.
 */
b32 ham_player_play(ham_player_t *p, ham_error_t *err);

//
//
//

/**
 * @brief Request pause and retain the current playback position.
 * @details Discards PCM queued in the output, stops clock advance, and
 * rewinds the decoder to the position consumed by the output so playback
 * resumes without skipping. The output stream is paused through
 * @ref ham_output_set_paused so silence fill while paused does not increment
 * the underrun counter. The state becomes @ref HAM_PLAYER_PAUSED once the
 * decode thread finishes the rewind.
 *
 * @pre
 * - @p p must have an open source and be playing or already paused.
 * - Call from the player's control thread; poll @ref ham_player_state for
 *   completion.
 *
 * @param p The player to pause.
 * @param err Optional error string, or null.
 *
 * @return True when paused or the request was accepted, false on a null
 * player, no open source, or a non-playing state with @p err set.
 */
b32 ham_player_pause(ham_player_t *p, ham_error_t *err);

//
//
//

/**
 * @brief Request stop, flush, and reset to the start of the stream.
 * @details Discards queued PCM, seeks the decoder to frame zero, resets the
 * reported position to zero, and pauses the output stream so silence fill does
 * not increment underruns. The state becomes
 * @ref HAM_PLAYER_STOPPED once processed; the stop request is idempotent when
 * already stopped.
 *
 * @pre
 * - @p p must have an open source.
 * - Call from the player's control thread; poll @ref ham_player_state for
 *   completion.
 *
 * @param p The player to stop.
 * @param err Optional error string, or null.
 *
 * @return True when the request was accepted, false on a null player or no
 * open source with @p err set.
 */
b32 ham_player_stop(ham_player_t *p, ham_error_t *err);

//
//
//

/**
 * @brief Request a seek to a native stream frame.
 * @details Rejects targets past a known duration synchronously, then queues
 * the seek for the decode thread. The worker discards queued PCM, seeks the
 * decoder, and updates the position base; when playing it resumes decoding
 * from the landed frame, and when ended or failed it moves to paused.
 *
 * @pre
 * - @p p must have an open, seekable source.
 * - @p frame is at the stream's native sample rate and must not exceed the
 *   known duration when duration is reported.
 * - Call from the player's control thread; poll @ref ham_player_state for the
 *   landed position.
 *
 * @param p The player to seek.
 * @param frame Target native frame index.
 * @param err Optional error string, or null.
 *
 * @return True when the request was accepted, false on a null player, no open
 * source, non-seekable source, or out-of-range target with @p err set.
 */
b32 ham_player_seek(ham_player_t *p, u64 frame, ham_error_t *err);

//
//
//

/**
 * @brief Set the linear output volume applied at output pull time.
 * @details The volume scales samples by a linear gain in [0, 1] after any
 * configured pregain and ReplayGain stages, at the output pull path so already
 * queued audio changes on the next pull; this call applies no other automatic
 * gain, normalization, or tone processing. The value is visible in @ref
 * ham_player_status_t. A borrowed output has one shared output volume.
 *
 * @pre
 * - @p p must be a player created by @ref ham_player_create.
 * - @p volume must be finite and within [0, 1].
 * - May be called from any thread; the value is stored atomically.
 *
 * @param p The player to update.
 * @param volume Linear gain in [0, 1].
 *
 * @return True on success, false on a null player or out-of-range volume.
 */
b32 ham_player_set_volume(ham_player_t *p, f32 volume);

//
//
//

/**
 * @brief Rename or retarget the player's owned output, switching live.
 * @details For an owned output that has not started, validates and applies the
 * candidate identity and target for the next start. Once the owned output has
 * started, connects a new inactive PipeWire stream while playback continues,
 * swaps it in only on success, and leaves the PCM ring, position, processing,
 * and tap state intact. A borrowed output is rejected because the caller owns
 * its lifecycle. Null @p app_name or @p stream_name restores the output
 * defaults; a null or empty @p target clears target routing. On failure the
 * existing stream and output identity remain unchanged.
 *
 * @pre
 * - @p p may be null when failure is expected.
 * - Call from the player's control thread; do not call concurrently with
 *   create, destroy, or another output configuration call.
 *
 * @param p The player to update.
 * @param app_name New PipeWire application name, or null for the default.
 * @param stream_name New PipeWire stream and node name, or null for the
 * default.
 * @param target New target sink node name or serial, or null/empty to clear.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on a null player, borrowed output, invalid
 * name or target, unstarted output failure, or backend switch failure with
 * @p err set and the previous stream preserved.
 */
b32 ham_player_switch_output(ham_player_t *p, const cstr *app_name,
                             const cstr *stream_name, const cstr *target,
                             ham_error_t *err);

//
//
//

/**
 * @brief Set a manual playback latency offset on the player's output.
 * @details Delegates to @ref ham_output_set_latency_offset for the owned or
 * borrowed output. Positive values add latency and negative values trim it;
 * the effective latency is reflected by @ref ham_player_status_t
 * @c output_latency_frames and clamped to zero. The offset persists across
 * tracks and does not delay or buffer audio or the PCM tap.
 *
 * @pre
 * - @p p may be null when failure is expected.
 * - May be called from any thread; the value is stored atomically.
 *
 * @param p The player to update.
 * @param frames Signed latency offset in output frames.
 *
 * @return True on success, false on a null player.
 */
b32 ham_player_set_latency_offset(ham_player_t *p, i32 frames);

//
//
//

/**
 * @brief Read a polled snapshot of player state and counters.
 * @details Takes a short internal lock to copy state and anchors, reads the
 * output counters atomically, and derives the live position from frames the
 * output has consumed since the last anchor. It never waits for decode I/O or
 * the audio callback.
 *
 * @pre
 * - @p p may be null when failure is expected.
 * - @p status must be valid and cannot be null.
 * - May be called from any thread while the player is open.
 *
 * @param p The player to query.
 * @param status Receives the snapshot, zeroed on failure.
 *
 * @return True on success, false on a null player or status pointer.
 */
b32 ham_player_state(const ham_player_t *p, ham_player_status_t *status);

//
//
//

/**
 * @brief Copy the metadata snapshot of the currently audible track.
 * @details Returns the snapshot of the currently audible track, without
 * touching the decode thread, output, or FFmpeg. The returned struct is a
 * shallow copy whose backing strings, arrays, and artwork bytes are owned by
 * the player and remain valid until the player opens another source, finishes
 * a handoff past that track, or is destroyed. Any of those releases the
 * previous snapshot's backing storage, whether or not a new open succeeds.
 * Returns false when no source is open, including after a failed open.
 *
 * @pre
 * - @p p may be null when failure is expected.
 * - @p out must be valid and cannot be null.
 * - Do not read a previously returned snapshot while another call to this
 *   function, @ref ham_player_open, @ref ham_player_set_next,
 *   @ref ham_player_clear_next, @ref ham_player_destroy, or a handoff may
 *   replace the current track.
 * - May be called from any thread while the player exists.
 *
 * @param p The player to query.
 * @param out Receives the snapshot, zeroed on failure.
 *
 * @return True when a source is open, false on a null player or no open
 * source with @p out zeroed.
 */
b32 ham_player_metadata(const ham_player_t *p, ham_metadata_t *out);

//
//
//

/**
 * @brief Drain PCM captured from the player's output pull path.
 * @details Copies up to @p max_frames interleaved output-format f32 frames,
 * oldest first, from the tap ring opened by @ref ham_player_config_t
 * @c tap_frames. The tap is fed by @ref ham_output_pull, so it reflects PCM
 * pulled for playback rather than decoded chunks queued ahead in the output
 * ring, and includes output fades and underrun silence. Sample rate and
 * channel count match the player's output format. Pause, stop, seek, open,
 * and output flushes clear unread tap frames. Returns 0 when empty.
 *
 * @pre
 * - @p p must be an open player with a tap enabled.
 * - @p dst must be valid and large enough for `max_frames * output_channels`
 *   floats.
 * - @p max_frames must be greater than zero.
 * - May be called from any thread; serialize with transport calls when
 *   clearing frames must be ordered precisely.
 *
 * @param p The player to query.
 * @param dst Writable interleaved output-format buffer.
 * @param max_frames Maximum frames to copy.
 * @param err Optional error string, or null.
 *
 * @return Frames copied, 0 when empty, or -1 on an invalid argument, no open
 * source, or disabled tap with @p err set.
 */
i32 ham_player_tap_read(ham_player_t *p, f32 *dst, u32 max_frames,
                        ham_error_t *err);

//
//
//

/**
 * @brief Stop playback and release the decode thread and owned resources.
 * @details Signals and joins the decode thread, closes the decoder, and, when
 * the player owns its output, stops and closes it. A borrowed output stays
 * open for the caller. The handle remains allocated in the caller's arena and
 * must not be used afterward. Passing null does nothing.
 *
 * @pre
 * - @p p may be null.
 * - Call from the player's control thread; state polling from another thread
 *   must finish before this returns.
 *
 * @param p The player to destroy, or null.
 */
void ham_player_destroy(ham_player_t *p);

#endif // !HAM_PLAYER_H
