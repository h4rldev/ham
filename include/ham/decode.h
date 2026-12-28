#ifndef HAM_DECODE_H
#define HAM_DECODE_H

/**
 * @file decode.h
 * @brief FFmpeg-backed audio decoding to interleaved f32 PCM.
 */

/***********************************/

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Open a source and prepare an audio decoder.
 *
 * @details Opens the source through libavformat, selects the best audio
 * stream, validates its sample rate and channel count against ham's caps,
 * initializes the codec and the libswresample converter to interleaved f32 at
 * the stream's native rate and channel count, and preallocates the packet,
 * frame, and one-frame conversion buffer. On failure @p *out is null and
 * @p err receives a short ASCII message when non-null; partial FFmpeg state
 * is released. The returned decoder owns only backend resources and lives in
 * @p arena, which must outlive every call on it.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p arena must be valid and cannot be null.
 * - @p source must be initialized and its memory bytes or path must stay
 *   valid until @ref ham_decoder_close.
 * - Any thread may call this; the decoder is not safe for concurrent use.
 *
 * @param out Receives the decoder handle, or null on failure.
 * @param arena Arena that owns the decoder handle.
 * @param source Source description to open.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid, malformed, unsupported, or
 * unreadable input with @p err set.
 */
b32 ham_decoder_open(ham_decoder_t **out, arena_t *arena,
                     const ham_source_t *source, ham_error_t *err);

//
//
//

/**
 * @brief Copy the stream parameters recorded when the decoder opened.
 *
 * @details Fills @p out from the selected audio stream without touching the
 * codec or demuxer. The codec and channel layout names are null-terminated
 * copies owned by @p out.
 *
 * @pre
 * - @p dec must be a valid open decoder.
 * - @p out must be valid and cannot be null.
 * - Any thread may call this; the decoder is not safe for concurrent use.
 *
 * @param dec The open decoder.
 * @param out Receives the stream parameters.
 *
 * @return True on success, false on a null argument with @p out zeroed.
 */
b32 ham_decoder_info(const ham_decoder_t *dec, ham_stream_info_t *out);

//
//
//

/**
 * @brief Copy the metadata snapshot captured when the decoder opened.
 *
 * @details Returns the tags, normalized known fields, technical fields, and
 * attached artwork recorded from the same demuxer open. The returned struct
 * borrows strings, arrays, and artwork bytes owned by the decoder's arena;
 * they stay valid until the decoder's owning arena is freed. Querying does
 * not touch FFmpeg or block on I/O.
 *
 * @pre
 * - @p dec must be a valid open decoder.
 * - @p out must be valid and cannot be null.
 * - Any thread may call this while the decoder is not being modified.
 *
 * @param dec The open decoder.
 * @param out Receives a shallow copy of the metadata snapshot.
 *
 * @return True on success, false on a null argument with @p out zeroed.
 */
b32 ham_decoder_metadata(const ham_decoder_t *dec, ham_metadata_t *out);

//
//
//

/**
 * @brief Decode up to @p max_frames frames into interleaved f32 PCM.
 *
 * @details Returns exactly @p max_frames frames normally, a shorter count
 * only at EOF, or a negative value on error. Audio is at the stream's native
 * sample rate and channel count, converted to interleaved f32. At most one
 * decoded frame is held internally; no whole-stream buffering or resampling
 * happens here. @p pcm must have room for `max_frames * channels` floats,
 * where channels comes from @ref ham_decoder_info.
 *
 * @pre
 * - @p dec must be a valid open decoder.
 * - @p pcm must be valid and cannot be null.
 * - @p max_frames must be greater than 0 and no greater than
 *   @ref HAM_MAX_FRAMES_PER_READ.
 * - Any thread may call this; the decoder is not safe for concurrent use.
 *
 * @param dec The open decoder.
 * @param pcm Writable interleaved f32 buffer.
 * @param max_frames Maximum per-channel frames to write.
 * @param err Optional error string, or null.
 *
 * @return Frames written, 0 at EOF, or -1 on error with @p err set.
 */
i32 ham_decoder_read(ham_decoder_t *dec, f32 *pcm, u32 max_frames,
                     ham_error_t *err);

//
//
//

/**
 * @brief Seek to a frame at the stream's native sample rate.
 *
 * @details Flushes the demuxer, codec, resampler, and any pending converted
 * frame, then seeks backward to the keyframe at or before @p frame and decodes
 * forward until the returned position is reached, discarding leading frames
 * as needed. The next read starts at the reported frame. Seeking needs a
 * seekable source; non-seekable streams fail with an error.
 *
 * @pre
 * - @p dec must be a valid open decoder.
 * - @p actual_frame may be null.
 * - Any thread may call this; the decoder is not safe for concurrent use.
 *
 * @param dec The open decoder.
 * @param frame Target frame at the native sample rate.
 * @param actual_frame Optional receiver for the frame the next read starts
 * at; may be later than @p frame when the container cannot land exactly.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on a non-seekable stream, out-of-range
 * target, or decode/demux error with @p err set.
 */
b32 ham_decoder_seek(ham_decoder_t *dec, u64 frame, u64 *actual_frame,
                     ham_error_t *err);

//
//
//

/**
 * @brief Release a decoder's FFmpeg state and internal buffers.
 *
 * @details Frees the demuxer, codec context, resampler, packet, frame, custom
 * I/O context, and the internal converted frame buffer. The handle itself
 * stays allocated in the caller's arena and must not be used afterward.
 * Passing null does nothing.
 *
 * @pre @p dec may be null.
 *
 * @param dec The decoder to close, or null.
 */
void ham_decoder_close(ham_decoder_t *dec);

#endif // !HAM_DECODE_H
