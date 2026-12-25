# ham_source Struct Reference

One input source description.

`#include <types.h>`

## Data Fields

- ham_source_kind_t kind

- union {

  -    struct {

    -       const u8 \* bytes

    -       u64 size

  -    } memory

  -    struct {

    -       const cstr \* path

  -    } path

  -    struct {

    -       const cstr \* url

    -       const cstr \* headers

    -       u32 timeout_ms

  -    } url

- } data

## Detailed Description

One input source description.

Initialize with ham_source_init_memory, ham_source_init_path, or ham_source_init_url. The referenced bytes, path, URL, or headers are borrowed and must stay valid until the decoder opened on this source is closed.

## Field Documentation

### bytes

`const u8* ham_source::bytes`

Borrowed encoded bytes.

### \[union\]

`union { ... } ham_source::data`

Backing store selected by `kind`.

### headers

`const cstr* ham_source::headers`

Borrowed CRLF headers, or null.

### kind

`ham_source_kind_t ham_source::kind`

Active union member.

### \[struct\]

`struct { ... } ham_source::memory`

Memory backing store.

### \[struct\]`[1/2]`

`struct { ... } ham_source::path`

Path backing store.

### path`[2/2]`

`const cstr* ham_source::path`

Borrowed null-terminated file path.

### size

`u64 ham_source::size`

Size of `bytes` in bytes, nonzero.

### timeout_ms

`u32 ham_source::timeout_ms`

I/O timeout in milliseconds, nonzero.

### \[struct\]`[1/2]`

`struct { ... } ham_source::url`

HTTP or HTTPS backing store.

### url`[2/2]`

`const cstr* ham_source::url`

Borrowed null-terminated HTTP(S) URL.

The documentation for this struct was generated from the following file:

include/ham/types.h
