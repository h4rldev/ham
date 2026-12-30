# ham_metadata_artwork Struct Reference

One attached or provider-supplied artwork payload.

`#include <types.h>`

## Data Fields

- const cstr \* mime

- const cstr \* description

- ham_artwork_type_t type

- u32 index

- const u8 \* bytes

- u64 size

## Detailed Description

One attached or provider-supplied artwork payload.

Bytes are the original encoded image; ham does not decode or resize them. Entries are arena-owned and immutable, and index is their zero-based order in the metadata snapshot.

## Field Documentation

### bytes

`const u8* ham_metadata_artwork::bytes`

Encoded image bytes, or null when empty.

### description

`const cstr* ham_metadata_artwork::description`

Picture description, or null when absent.

### index

`u32 ham_metadata_artwork::index`

Zero-based order in the snapshot.

### mime

`const cstr* ham_metadata_artwork::mime`

MIME hint, or null when unknown.

### size

`u64 ham_metadata_artwork::size`

Size of bytes in bytes.

### type

`ham_artwork_type_t ham_metadata_artwork::type`

Picture type, or HAM_ARTWORK_OTHER.

The documentation for this struct was generated from the following file:

include/ham/types.h
