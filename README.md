# ham

An audio decoder and playback library for C. ham decodes audio sources with
FFmpeg and sounds them through PipeWire, without bringing along a window,
renderer, UI, or playlist policy.

## Table of contents

- [Status](#status)
- [Features](#features)
- [Scope](#scope)
- [Quickstart](#quickstart)
- [API](#api)
  - [Sources](#sources)
  - [Decoder](#decoder)
  - [Output](#output)
  - [Player](#player)
  - [Errors and limits](#errors-and-limits)
- [Memory and threading](#memory-and-threading)
- [Build and tests](#build-and-tests)
- [Documentation](#documentation)
- [Example player](#example-player)
- [Dependencies](#dependencies)
- [License](#license)

## Status

Decoding, source handling, PipeWire output, and the threaded player are
implemented. The public API may still change.

Nix packages are available as `ham` (release) and `ham-debug` (debug build,
checked with the test suite).

Tests run without a real audio device; live PipeWire playback is checked on a
real machine.

## Features

- **FFmpeg decoding**: demux and decode through `libavformat`, `libavcodec`,
  and `libavutil` to interleaved `f32` PCM at the stream's native rate and
  channel count. Format coverage follows the linked FFmpeg build; with
  `ffmpeg-headless` that includes common audio codecs and containers plus
  HLS and DASH streams.
- **Sources**: caller-owned memory, file system paths, and HTTP/HTTPS URLs.
  URLs accept an optional CRLF header block and an I/O timeout, with bounded
  probing and FFmpeg's HLS/DASH demuxers.
- **Seeking**: keyframe seek with forward discard to the requested frame,
  reporting the actual landed frame. HLS and DASH VOD manifests report
  seekable; live manifests report non-seekable and reject seeks.
- **PipeWire output**: connects to the default sink, negotiates F32LE at the
  requested rate and channels, resamples caller PCM with `libswresample`, and
  fills underruns with silence from a preallocated lock-free ring.
- **Player**: threaded decode and feed loop with play, pause, stop, seek,
  linear volume in `[0, 1]`, EOF handling, and polled state. It can own a
  PipeWire output or borrow an already open output.
- **Fidelity**: playback applies no pregain, normalization, equalization, or
  other tone processing. Sources play as produced unless the caller changes
  PCM or volume.
- **Arena allocation**: ham-owned handles, rings, and decode/convert buffers
  live in the caller's arena. The audio callback never allocates, locks, or
  calls user code.

## Scope

- **Decode:** FFmpeg owns codecs and demuxing. ham owns input validation,
  decoder lifecycle, PCM contracts, seek semantics, and error reporting.
- **Output:** PipeWire owns device playback. PipeWire is the only audio
  backend linked; PulseAudio, JACK, and ALSA clients are served through
  PipeWire's own compatibility layers, never through direct linkage in ham.
- **Caller-owned loop:** ham never blocks the caller's frame loop and never
  includes UI, renderer, or windowing code. Playback runs on its own thread
  and state is polled.
- **Streaming boundary:** ham carries only what FFmpeg's demuxers need for
  progressive HTTP, HLS, and DASH. Authentication, retries, cookies, proxies,
  and Jellyfin session policy are not part of ham.
- **Not included:** video, timing graphs, playlist policy, Jellyfin client
  logic, UI, and audio post-processing.

## Quickstart

Decode a file to interleaved `f32` PCM:

```c
#include <stdio.h>

#include <ham.h>
#include <htils/arena.h>

int main(void) {
  arena_t *arena = arena_new(MiB(16), MiB(1));
  ham_error_t err = {0};
  ham_source_t source = {0};

  if (!ham_source_init_path(&source, "track.flac", &err)) {
    fprintf(stderr, "%s\n", err.message);
    arena_free(arena);
    return 1;
  }

  ham_decoder_t *decoder = null;
  if (!ham_decoder_open(&decoder, arena, &source, &err)) {
    fprintf(stderr, "%s\n", err.message);
    arena_free(arena);
    return 1;
  }

  ham_stream_info_t info = {0};
  ham_decoder_info(decoder, &info);
  printf("%s, %u Hz, %u channels, layout %s, seekable %d\n", info.codec,
         info.sample_rate, info.channels, info.channel_layout, info.seekable);

  const u32 frames = 1024;
  f32 *pcm = arena_alloc(arena, f32, (size_t)frames * info.channels);
  for (;;) {
    i32 got = ham_decoder_read(decoder, pcm, frames, &err);
    if (got < 0) {
      fprintf(stderr, "%s\n", err.message);
      break;
    }
    
    if (got == 0)
      break;
    // consume got frames of interleaved f32 PCM
  }

  ham_decoder_close(decoder);
  arena_free(arena);
  return 0;
}
```

For playback, create a player and poll it from your frame loop:

```c
ham_player_config_t cfg = {
    .format = {.sample_rate = 48000, .channels = 2},
};

ham_player_t *player = null;
ham_player_create(&player, arena, &cfg, &err);

ham_source_t source = {0};
ham_source_init_path(&source, "track.flac", &err);
ham_player_open(player, &source, &err);
ham_player_play(player, &err);

ham_player_status_t status = {0};
ham_player_state(player, &status);
// poll status from your loop; the player decodes on its own thread.

ham_player_destroy(player);
```

## API

Include the umbrella header `<ham.h>`. Public headers never expose FFmpeg or
PipeWire types.

### Sources

Create a `ham_source_t` with one of:

- `ham_source_init_memory(&source, bytes, size, &err)`
- `ham_source_init_path(&source, path, &err)`
- `ham_source_init_url(&source, url, headers, timeout_ms, &err)`

Source strings and bytes are borrowed and must stay valid until the decoder
opened on the source is closed. URL sources validate an `http://` or
`https://` URL, optional CRLF-delimited `Name: value\r\n` headers, and a
nonzero timeout. Opening a URL passes the headers and `rw_timeout` to
libavformat with bounded `probesize` and `max_analyze_duration`. HLS and DASH
manifests are handled by FFmpeg's demuxers over the same URL source.

### Decoder

- `ham_decoder_open(&decoder, arena, &source, &err)` opens the source, selects
  the best audio stream, validates the stream, and prepares decoding.
- `ham_decoder_info(decoder, &info)` copies codec, sample rate, channel count,
  channel layout, duration, and seekability.
- `ham_decoder_read(decoder, pcm, max_frames, &err)` returns up to
  `max_frames` interleaved `f32` frames, a short count at EOF, or a negative
  value on error. No whole-stream buffering happens.
- `ham_decoder_seek(decoder, frame, &actual_frame, &err)` seeks to a native
  frame, discards leading decoded frames, and reports the next frame position.
  Non-seekable sources fail with an error.
- `ham_decoder_close(decoder)` releases FFmpeg, resampler, and buffer state.

### Output

`ham_output_t` is the low-level PipeWire output seam:

- `ham_output_open` validates the format and allocates the handle, ring, and
  scratch storage in the caller's arena. No PipeWire connection is made until
  `ham_output_start`, so the ring can also be driven without a device.
- `ham_output_start` connects to the default sink and waits briefly for it to
  leave the connecting state.
- `ham_output_push` converts and queues interleaved `f32` PCM; it accepts the
  whole chunk or none when the ring lacks room.
- `ham_output_pull` is the real-time callback entry point: it copies queued
  frames and zero-fills the remainder, counting each underrun once.
- `ham_output_flush` discards queued PCM without disconnecting;
  `ham_output_stats` reads counters atomically; `ham_output_stop` and
  `ham_output_close` tear the backend down.

### Player

`ham_player_t` composes the decoder and output:

- `ham_player_create` prepares the player and either opens a PipeWire output
  from `ham_player_config_t.format` or borrows a supplied open output.
- `ham_player_open` opens a source and starts the decode thread, replacing any
  previous source.
- `ham_player_play`, `ham_player_pause`, `ham_player_stop`, and
  `ham_player_seek` issue transport requests processed by the decode thread.
- `ham_player_set_volume` stores a linear gain in `[0, 1]` atomically; it
  applies to the next decoded chunk and performs no automatic gain or
  normalization.
- `ham_player_state` returns a polled `ham_player_status_t` with state,
  native-frame position, duration, volume, underruns, and the last error.
- `ham_player_destroy` joins the decode thread, closes the decoder, and closes
  an owned output.

Playback states are `HAM_PLAYER_STOPPED`, `HAM_PLAYER_PLAYING`,
`HAM_PLAYER_PAUSED`, `HAM_PLAYER_ENDED`, and `HAM_PLAYER_ERROR`. An ended or
failed player must be seeked or reopened before playing again.

### Errors and limits

Failing calls return `false` or a negative frame count and set a static ASCII
message in `ham_error_t` when non-null. Limits are compile-time constants in
`<ham/types.h>`:

- `HAM_MAX_CHANNELS` = 32
- `HAM_MAX_SAMPLE_RATE` = 384000 Hz
- `HAM_MAX_FRAMES_PER_READ` = 65536
- `HAM_SOURCE_URL_MAX` = 8192 bytes
- `HAM_SOURCE_HEADERS_MAX` = 4096 bytes

## Memory and threading

- Caller-owned state and buffers use an `arena_t`; clearing or freeing it
  releases them in bulk. FFmpeg and PipeWire keep their own internal
  resources and release them in `ham_*_close`, `ham_*_destroy`, or `stop`.
- A decoder and an output handle are not safe for concurrent use, except where
  documented: one producer may call `ham_output_push` while PipeWire or a fake
  callback calls `ham_output_pull`, and `ham_output_stats` is atomic-safe.
  `ham_output_flush` must not race `ham_output_push`.
- `ham_player_set_volume` and `ham_player_state` may be called from any
  thread; the decode thread owns decoder I/O so the caller's frame loop stays
  non-blocking.

## Build and tests

ham builds with [Conjure](https://codeberg.org/h4rl/conjure):

```sh
conjure as debug build
conjure as release build

conjure as debug test              # all tests
conjure as debug test source       # one test
conjure as debug test --no-run     # build only
```

The flake exposes `ham` and `ham-debug` packages, each checked with the debug
test suite:

```sh
nix build .#ham
nix build .#ham-debug
```

Debug builds enable ASan, UBSan, and leak detection, and the test binaries are
plain executables under `bin/<test>/debug/`. The repository has direnv enabled;
with Nix, `direnv allow` or `nix develop` loads the dev shell containing Conjure,
the compiler, mold, pkg-config, FFmpeg, PipeWire, and htils.

The build emits a `ham.pc` requiring `htils-threadsafe`; FFmpeg and PipeWire
stay private `Requires.private` dependencies. The optional example's cheese,
font, and windowing libraries are not part of ham's `.pc` or the library link.

Tests live in `src/tests/` and cover wiring, memory/path/URL decoding, seek and
format handling, the PipeWire ring and conversion without a device, player
transport, and local HTTP/HLS/DASH fixtures. They do not open a real audio
device.

## Documentation

The public API is documented with Doxygen comments in `include/ham/`. The main
page is `doxy_mainpage.md`; `Doxyfile` builds HTML into `doc/html` and DocBook
into `doc/docbook`.

`scripts/gen-docs.sh` runs Doxygen and Pandoc to regenerate the Markdown API
pages under `docs/api/` for Context7. Doxygen warnings are treated as errors,
so every documented declaration must match its signature and return type. The
dev shell provides both Doxygen and Pandoc:

```sh
scripts/gen-docs.sh
```

CI regenerates the docs on GitHub and fails on Doxygen warnings or stale
tracked pages. Pushes to the default branch and tags deploy the HTML reference
to the Cloudflare Pages project `ham-docs` with Wrangler.

## Example player

`examples/butter.c` is a standalone cheese player app rendered with butter. It
scans the `music/` directory in the repository root, probes supported audio
files with ham's decoder, lists them in the queue, and plays the selected track
through `ham_player_t` and PipeWire. The directory is git-excluded except for
`music/README.md`.

```sh
conjure as butter-release test --no-run
./ham-butter-wayland
# or, under X11:
./ham-butter-x11
```

Run the app from the repository root so the relative `music/` path resolves.
With no audio files present the window shows a prompt to place files in
`music/`.

## Dependencies

Build tools:

- [Conjure](https://codeberg.org/h4rl/conjure)
- A C compiler with GNU11 support
- mold linker
- pkg-config

Libraries, with pkg-config module names:

- [htils](https://github.com/h4rldev/htils) (`htils-threadsafe`, public):
  types, arenas, strings, threading, and test helpers.
- FFmpeg via `ffmpeg-headless` (`libavformat`, `libavcodec`, `libavutil`,
  `libswresample`, private). ham links no `libavdevice`, `libavfilter`, or
  `libswscale`. FFmpeg's license follows the linked FFmpeg build: nixpkgs'
  `ffmpeg-headless` is built with `--enable-gpl --enable-version3
  --disable-nonfree`, so its components carry that build's LGPL/GPL terms.
  Review those terms when distributing ham; ham enables no non-free
  components.
- [PipeWire](https://pipewire.org/) (`libpipewire-0.3`, private) for device
  output.

The optional butter player example additionally uses cheese, bread, and
butter, plus Vulkan, Wayland or X11, freetype, fribidi, and harfbuzz. A Nix
dev shell (`nix develop`) provides all of these inputs; Nix is convenient, not
required for the library itself.

## License

ham is licensed under the BSD-3 Clause License - See [LICENSE](LICENSE) for more details. 
