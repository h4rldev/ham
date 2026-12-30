# include/ham/decode.h File Reference

FFmpeg-backed audio decoding to interleaved f32 PCM.

    #include <htils/arena.h>
    #include <htils/basictypes.h>
    #include <ham/error.h>
    #include <ham/types.h>

## Functions

- b32 ham_decoder_open (ham_decoder_t \*\*out, arena_t \*arena, const ham_source_t \*source, ham_error_t \*err)

  Open a source and prepare an audio decoder.

- b32 ham_decoder_info (const ham_decoder_t \*dec, ham_stream_info_t \*out)

  Copy the stream parameters recorded when the decoder opened.

- b32 ham_decoder_metadata (const ham_decoder_t \*dec, ham_metadata_t \*out)

  Copy the metadata snapshot captured when the decoder opened.

- i32 ham_decoder_read (ham_decoder_t \*dec, f32 \*pcm, u32 max_frames, ham_error_t \*err)

  Decode up to `max_frames` frames into interleaved f32 PCM.

- b32 ham_decoder_seek (ham_decoder_t \*dec, u64 frame, u64 \*actual_frame, ham_error_t \*err)

  Seek to a frame at the stream's native sample rate.

- void ham_decoder_close (ham_decoder_t \*dec)

  Release a decoder's FFmpeg state and internal buffers.

## Detailed Description

FFmpeg-backed audio decoding to interleaved f32 PCM.

## Function Documentation

### ham_decoder_close()

`void ham_decoder_close (ham_decoder_t * dec)`

Release a decoder's FFmpeg state and internal buffers.

Frees the demuxer, codec context, resampler, packet, frame, custom I/O context, and the internal converted frame buffer. The handle itself stays allocated in the caller's arena and must not be used afterward. Passing null does nothing.

**Precondition**

`dec` may be null.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| dec | The decoder to close, or null. |

### ham_decoder_info()

`b32 ham_decoder_info (const ham_decoder_t * dec, ham_stream_info_t * out)`

Copy the stream parameters recorded when the decoder opened.

Fills `out` from the selected audio stream without touching the codec or demuxer. The codec and channel layout names are null-terminated copies owned by `out`.

**Precondition**

- `dec` must be a valid open decoder.

- `out` must be valid and cannot be null.

- Any thread may call this; the decoder is not safe for concurrent use.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| dec | The open decoder.               |
| out | Receives the stream parameters. |

**Returns**

True on success, false on a null argument with `out` zeroed.

### ham_decoder_metadata()

`b32 ham_decoder_metadata (const ham_decoder_t * dec, ham_metadata_t * out)`

Copy the metadata snapshot captured when the decoder opened.

Returns the tags, normalized known fields, technical fields, and attached artwork recorded from the same demuxer open. The returned struct borrows strings, arrays, and artwork bytes owned by the decoder's arena; they stay valid until the decoder's owning arena is freed. Querying does not touch FFmpeg or block on I/O.

**Precondition**

- `dec` must be a valid open decoder.

- `out` must be valid and cannot be null.

- Any thread may call this while the decoder is not being modified.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| dec | The open decoder.                                 |
| out | Receives a shallow copy of the metadata snapshot. |

**Returns**

True on success, false on a null argument with `out` zeroed.

### ham_decoder_open()

`b32 ham_decoder_open (ham_decoder_t ** out, arena_t * arena, const ham_source_t * source, ham_error_t * err)`

Open a source and prepare an audio decoder.

Opens the source through libavformat, selects the best audio stream, validates its sample rate and channel count against ham's caps, initializes the codec and the libswresample converter to interleaved f32 at the stream's native rate and channel count, and preallocates the packet, frame, and one-frame conversion buffer. On failure `*out` is null and `err` receives a short ASCII message when non-null; partial FFmpeg state is released. The returned decoder owns only backend resources and lives in `arena`, which must outlive every call on it.

**Precondition**

- `out` must be valid and cannot be null.

- `arena` must be valid and cannot be null.

- `source` must be initialized and its memory bytes or path must stay valid until ham_decoder_close.

- Any thread may call this; the decoder is not safe for concurrent use.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| out    | Receives the decoder handle, or null on failure. |
| arena  | Arena that owns the decoder handle.              |
| source | Source description to open.                      |
| err    | Optional error string, or null.                  |

**Returns**

True on success, false on invalid, malformed, unsupported, or unreadable input with `err` set.

### ham_decoder_read()

`i32 ham_decoder_read (ham_decoder_t * dec, f32 * pcm, u32 max_frames, ham_error_t * err)`

Decode up to `max_frames` frames into interleaved f32 PCM.

Returns exactly `max_frames` frames normally, a shorter count only at EOF, or a negative value on error. Audio is at the stream's native sample rate and channel count, converted to interleaved f32. At most one decoded frame is held internally; no whole-stream buffering or resampling happens here. `pcm` must have room for `max_frames * channels` floats, where channels comes from ham_decoder_info.

**Precondition**

- `dec` must be a valid open decoder.

- `pcm` must be valid and cannot be null.

- `max_frames` must be greater than 0 and no greater than HAM_MAX_FRAMES_PER_READ.

- Any thread may call this; the decoder is not safe for concurrent use.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| dec        | The open decoder.                    |
| pcm        | Writable interleaved f32 buffer.     |
| max_frames | Maximum per-channel frames to write. |
| err        | Optional error string, or null.      |

**Returns**

Frames written, 0 at EOF, or -1 on error with `err` set.

### ham_decoder_seek()

`b32 ham_decoder_seek (ham_decoder_t * dec, u64 frame, u64 * actual_frame, ham_error_t * err)`

Seek to a frame at the stream's native sample rate.

Flushes the demuxer, codec, resampler, and any pending converted frame, then seeks backward to the keyframe at or before `frame` and decodes forward until the returned position is reached, discarding leading frames as needed. The next read starts at the reported frame. Seeking needs a seekable source; non-seekable streams fail with an error.

**Precondition**

- `dec` must be a valid open decoder.

- `actual_frame` may be null.

- Any thread may call this; the decoder is not safe for concurrent use.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| dec | The open decoder. |
| frame | Target frame at the native sample rate. |
| actual_frame | Optional receiver for the frame the next read starts at; may be later than `frame` when the container cannot land exactly. |
| err | Optional error string, or null. |

**Returns**

True on success, false on a non-seekable stream, out-of-range target, or decode/demux error with `err` set.

