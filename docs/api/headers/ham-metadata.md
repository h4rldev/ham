# include/ham/metadata.h File Reference

Standalone metadata and artwork probes with provider merging.

    #include <htils/arena.h>
    #include <htils/basictypes.h>
    #include <ham/error.h>
    #include <ham/ffmpeg_types.h>
    #include <ham/types.h>

## Functions

- void ham_metadata_capture (av_format_context_t \*ctx, u32 audio_stream, u32 sample_rate, u32 channels, arena_t \*arena, ham_metadata_t \*out)

  Capture tags, known fields, technical fields, and artwork.

- b32 ham_metadata_probe (arena_t \*arena, const ham_source_t \*source, ham_metadata_t \*out, ham_error_t \*err)

  Probe one source's metadata and attached artwork without playback.

- b32 ham_metadata_probe_batch (arena_t \*arena, const ham_source_t \*sources, u32 count, ham_metadata_result_t \*results, ham_error_t \*err)

  Probe a batch of sources into caller-owned results in input order.

- const ham_tag_values_t \* ham_metadata_tag (const ham_metadata_t \*metadata, const cstr \*key)

  Look up normalized tag values by header name.

- b32 ham_metadata_merge (arena_t \*arena, const ham_metadata_t \*base, const ham_metadata_t \*provider, ham_metadata_t \*out, ham_error_t \*err)

  Merge provider metadata and artwork over a probed snapshot.

## Detailed Description

Standalone metadata and artwork probes with provider merging.

## Function Documentation

### ham_metadata_capture()

`void ham_metadata_capture (av_format_context_t * ctx, u32 audio_stream, u32 sample_rate, u32 channels, arena_t * arena, ham_metadata_t * out)`

Capture tags, known fields, technical fields, and artwork.

Internal helper shared by the standalone probe and the decoder. It copies bounded data into `arena` and records omissions through `out->truncated` instead of failing an otherwise valid audio source.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| ctx          | Demuxer context with stream information already read. |
| audio_stream | Selected audio stream index.                          |
| sample_rate  | Validated native sample rate in Hz.                   |
| channels     | Validated native channel count.                       |
| arena        | Arena that owns the snapshot.                         |
| out          | Receives the snapshot, zeroed first.                  |

**Precondition**

`ctx`, `arena`, and `out` must be valid; `audio_stream` must name an audio stream in `ctx`.

### ham_metadata_merge()

`b32 ham_metadata_merge (arena_t * arena, const ham_metadata_t * base, const ham_metadata_t * provider, ham_metadata_t * out, ham_error_t * err)`

Merge provider metadata and artwork over a probed snapshot.

Produces a new snapshot in `arena` without modifying either input. Tag headers merge by normalized header name: each nonempty header in `provider` replaces all values for that same header in `base`, while headers absent from `provider` remain even when they carry the same text value as another header. Nonempty typed known fields in `provider` are folded into their canonical tag headers before the base map is copied, so the merged map and known struct stay coherent and a merged snapshot can be merged again without losing provider fields. Technical fields are copied from `base` with nonempty `provider` fields overriding them. Artwork from `base` is copied first and `provider` artwork is appended, with result indices reassigned in order. Every copied string, array, and artwork byte range is deep-copied into `arena`, so input pointers may be borrowed or temporary and remain untouched. Provider tags should use normalized header names; known typed fields are the easiest way to attach provider values. Merging is not a deletion mechanism: empty provider fields leave base values in place. The snapshot cap and truncation flag apply to the merged result as well.

**Precondition**

- `arena` and `out` must be valid and cannot be null.

- `base` and `provider` must be valid and cannot be null; either may have a null `tags` map, which is treated as empty.

- `out` must not alias `base` or `provider`.

- Any thread may call this; it allocates only in `arena`.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| arena    | Arena that owns the merged snapshot.                     |
| base     | Probed or previously merged snapshot providing defaults. |
| provider | Provider-supplied metadata, tags, or artwork to overlay. |
| out      | Receives the merged snapshot, zeroed on failure.         |
| err      | Optional error string, or null.                          |

**Returns**

True on success, false on invalid arguments with `err` set.

### ham_metadata_probe()

`b32 ham_metadata_probe (arena_t * arena, const ham_source_t * source, ham_metadata_t * out, ham_error_t * err)`

Probe one source's metadata and attached artwork without playback.

Opens `source` through libavformat, selects its best audio stream, validates its sample rate and channel count, and copies a bounded immutable snapshot into `arena`. It never opens a PCM decoder, prepares output, or starts a player. Tags are normalized in memory: header names are lowercased ASCII, common aliases such as albumartist to album_artist and tracknumber to track are canonicalized, and multi-value fields split FFmpeg's semicolon-joined values. The source file is never modified. The `tags` map holds every retained normalized header key with its ham_tag_values_t value list, while `known` is derived from the map. Attached pictures become encoded byte entries with a MIME hint, type, description, and zero-based index in stream order. Missing metadata is a normal empty snapshot; malformed or oversized entries are omitted and set `truncated`. The snapshot's strings, arrays, and artwork bytes are owned by `arena`, so per-song arenas can release one probe as a unit.

**Precondition**

- `arena` and `out` must be valid and cannot be null.

- `source` must be initialized and its borrowed backing storage must stay valid for the duration of the call.

- Any thread may call this; it blocks while opening and probing the source.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| arena  | Arena that owns the returned snapshot.    |
| source | Source to probe.                          |
| out    | Receives the snapshot, zeroed on failure. |
| err    | Optional error string, or null.           |

**Returns**

True when the source opened and audio technical fields were read, false on invalid arguments, malformed containers, missing audio streams, or unreadable or unreachable sources with `err` set.

### ham_metadata_probe_batch()

`b32 ham_metadata_probe_batch (arena_t * arena, const ham_source_t * sources, u32 count, ham_metadata_result_t * results, ham_error_t * err)`

Probe a batch of sources into caller-owned results in input order.

Processes each source independently, so a malformed or unreachable item records a per-item error without failing the rest of the batch. The call is synchronous and safe to run on the caller's worker thread. Every successful item's snapshot is allocated in `arena`, and per-item FFmpeg resources are released before the next item. The bounded snapshot caps apply per item, and reusable scratch stays bounded for the whole batch. Callers can size `sources`, `results`, and `arena` to fit one batch and release the batch arena as a unit.

**Precondition**

- `arena` must be valid and cannot be null.

- When `count` is nonzero, `sources` and `results` must be valid arrays of at least `count` elements.

- Each source must be initialized and its borrowed backing storage must stay valid for the duration of the call.

- Any thread may call this; it blocks until the batch finishes.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| arena   | Arena that owns all successful result snapshots.            |
| sources | Source array in input order.                                |
| count   | Number of items, zero allowed.                              |
| results | Result array receiving one entry per source in input order. |
| err     | Optional batch-level error string, or null.                 |

**Returns**

True when the batch completed, including when some items failed; false on invalid batch arguments with `err` set.

### ham_metadata_tag()

`const ham_tag_values_t * ham_metadata_tag (const ham_metadata_t * metadata, const cstr * key)`

Look up normalized tag values by header name.

Canonicalizes `key` with the same lowercase and alias rules used by probing before looking it up in `metadata's` tag map. The returned values array is owned by the snapshot and stays valid as long as the snapshot's arena does. Treat both the map and the returned list as immutable.

**Precondition**

- `metadata` may be null only when failure is expected.

- `key` may be null only when failure is expected.

- Any thread may read an immutable snapshot concurrently.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| metadata | Snapshot to search.                    |
| key      | Tag header name, normalized on lookup. |

**Returns**

The header's value list, or null when absent or invalid.

