# include/ham/source.h File Reference

Source constructors for memory, file paths, and HTTP(S) URLs.

    #include <htils/basictypes.h>
    #include <ham/error.h>
    #include <ham/types.h>

## Functions

- b32 ham_source_init_memory (ham_source_t \*out, const u8 \*bytes, u64 size, ham_error_t \*err)

  Initialize a source over caller-owned memory.

- b32 ham_source_init_path (ham_source_t \*out, const cstr \*path, ham_error_t \*err)

  Initialize a source over a file system path.

- b32 ham_source_init_url (ham_source_t \*out, const cstr \*url, const cstr \*headers, u32 timeout_ms, ham_error_t \*err)

  Initialize a source over an HTTP or HTTPS URL.

## Detailed Description

Source constructors for memory, file paths, and HTTP(S) URLs.

## Function Documentation

### ham_source_init_memory()

`b32 ham_source_init_memory (ham_source_t * out, const u8 * bytes, u64 size, ham_error_t * err)`

Initialize a source over caller-owned memory.

Clears `err` on entry. The bytes are borrowed, not copied, and must stay valid until the decoder opened on this source is closed. The source owns no resources, so discarding the value after the decoder closes is enough.

**Precondition**

- `out` must be valid and cannot be null.

- `bytes` may be null only when this call is expected to fail.

- Any thread may call this; the value is not shared until stored.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| out   | Receives the initialized source, or a zeroed value on failure. |
| bytes | Borrowed encoded bytes, nonzero length.                        |
| size  | The size of `bytes` in bytes, nonzero.                         |
| err   | Optional error string, or null.                                |

**Returns**

True on success, false on invalid arguments with `err` set.

### ham_source_init_path()

`b32 ham_source_init_path (ham_source_t * out, const cstr * path, ham_error_t * err)`

Initialize a source over a file system path.

Clears `err` on entry. The path is borrowed, not copied, and must stay valid until the decoder opened on this source is closed. The file is not opened until ham_decoder_open runs.

**Precondition**

- `out` must be valid and cannot be null.

- `path` may be null only when this call is expected to fail.

- Any thread may call this; the value is not shared until stored.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| out  | Receives the initialized source, or a zeroed value on failure. |
| path | Borrowed null-terminated path, nonempty.                       |
| err  | Optional error string, or null.                                |

**Returns**

True on success, false on invalid arguments with `err` set.

### ham_source_init_url()

`b32 ham_source_init_url (ham_source_t * out, const cstr * url, const cstr * headers, u32 timeout_ms, ham_error_t * err)`

Initialize a source over an HTTP or HTTPS URL.

Clears `err` on entry. The URL and optional headers are borrowed, not copied, and must stay valid until the decoder opened on this source is closed. The URL must start with `http://` or `https://` and contain no whitespace or control bytes; its string length includes the terminator and cannot reach HAM_SOURCE_URL_MAX. When non-null, `headers` is a CRLF-delimited block of `Name: value\r\n` lines, each with a valid HTTP token name and a final CRLF, within HAM_SOURCE_HEADERS_MAX bytes including the terminator. No connection is made until ham_decoder_open runs; the URL opens through libavformat's HTTP protocol with the timeout applied to network I/O and bounded probing.

**Precondition**

- `out` must be valid and cannot be null.

- `url` may be null or malformed only when this call is expected to fail.

- `headers` may be null for no custom headers, otherwise valid borrowed header text.

- `timeout_ms` must be nonzero and is applied in milliseconds to source I/O operations.

- Any thread may call this; the value is not shared until stored.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| out        | Receives the initialized source, or a zeroed value on failure. |
| url        | Borrowed HTTP or HTTPS URL.                                    |
| headers    | Optional borrowed CRLF-delimited header lines, or null.        |
| timeout_ms | I/O timeout in milliseconds, nonzero.                          |
| err        | Optional error string, or null.                                |

**Returns**

True on success, false on invalid arguments with `err` set.

