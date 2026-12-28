#ifndef HAM_METADATA_H
#define HAM_METADATA_H

/**
 * @file metadata.h
 * @brief Standalone metadata and artwork probes with provider merging.
 */

/***********************************/

#include <htils/arena.h>
#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/ffmpeg_types.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Capture tags, known fields, technical fields, and artwork.
 *
 * @details Internal helper shared by the standalone probe and the decoder. It
 * copies bounded data into @p arena and records omissions through
 * @c out->truncated instead of failing an otherwise valid audio source.
 *
 * @param ctx Demuxer context with stream information already read.
 * @param audio_stream Selected audio stream index.
 * @param sample_rate Validated native sample rate in Hz.
 * @param channels Validated native channel count.
 * @param arena Arena that owns the snapshot.
 * @param out Receives the snapshot, zeroed first.
 *
 * @pre @p ctx, @p arena, and @p out must be valid; @p audio_stream must name
 * an audio stream in @p ctx.
 */
void ham_metadata_capture(av_format_context_t *ctx, u32 audio_stream,
                          u32 sample_rate, u32 channels, arena_t *arena,
                          ham_metadata_t *out);

//
//
//

/**
 * @brief Probe one source's metadata and attached artwork without playback.
 *
 * @details Opens @p source through libavformat, selects its best audio
 * stream, validates its sample rate and channel count, and copies a bounded
 * immutable snapshot into @p arena. It never opens a PCM decoder, prepares
 * output, or starts a player. Tags are normalized in memory: header names
 * are lowercased ASCII, common aliases such as albumartist to album_artist
 * and tracknumber to track are canonicalized, and multi-value fields split
 * FFmpeg's semicolon-joined values. The source file is never modified. The
 * @c tags map holds every retained normalized header key with its
 * @ref ham_tag_values_t value list, while @c known is derived from the map.
 * Attached pictures become encoded byte entries with a MIME hint, type,
 * description, and zero-based index in stream order. Missing metadata is a
 * normal empty snapshot; malformed or oversized entries are omitted and set
 * @c truncated. The snapshot's strings, arrays, and artwork bytes are owned
 * by @p arena, so per-song arenas can release one probe as a unit.
 *
 * @pre
 * - @p arena and @p out must be valid and cannot be null.
 * - @p source must be initialized and its borrowed backing storage must stay
 *   valid for the duration of the call.
 * - Any thread may call this; it blocks while opening and probing the source.
 *
 * @param arena Arena that owns the returned snapshot.
 * @param source Source to probe.
 * @param out Receives the snapshot, zeroed on failure.
 * @param err Optional error string, or null.
 *
 * @return True when the source opened and audio technical fields were read,
 * false on invalid arguments, malformed containers, missing audio streams,
 * or unreadable or unreachable sources with @p err set.
 */
b32 ham_metadata_probe(arena_t *arena, const ham_source_t *source,
                       ham_metadata_t *out, ham_error_t *err);

//
//
//

/**
 * @brief Probe a batch of sources into caller-owned results in input order.
 *
 * @details Processes each source independently, so a malformed or unreachable
 * item records a per-item error without failing the rest of the batch. The
 * call is synchronous and safe to run on the caller's worker thread. Every
 * successful item's snapshot is allocated in @p arena, and per-item FFmpeg
 * resources are released before the next item. The bounded snapshot caps
 * apply per item, and reusable scratch stays bounded for the whole batch.
 * Callers can size @p sources, @p results, and @p arena to fit one batch and
 * release the batch arena as a unit.
 *
 * @pre
 * - @p arena must be valid and cannot be null.
 * - When @p count is nonzero, @p sources and @p results must be valid arrays
 *   of at least @p count elements.
 * - Each source must be initialized and its borrowed backing storage must
 *   stay valid for the duration of the call.
 * - Any thread may call this; it blocks until the batch finishes.
 *
 * @param arena Arena that owns all successful result snapshots.
 * @param sources Source array in input order.
 * @param count Number of items, zero allowed.
 * @param results Result array receiving one entry per source in input order.
 * @param err Optional batch-level error string, or null.
 *
 * @return True when the batch completed, including when some items failed;
 * false on invalid batch arguments with @p err set.
 */
b32 ham_metadata_probe_batch(arena_t *arena, const ham_source_t *sources,
                             u32 count, ham_metadata_result_t *results,
                             ham_error_t *err);

//
//
//

/**
 * @brief Look up normalized tag values by header name.
 *
 * @details Canonicalizes @p key with the same lowercase and alias rules used
 * by probing before looking it up in @p metadata's tag map. The returned
 * values array is owned by the snapshot and stays valid as long as the
 * snapshot's arena does. Treat both the map and the returned list as
 * immutable.
 *
 * @pre
 * - @p metadata may be null only when failure is expected.
 * - @p key may be null only when failure is expected.
 * - Any thread may read an immutable snapshot concurrently.
 *
 * @param metadata Snapshot to search.
 * @param key Tag header name, normalized on lookup.
 *
 * @return The header's value list, or null when absent or invalid.
 */
const ham_tag_values_t *ham_metadata_tag(const ham_metadata_t *metadata,
                                         const cstr *key);

//
//
//

/**
 * @brief Merge provider metadata and artwork over a probed snapshot.
 *
 * @details Produces a new snapshot in @p arena without modifying either
 * input. Tag headers merge by normalized header name: each nonempty header
 * in @p provider replaces all values for that same header in @p base, while
 * headers absent from @p provider remain even when they carry the same text
 * value as another header. Nonempty typed known fields in @p provider are
 * folded into their canonical tag headers before the base map is copied, so
 * the merged map and known struct stay coherent and a merged snapshot can be
 * merged again without losing provider fields. Technical fields are copied
 * from @p base with nonempty @p provider fields overriding them. Artwork from
 * @p base is copied first and @p provider artwork is
 * appended, with result indices reassigned in order. Every copied string,
 * array, and artwork byte range is deep-copied into @p arena, so input
 * pointers may be borrowed or temporary and remain untouched. Provider tags
 * should use normalized header names; known typed fields are the easiest way
 * to attach provider values. Merging is not a deletion mechanism: empty
 * provider fields leave base values in place. The snapshot cap and truncation
 * flag apply to the merged result as well.
 *
 * @pre
 * - @p arena and @p out must be valid and cannot be null.
 * - @p base and @p provider must be valid and cannot be null; either may
 *   have a null @c tags map, which is treated as empty.
 * - @p out must not alias @p base or @p provider.
 * - Any thread may call this; it allocates only in @p arena.
 *
 * @param arena Arena that owns the merged snapshot.
 * @param base Probed or previously merged snapshot providing defaults.
 * @param provider Provider-supplied metadata, tags, or artwork to overlay.
 * @param out Receives the merged snapshot, zeroed on failure.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments with @p err set.
 */
b32 ham_metadata_merge(arena_t *arena, const ham_metadata_t *base,
                       const ham_metadata_t *provider, ham_metadata_t *out,
                       ham_error_t *err);

#endif // !HAM_METADATA_H
