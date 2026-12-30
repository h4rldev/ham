# ham_metadata Struct Reference

Immutable metadata and artwork snapshot for one source.

`#include <types.h>`

## Data Fields

- stringmap_t \* tags

- ham_metadata_known_t known

- ham_metadata_technical_t technical

- ham_metadata_artwork_t \* artwork

- u32 artwork_count

- b32 truncated

## Detailed Description

Immutable metadata and artwork snapshot for one source.

`tags` maps normalized lowercase header names to multi-value lists; common aliases such as albumartist and tracknumber are canonicalized in memory without modifying the source. `known` is normalized from the map. The snapshot owns its strings, arrays, and artwork bytes in an arena; missing tags and artwork are normal empty fields. `truncated` is true when a cap or malformed entry caused metadata to be omitted.

## Field Documentation

### artwork

`ham_metadata_artwork_t* ham_metadata::artwork`

Artwork array, or null when empty.

### artwork_count

`u32 ham_metadata::artwork_count`

Number of artwork entries.

### known

`ham_metadata_known_t ham_metadata::known`

Normalized known tags.

### tags

`stringmap_t* ham_metadata::tags`

Normalized header map to ham_tag_values_t.

### technical

`ham_metadata_technical_t ham_metadata::technical`

Technical stream fields.

### truncated

`b32 ham_metadata::truncated`

True when metadata was capped or omitted.

The documentation for this struct was generated from the following file:

include/ham/types.h
