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
 *
 * @details Initializes the player's mutexes and condition variable, validates
 * @p cfg->format, and either opens a PipeWire output owned by the player or
 * validates and borrows @p cfg->output. No decode thread runs until
 * @ref ham_player_open. The player starts at volume 1.0 and state
 * @ref HAM_PLAYER_STOPPED.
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
 * @param cfg Player format and optional borrowed output.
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
 *
 * @details Replaces any previously open source: the prior decode thread is
 * joined and its decoder closed before the new source is probed. On success
 * the decode thread waits for transport commands, state is
 * @ref HAM_PLAYER_STOPPED, position is zero, and the stream parameters are
 * reported through @ref ham_player_state. A provided source's borrowed memory
 * or path must remain valid until the player opens another source or is
 * destroyed. Opening clears the per-open arena, so any snapshot previously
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
 * @brief Request playback from the current position.
 *
 * @details When the player owns its output, connects it to PipeWire before
 * queuing the request; a borrowed output is assumed to be managed by the
 * caller. The state becomes @ref HAM_PLAYER_PLAYING once the decode thread
 * accepts the request, and decoding continues on that thread. Playback from a
 * paused or stopped position resumes there; an ended or failed player must be
 * seeked or opened again before playing.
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
 *
 * @details Discards PCM queued in the output, stops clock advance, and
 * rewinds the decoder to the position consumed by the output so playback
 * resumes without skipping. The state becomes @ref HAM_PLAYER_PAUSED once
 * the decode thread finishes the rewind.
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
 *
 * @details Discards queued PCM, seeks the decoder to frame zero, and resets
 * the reported position to zero on the decode thread. The state becomes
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
 *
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
 * @brief Set the linear output volume applied before queuing PCM.
 *
 * @details The volume scales decoded samples by a linear gain in [0, 1] as
 * they are handed to the output; no automatic gain, normalization, or tone
 * processing is applied. The value takes effect on the next decoded chunk
 * and is visible in @ref ham_player_status_t.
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
 * @brief Read a polled snapshot of player state and counters.
 *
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
 * @brief Copy the metadata snapshot of the currently open source.
 *
 * @details Returns the snapshot captured when @ref ham_player_open last
 * succeeded, without touching the decode thread, output, or FFmpeg. The
 * returned struct is a shallow copy whose backing strings, arrays, and
 * artwork bytes are owned by the player and remain valid until the next
 * @ref ham_player_open call or @ref ham_player_destroy, whichever comes first.
 * That open releases the previous snapshot's backing storage, whether or not
 * it succeeds. Returns false when no source is open, including after a failed
 * open.
 *
 * @pre
 * - @p p may be null when failure is expected.
 * - @p out must be valid and cannot be null.
 * - Do not read a previously returned snapshot while another call to this
 *   function, @ref ham_player_open, or @ref ham_player_destroy is running.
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
 * @brief Stop playback and release the decode thread and owned resources.
 *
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
