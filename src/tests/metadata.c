/***********************************/

#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <htils/arena.h>
#include <htils/basictypes.h>
#include <htils/string.h>
#include <htils/stringmap.h>
#include <htils/thread.h>

#include <libavutil/log.h>

#include <ham/decode.h>
#include <ham/error.h>
#include <ham/metadata.h>
#include <ham/output.h>
#include <ham/player.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

/** @brief Embedded 16-frame 8 kHz stereo 16-bit untagged WAV fixture. */
static const u8 wav_fixture[] = {
    0x52, 0x49, 0x46, 0x46, 0x64, 0x00, 0x00, 0x00, 0x57, 0x41, 0x56, 0x45,
    0x66, 0x6d, 0x74, 0x20, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00,
    0x40, 0x1f, 0x00, 0x00, 0x00, 0x7d, 0x00, 0x00, 0x04, 0x00, 0x10, 0x00,
    0x64, 0x61, 0x74, 0x61, 0x40, 0x00, 0x00, 0x00, 0xc0, 0xe0, 0x40, 0x1f,
    0xa8, 0xe4, 0x4c, 0x1d, 0x90, 0xe8, 0x58, 0x1b, 0x78, 0xec, 0x64, 0x19,
    0x60, 0xf0, 0x70, 0x17, 0x48, 0xf4, 0x7c, 0x15, 0x30, 0xf8, 0x88, 0x13,
    0x18, 0xfc, 0x94, 0x11, 0x00, 0x00, 0xa0, 0x0f, 0xe8, 0x03, 0xac, 0x0d,
    0xd0, 0x07, 0xb8, 0x0b, 0xb8, 0x0b, 0xc4, 0x09, 0xa0, 0x0f, 0xd0, 0x07,
    0x88, 0x13, 0xdc, 0x05, 0x70, 0x17, 0xe8, 0x03, 0x58, 0x1b, 0xf4, 0x01,
};

/** @brief Embedded valid 1x1 red PNG. */
static const u8 png_red[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xde, 0x00, 0x00, 0x00,
    0x0c, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0x00,
    0x00, 0x03, 0x01, 0x01, 0x00, 0xc9, 0xfe, 0x92, 0xef, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

/** @brief Embedded valid 1x1 blue PNG. */
static const u8 png_blue[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xde, 0x00, 0x00, 0x00,
    0x0c, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x60, 0x60, 0xf8, 0x0f,
    0x00, 0x01, 0x03, 0x01, 0x00, 0x08, 0x89, 0xc2, 0xec, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

/** @brief FLAC STREAMINFO block for 8 kHz mono 16-bit 160-frame audio. */
static const u8 flac_streaminfo[] = {
    0x00, 0xa0, 0x00, 0xa0, 0x00, 0x00, 0x7a, 0x00, 0x00, 0x7a, 0x01, 0xf4,
    0x00, 0xf0, 0x00, 0x00, 0x00, 0xa0, 0x70, 0x0b, 0xc7, 0x11, 0x27, 0xf0,
    0xc9, 0x43, 0x7f, 0x3d, 0x9b, 0x6b, 0xd6, 0xcd, 0x91, 0x06,
};

/** @brief One FLAC audio frame for the embedded STREAMINFO. */
static const u8 flac_frames[] = {
    0xff, 0xf8, 0x64, 0x08, 0x00, 0x9f, 0x37, 0x4e, 0x00, 0x00, 0x05, 0x6b,
    0x0a, 0x32, 0x0d, 0xc5, 0x0f, 0xb6, 0x0f, 0xcd, 0x0e, 0x05, 0x0a, 0x94,
    0xe5, 0x99, 0x60, 0xbd, 0x2a, 0x66, 0x43, 0x7d, 0x18, 0xac, 0x8f, 0x1d,
    0x21, 0x1f, 0xbf, 0x28, 0x00, 0x4a, 0x5e, 0xfe, 0x42, 0x20, 0x4c, 0x11,
    0x0c, 0xa4, 0x2f, 0x57, 0x7e, 0xec, 0xa6, 0x23, 0x08, 0x22, 0x1a, 0x6a,
    0xfc, 0xaa, 0xab, 0x32, 0x30, 0x8c, 0x23, 0x1b, 0x6e, 0xbc, 0xf0, 0x7c,
    0xbb, 0x19, 0x04, 0x31, 0x0d, 0x4c, 0xf5, 0x5c, 0xbd, 0xec, 0xc4, 0x62,
    0x08, 0x42, 0x62, 0x3c, 0x57, 0x7e, 0xf7, 0x71, 0x10, 0x82, 0x31, 0x9b,
    0x65, 0xa2, 0xc1, 0x6b, 0x91, 0x44, 0x62, 0x18, 0xcc, 0x6e, 0x47, 0x5e,
    0x52, 0xd7, 0xd1, 0x0c, 0xc2, 0x10, 0x84, 0xd2, 0xf2, 0xf2, 0xf7, 0x90,
    0x12, 0xaa,
};

/** @brief Mutable fixture output buffer. */
typedef struct fixture_buf {
  u8 *data;   /**< Destination bytes. */
  size_t len; /**< Bytes written. */
  size_t cap; /**< Buffer capacity. */
} fixture_buf_t;

//
//
//

static u8 rich_fixture_bytes[65536];
static u8 bad_fixture_bytes[262144];

//
//
//

/** @brief Initialize a fixture output buffer. */
static void buf_init(fixture_buf_t *buf, u8 *data, size_t cap) {
  buf->data = data;
  buf->len = 0;
  buf->cap = cap;
}

//
//
//

/** @brief Append raw bytes to a fixture buffer. */
static void buf_bytes(fixture_buf_t *buf, const u8 *data, size_t len) {
  assert(len <= buf->cap - buf->len);
  if (len > 0)
    memcpy(buf->data + buf->len, data, len);
  buf->len += len;
}

//
//
//

/** @brief Append one byte to a fixture buffer. */
static void buf_u8(fixture_buf_t *buf, u8 value) { buf_bytes(buf, &value, 1); }

//
//
//

/** @brief Append big-endian 32-bit value. */
static void buf_u32_be(fixture_buf_t *buf, u32 value) {
  u8 bytes[4] = {(u8)(value >> 24), (u8)(value >> 16), (u8)(value >> 8),
                 (u8)value};
  buf_bytes(buf, bytes, sizeof(bytes));
}

//
//
//

/** @brief Append little-endian 32-bit value. */
static void buf_u32_le(fixture_buf_t *buf, u32 value) {
  u8 bytes[4] = {(u8)value, (u8)(value >> 8), (u8)(value >> 16),
                 (u8)(value >> 24)};
  buf_bytes(buf, bytes, sizeof(bytes));
}

//
//
//

/** @brief Append a null-terminated string. */
static void buf_cstr(fixture_buf_t *buf, const cstr *text) {
  buf_bytes(buf, (const u8 *)text, strlen(text));
}

//
//
//

/** @brief Begin a FLAC metadata block with a placeholder length. */
static size_t flac_block_begin(fixture_buf_t *buf, u8 type, b32 last) {
  buf_u8(buf, (u8)((last ? 0x80u : 0u) | (type & 0x7fu)));
  size_t length_pos = buf->len;
  buf_u8(buf, 0);
  buf_u8(buf, 0);
  buf_u8(buf, 0);
  return length_pos;
}

//
//
//

/** @brief Patch a FLAC metadata block length placeholder. */
static void flac_block_end(fixture_buf_t *buf, size_t length_pos) {
  u32 length = (u32)(buf->len - length_pos - 3u);
  buf->data[length_pos] = (u8)(length >> 16);
  buf->data[length_pos + 1u] = (u8)(length >> 8);
  buf->data[length_pos + 2u] = (u8)length;
}

//
//
//

/** @brief Append one Vorbis comment with a length prefix. */
static void vorbis_comment(fixture_buf_t *buf, const u8 *data, size_t len) {
  buf_u32_le(buf, (u32)len);
  buf_bytes(buf, data, len);
}

//
//
//

/** @brief Append one Vorbis comment string. */
static void vorbis_comment_cstr(fixture_buf_t *buf, const cstr *text) {
  vorbis_comment(buf, (const u8 *)text, strlen(text));
}

//
//
//

/** @brief Append one FLAC PICTURE block payload. */
static void flac_picture(fixture_buf_t *buf, u32 type, const cstr *mime,
                         const cstr *desc, const u8 *image, size_t image_size,
                         b32 last) {
  size_t block = flac_block_begin(buf, 6u, last);
  buf_u32_be(buf, type);
  buf_u32_be(buf, (u32)strlen(mime));
  buf_cstr(buf, mime);
  buf_u32_be(buf, (u32)strlen(desc));
  buf_cstr(buf, desc);
  buf_u32_be(buf, 1u);
  buf_u32_be(buf, 1u);
  buf_u32_be(buf, 24u);
  buf_u32_be(buf, 0u);
  buf_u32_be(buf, (u32)image_size);
  buf_bytes(buf, image, image_size);
  flac_block_end(buf, block);
}

//
//
//

/** @brief Start a FLAC fixture with STREAMINFO. */
static void flac_start(fixture_buf_t *buf) {
  buf_bytes(buf, (const u8 *)"fLaC", 4u);
  size_t block = flac_block_begin(buf, 0u, false);
  buf_bytes(buf, flac_streaminfo, sizeof(flac_streaminfo));
  flac_block_end(buf, block);
}

//
//
//

/** @brief Append the trailing FLAC audio frame bytes. */
static void flac_finish(fixture_buf_t *buf) {
  buf_bytes(buf, flac_frames, sizeof(flac_frames));
}

//
//
//

/** @brief Build the rich multi-value fixture with two attached pictures. */
static void build_rich_fixture(fixture_buf_t *buf) {
  static const cstr *comments[] = {
      "TITLE=Rich Title",
      "TITLESORT=Rich Sort",
      "ARTIST=Artist One",
      "ARTIST=Artist Two",
      "ALBUM=Rich Album",
      "ALBUMSORT=Album Sort",
      "ALBUMARTIST=Album Artist",
      "GENRE=Rock",
      "GENRE=Electronic",
      "COMPOSER=Comp One",
      "COMPOSER=Comp Two",
      "LYRICIST=Lyr One",
      "TRACKNUMBER=3",
      "TRACKTOTAL=12",
      "DISCNUMBER=1",
      "DISCTOTAL=2",
      "DATE=2024-05-06",
      "ORIGINALDATE=2023-01-02",
      "COMMENT=A comment",
      "LYRICS=la la",
      "BPM=120.5",
      "COMPILATION=1",
      "LABEL=Label X",
      "COPYRIGHT=(c) me",
      "ISRC=USABC1234567",
      "MUSICBRAINZ_TRACKID=mb-track",
      "MUSICBRAINZ_ALBUMID=mb-album",
      "MUSICBRAINZ_RELEASEGROUPID=mb-group",
      "MUSICBRAINZ_ARTISTID=mb-artist",
      "MUSICBRAINZ_WORKID=mb-work",
      "ENCODER=enc",
      "GROUPING=grp",
      "CUSTOMTAG=custom value",
      "PERFORMER=Artist One",
      "REPLAYGAIN_TRACK_GAIN=-3.0 dB",
  };

  buf_init(buf, rich_fixture_bytes, sizeof(rich_fixture_bytes));
  flac_start(buf);
  size_t block = flac_block_begin(buf, 4u, false);
  const cstr *vendor = "hamtest";
  buf_u32_le(buf, (u32)strlen(vendor));
  buf_cstr(buf, vendor);
  buf_u32_le(buf, (u32)(sizeof(comments) / sizeof(comments[0])));
  for (size_t i = 0; i < sizeof(comments) / sizeof(comments[0]); i++)
    vorbis_comment_cstr(buf, comments[i]);
  flac_block_end(buf, block);
  flac_picture(buf, 3u, "image/png", "front cover", png_red, sizeof(png_red),
               false);
  flac_picture(buf, 4u, "image/png", "back cover", png_blue, sizeof(png_blue),
               true);
  flac_finish(buf);
}

//
//
//

/** @brief Build a fixture with oversized, invalid, and many-picture metadata.
 */
static void build_bad_fixture(fixture_buf_t *buf) {
  buf_init(buf, bad_fixture_bytes, sizeof(bad_fixture_bytes));
  flac_start(buf);
  size_t block = flac_block_begin(buf, 4u, false);
  const cstr *vendor = "hamtest";
  buf_u32_le(buf, (u32)strlen(vendor));
  buf_cstr(buf, vendor);
  buf_u32_le(buf, 4u);
  vorbis_comment_cstr(buf, "TITLE=Bad Metadata");
  vorbis_comment_cstr(buf, "ARTIST=Good Artist");

  buf_u32_le(buf, 70004u);
  buf_cstr(buf, "BIG=");
  for (u32 i = 0; i < 70000u; i++)
    buf_u8(buf, 'x');

  static const u8 invalid_utf8[] = {'B', 'A', 'D', '=', 0xff, 0xfe};
  vorbis_comment(buf, invalid_utf8, sizeof(invalid_utf8));
  static const u8 truncated_utf8[] = {'T', 'R', 'U', 'N', 'C', '=', 'p',
                                      'r', 'e', 'f', 'i', 'x', 0xc2};
  vorbis_comment(buf, truncated_utf8, sizeof(truncated_utf8));
  flac_block_end(buf, block);

  for (u32 i = 0; i < HAM_METADATA_ARTWORK_MAX + 2u; i++) {
    cstr desc[32];
    snprintf(desc, sizeof(desc), "picture %u", i);
    flac_picture(buf, 3u, "image/png", desc, png_red, sizeof(png_red),
                 i == HAM_METADATA_ARTWORK_MAX + 1u);
  }
  flac_finish(buf);
}

//
//
//

/** @brief Assert two strings are non-null and equal. */
static void expect_text(const cstr *actual, const cstr *expected) {
  assert(actual != null);
  assert(strcmp(actual, expected) == 0);
}

//
//
//

/** @brief Assert two byte ranges are equal. */
static void expect_bytes(const u8 *actual, const u8 *expected, size_t size) {
  assert(actual != null);
  assert(memcmp(actual, expected, size) == 0);
}

//
//
//

/** @brief Fetch a tag header and assert it is present. */
static const ham_tag_values_t *expect_tag(const ham_metadata_t *metadata,
                                          const cstr *key) {
  const ham_tag_values_t *values = ham_metadata_tag(metadata, key);
  assert(values != null);
  return values;
}

//
//
//

/** @brief Check the rich fixture's known, raw, technical, and artwork fields.
 */
static void expect_rich(const ham_metadata_t *metadata) {
  const ham_metadata_known_t *known = &metadata->known;
  const ham_metadata_technical_t *tech = &metadata->technical;

  assert(metadata->tags != null);
  assert(!metadata->truncated);
  expect_text(known->title, "Rich Title");
  expect_text(known->sort_title, "Rich Sort");
  expect_text(known->album, "Rich Album");
  expect_text(known->sort_album, "Album Sort");
  expect_text(known->album_artist, "Album Artist");
  assert(known->artist_count == 2u);
  expect_text(known->artists[0], "Artist One");
  expect_text(known->artists[1], "Artist Two");
  assert(known->genre_count == 2u);
  expect_text(known->genres[0], "Rock");
  expect_text(known->genres[1], "Electronic");
  assert(known->composer_count == 2u);
  expect_text(known->composers[0], "Comp One");
  expect_text(known->composers[1], "Comp Two");
  assert(known->lyricist_count == 1u);
  expect_text(known->lyricists[0], "Lyr One");
  assert(known->track_number == 3u && known->track_total == 12u);
  assert(known->disc_number == 1u && known->disc_total == 2u);
  expect_text(known->date, "2024-05-06");
  expect_text(known->original_date, "2023-01-02");
  assert(known->has_bpm && known->bpm > 120.4 && known->bpm < 120.6);
  assert(known->has_compilation && known->compilation);
  expect_text(known->comment, "A comment");
  expect_text(known->lyrics, "la la");
  expect_text(known->label, "Label X");
  expect_text(known->copyright, "(c) me");
  expect_text(known->isrc, "USABC1234567");
  expect_text(known->encoder, "enc");
  expect_text(known->grouping, "grp");
  expect_text(known->musicbrainz_recording_id, "mb-track");
  expect_text(known->musicbrainz_release_id, "mb-album");
  expect_text(known->musicbrainz_release_group_id, "mb-group");
  expect_text(known->musicbrainz_artist_id, "mb-artist");
  expect_text(known->musicbrainz_work_id, "mb-work");

  const ham_tag_values_t *custom = expect_tag(metadata, "CUSTOMTAG");
  assert(custom->count == 1u);
  expect_text(custom->values[0], "custom value");
  const ham_tag_values_t *gain = expect_tag(metadata, "replaygain_track_gain");
  assert(gain->count == 1u);
  expect_text(gain->values[0], "-3.0 dB");
  const ham_tag_values_t *performer = expect_tag(metadata, "performer");
  assert(performer->count == 1u);
  expect_text(performer->values[0], "Artist One");
  const ham_tag_values_t *artists = expect_tag(metadata, "ARTIST");
  assert(artists->count == 2u);
  expect_text(artists->values[0], "Artist One");
  expect_text(artists->values[1], "Artist Two");

  expect_text(tech->codec, "flac");
  expect_text(tech->container, "flac");
  assert(tech->sample_rate == 8000u);
  assert(tech->channels == 1u);
  assert(tech->bits_per_sample == 16u);
  assert(tech->bit_rate > 0u);
  assert(tech->duration_frames == 160u && tech->has_duration);
  assert(tech->seekable);

  assert(metadata->artwork != null);
  assert(metadata->artwork_count == 2u);
  assert(metadata->artwork[0].index == 0u);
  assert(metadata->artwork[0].type == HAM_ARTWORK_FRONT_COVER);
  expect_text(metadata->artwork[0].mime, "image/png");
  expect_text(metadata->artwork[0].description, "front cover");
  assert(metadata->artwork[0].size == sizeof(png_red));
  expect_bytes(metadata->artwork[0].bytes, png_red, sizeof(png_red));
  assert(metadata->artwork[1].index == 1u);
  assert(metadata->artwork[1].type == HAM_ARTWORK_BACK_COVER);
  expect_text(metadata->artwork[1].mime, "image/png");
  expect_text(metadata->artwork[1].description, "back cover");
  assert(metadata->artwork[1].size == sizeof(png_blue));
  expect_bytes(metadata->artwork[1].bytes, png_blue, sizeof(png_blue));
}

//
//
//

/** @brief Check an untagged WAV snapshot is empty but technical. */
static void expect_untagged_wav(const ham_metadata_t *metadata) {
  assert(metadata->tags != null);
  assert(metadata->tags->count == 0u);
  assert(metadata->known.title == null);
  assert(metadata->known.artist_count == 0u);
  assert(metadata->artwork == null && metadata->artwork_count == 0u);
  assert(!metadata->truncated);
  expect_text(metadata->technical.codec, "pcm_s16le");
  expect_text(metadata->technical.container, "wav");
  assert(metadata->technical.sample_rate == 8000u);
  assert(metadata->technical.channels == 2u);
  assert(metadata->technical.bits_per_sample == 16u);
  assert(metadata->technical.duration_frames == 16u);
  assert(metadata->technical.has_duration);
  assert(metadata->technical.seekable);
}

//
//
//

/** @brief Minimal loopback HTTP server fixture. */
typedef struct metadata_server {
  i32 listen_fd;          /**< Listening socket. */
  const u8 *body;         /**< Response body. */
  size_t size;            /**< Response body size. */
  atomic_int stop;        /**< Set to stop the accept loop. */
  atomic_int header_seen; /**< Set when the Jellyfin header arrived. */
  htils_thread_t thread;  /**< Server thread. */
  cstr url[96];           /**< URL for the served fixture. */
} metadata_server_t;

//
//
//

/** @brief Send all bytes on a socket. */
static b32 send_all(i32 fd, const u8 *data, size_t size) {
  size_t sent = 0;
  while (sent < size) {
    ssize_t written = send(fd, data + sent, size - sent, 0);
    if (written < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (written == 0)
      return false;
    sent += (size_t)written;
  }
  return true;
}

//
//
//

/** @brief Accept and serve one fixture response per connection. */
static void metadata_server_thread(void *arg) {
  metadata_server_t *server = arg;
  while (!atomic_load(&server->stop)) {
    struct pollfd pfd = {.fd = server->listen_fd, .events = POLLIN};
    i32 ready = poll(&pfd, 1, 20);
    if (ready <= 0)
      continue;

    i32 fd = accept(server->listen_fd, null, null);
    if (fd < 0)
      continue;

    cstr request[2048];
    ssize_t got = recv(fd, request, sizeof(request) - 1u, 0);
    if (got > 0) {
      request[got] = '\0';
      if (strstr(request, "X-Jellyfin-Token: test-token\r\n"))
        atomic_store(&server->header_seen, 1);

      cstr header[256];
      i32 header_size = snprintf(header, sizeof(header),
                                 "HTTP/1.1 200 OK\r\n"
                                 "Content-Type: audio/flac\r\n"
                                 "Content-Length: %zu\r\n"
                                 "Accept-Ranges: bytes\r\n"
                                 "Connection: close\r\n\r\n",
                                 server->size);
      if (header_size > 0 && (size_t)header_size < sizeof(header)) {
        send_all(fd, (const u8 *)header, (size_t)header_size);
        send_all(fd, server->body, server->size);
      }
    }

    close(fd);
  }
}

//
//
//

/** @brief Start a loopback test server. */
static void metadata_server_start(metadata_server_t *server, const u8 *body,
                                  size_t size) {
  memset(server, 0, sizeof(*server));
  server->body = body;
  server->size = size;
  atomic_init(&server->stop, 0);
  atomic_init(&server->header_seen, 0);

  i32 fd = socket(AF_INET, SOCK_STREAM, 0);
  assert(fd >= 0);
  i32 enable = 1;
  assert(setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable)) ==
         0);

  struct sockaddr_in address = {
      .sin_family = AF_INET,
      .sin_addr.s_addr = htonl(INADDR_LOOPBACK),
      .sin_port = 0,
  };
  assert(bind(fd, (const struct sockaddr *)&address, sizeof(address)) == 0);
  assert(listen(fd, 8) == 0);

  socklen_t address_size = sizeof(address);
  assert(getsockname(fd, (struct sockaddr *)&address, &address_size) == 0);
  server->listen_fd = fd;

  i32 url_size =
      snprintf(server->url, sizeof(server->url),
               "http://127.0.0.1:%u/song.flac", (u32)ntohs(address.sin_port));
  assert(url_size > 0 && (size_t)url_size < sizeof(server->url));
  assert(htils_thread_start(&server->thread, metadata_server_thread, server));
}

//
//
//

/** @brief Stop and join a loopback test server. */
static void metadata_server_stop(metadata_server_t *server) {
  atomic_store(&server->stop, 1);
  htils_thread_join(&server->thread);
  close(server->listen_fd);
  server->listen_fd = -1;
}

//
//
//

/** @brief Merge a provider value over a probed snapshot and validate rules. */
static void check_merge(arena_t *arena, const ham_metadata_t *base) {
  arena_t *provider_arena = arena_new(MiB(1), KiB(64));
  ham_error_t err = {0};

  ham_metadata_t provider = {0};
  provider.tags = sm_new(provider_arena, 0);

  static const cstr *artist_vals[] = {"Provider Artist"};
  static const cstr *performer_vals[] = {"Provider Artist"};
  ham_tag_values_t artist_tag = {.values = artist_vals, .count = 1};
  ham_tag_values_t performer_tag = {.values = performer_vals, .count = 1};
  sm_insert(provider.tags, string_from_cstr(provider_arena, "artist"),
            &artist_tag);
  sm_insert(provider.tags, string_from_cstr(provider_arena, "performer"),
            &performer_tag);

  provider.known.album_artist = "Provider Album Artist";
  provider.known.track_number = 7u;

  static const u8 provider_png[] = {1, 2, 3, 4, 5};
  ham_metadata_artwork_t provider_art = {
      .mime = "image/png",
      .description = "provider cover",
      .type = HAM_ARTWORK_FRONT_COVER,
      .bytes = provider_png,
      .size = sizeof(provider_png),
  };
  provider.artwork = &provider_art;
  provider.artwork_count = 1u;

  ham_metadata_t merged = {0};
  assert(ham_metadata_merge(arena, base, &provider, &merged, &err));
  assert(err.message == null);

  arena_free(provider_arena);

  assert(!merged.truncated);
  expect_text(merged.known.title, "Rich Title");
  expect_text(merged.known.album_artist, "Provider Album Artist");
  expect_text(merged.known.album, "Rich Album");
  assert(merged.known.artist_count == 1u);
  expect_text(merged.known.artists[0], "Provider Artist");
  assert(merged.known.track_number == 7u);
  assert(merged.known.track_total == 12u);

  const ham_tag_values_t *artist = expect_tag(&merged, "artist");
  const ham_tag_values_t *performer = expect_tag(&merged, "performer");
  assert(artist->count == 1u && performer->count == 1u);
  expect_text(artist->values[0], "Provider Artist");
  expect_text(performer->values[0], "Provider Artist");
  const ham_tag_values_t *album_artist = expect_tag(&merged, "albumartist");
  assert(album_artist->count == 1u);
  expect_text(album_artist->values[0], "Provider Album Artist");
  const ham_tag_values_t *track = expect_tag(&merged, "track");
  expect_text(track->values[0], "7/12");
  const ham_tag_values_t *custom = expect_tag(&merged, "CUSTOMTAG");
  expect_text(custom->values[0], "custom value");

  assert(merged.artwork != null);
  assert(merged.artwork_count == 3u);
  assert(merged.artwork[0].index == 0u &&
         merged.artwork[0].type == HAM_ARTWORK_FRONT_COVER);
  assert(merged.artwork[1].index == 1u &&
         merged.artwork[1].type == HAM_ARTWORK_BACK_COVER);
  assert(merged.artwork[2].index == 2u);
  expect_text(merged.artwork[2].description, "provider cover");
  assert(merged.artwork[2].size == sizeof(provider_png));
  expect_bytes(merged.artwork[2].bytes, provider_png, sizeof(provider_png));

  ham_metadata_t empty_provider = {0};
  ham_metadata_t merged_again = {0};
  assert(
      ham_metadata_merge(arena, &merged, &empty_provider, &merged_again, &err));
  expect_text(merged_again.known.album_artist, "Provider Album Artist");
  assert(merged_again.known.track_number == 7u);
  assert(merged_again.known.track_total == 12u);
  assert(merged_again.known.artist_count == 1u);
  expect_text(merged_again.known.artists[0], "Provider Artist");
  assert(merged_again.artwork_count == 3u);

  assert(ham_metadata_merge(arena, base, &provider, &provider, &err) == false);
  assert(err.message != null);

  ham_metadata_t invalid_provider = {0};
  invalid_provider.technical.sample_rate = HAM_MAX_SAMPLE_RATE + 1u;
  invalid_provider.technical.channels = HAM_MAX_CHANNELS + 1u;
  ham_metadata_t guarded = {0};
  assert(ham_metadata_merge(arena, base, &invalid_provider, &guarded, &err));
  assert(guarded.truncated);
  assert(guarded.technical.sample_rate == 8000u);
  assert(guarded.technical.channels == 1u);
}

//
//
//

int main(void) {
  signal(SIGPIPE, SIG_IGN);
  av_log_set_level(AV_LOG_QUIET);

  arena_t *arena = arena_new(MiB(64), MiB(1));
  ham_error_t err = {0};

  fixture_buf_t rich_buf = {0};
  build_rich_fixture(&rich_buf);
  fixture_buf_t bad_buf = {0};
  build_bad_fixture(&bad_buf);

  ham_source_t rich_source = {0};
  assert(
      ham_source_init_memory(&rich_source, rich_buf.data, rich_buf.len, &err));

  ham_metadata_t rich = {0};
  assert(ham_metadata_probe(arena, &rich_source, &rich, &err));
  expect_rich(&rich);
  check_merge(arena, &rich);

  char path[] = "/tmp/ham-metadata-XXXXXX";
  i32 file = mkstemp(path);
  assert(file >= 0);
  size_t written = 0;
  while (written < rich_buf.len) {
    ssize_t n = write(file, rich_buf.data + written, rich_buf.len - written);
    assert(n > 0);
    written += (size_t)n;
  }
  close(file);

  ham_source_t path_source = {0};
  assert(ham_source_init_path(&path_source, path, &err));
  ham_metadata_t path_meta = {0};
  assert(ham_metadata_probe(arena, &path_source, &path_meta, &err));
  expect_rich(&path_meta);
  assert(unlink(path) == 0);

  metadata_server_t server = {0};
  metadata_server_start(&server, rich_buf.data, rich_buf.len);
  cstr headers[] = "X-Jellyfin-Token: test-token\r\n";
  ham_source_t url_source = {0};
  assert(ham_source_init_url(&url_source, server.url, headers, 5000u, &err));
  ham_metadata_t url_meta = {0};
  assert(ham_metadata_probe(arena, &url_source, &url_meta, &err));
  expect_rich(&url_meta);
  assert(atomic_load(&server.header_seen) == 1);
  metadata_server_stop(&server);

  ham_source_t wav_source = {0};
  assert(ham_source_init_memory(&wav_source, wav_fixture, sizeof(wav_fixture),
                                &err));
  ham_metadata_t wav_meta = {0};
  assert(ham_metadata_probe(arena, &wav_source, &wav_meta, &err));
  expect_untagged_wav(&wav_meta);

  ham_source_t bad_source = {0};
  assert(ham_source_init_memory(&bad_source, bad_buf.data, bad_buf.len, &err));
  ham_metadata_t bad_meta = {0};
  assert(ham_metadata_probe(arena, &bad_source, &bad_meta, &err));
  assert(bad_meta.truncated);
  expect_text(bad_meta.known.title, "Bad Metadata");
  assert(bad_meta.known.artist_count == 1u);
  expect_text(bad_meta.known.artists[0], "Good Artist");
  assert(ham_metadata_tag(&bad_meta, "big") == null);
  assert(ham_metadata_tag(&bad_meta, "bad") == null);
  assert(ham_metadata_tag(&bad_meta, "trunc") == null);
  assert(bad_meta.artwork_count == HAM_METADATA_ARTWORK_MAX);
  assert(bad_meta.artwork != null);
  for (u32 i = 0; i < bad_meta.artwork_count; i++) {
    assert(bad_meta.artwork[i].index == i);
    assert(bad_meta.artwork[i].size == sizeof(png_red));
    expect_bytes(bad_meta.artwork[i].bytes, png_red, sizeof(png_red));
  }

  ham_decoder_t *decoder = null;
  assert(ham_decoder_open(&decoder, arena, &rich_source, &err));
  ham_metadata_t decoder_meta = {0};
  assert(ham_decoder_metadata(decoder, &decoder_meta));
  expect_text(decoder_meta.known.title, "Rich Title");
  assert(decoder_meta.artwork_count == 2u);
  ham_decoder_close(decoder);

  ham_output_format_t format = {8000u, 1u};
  ham_output_t *output = null;
  assert(ham_output_open(&output, arena, &format, &err));
  ham_player_config_t config = {.format = format, .output = output};
  ham_player_t *player = null;
  assert(ham_player_create(&player, arena, &config, &err));

  ham_metadata_t player_meta = {0};
  assert(!ham_player_metadata(player, &player_meta));
  assert(player_meta.tags == null);
  assert(ham_player_open(player, &rich_source, &err));
  assert(ham_player_metadata(player, &player_meta));
  expect_text(player_meta.known.title, "Rich Title");
  assert(player_meta.known.artist_count == 2u);
  assert(player_meta.artwork_count == 2u);
  assert(player_meta.technical.sample_rate == 8000u);
  assert(player_meta.technical.channels == 1u);
  expect_bytes(player_meta.artwork[1].bytes, png_blue, sizeof(png_blue));

  ham_metadata_t old_player_meta = player_meta;
  assert(ham_player_open(player, &wav_source, &err));
  assert(ham_player_metadata(player, &player_meta));
  assert(player_meta.tags->count == 0u);
  assert(player_meta.known.title == null);
  expect_text(old_player_meta.known.title, "Rich Title");

  static const u8 garbage[16] = {0};
  ham_source_t garbage_source = {0};
  assert(
      ham_source_init_memory(&garbage_source, garbage, sizeof(garbage), &err));
  assert(ham_player_open(player, &garbage_source, &err) == false);
  assert(err.message != null);
  assert(!ham_player_metadata(player, &player_meta));
  assert(player_meta.tags == null);

  ham_player_destroy(player);
  ham_output_close(output);

  ham_source_t missing_source = {0};
  assert(ham_source_init_path(&missing_source,
                              "/tmp/ham-metadata-does-not-exist.flac", &err));
  ham_source_t batch_sources[] = {rich_source, wav_source, garbage_source,
                                  missing_source};
  ham_metadata_result_t results[4] = {0};
  assert(ham_metadata_probe_batch(arena, batch_sources, 4u, results, &err));
  assert(err.message == null);
  assert(results[0].ok);
  expect_rich(&results[0].metadata);
  assert(results[0].error.message == null);
  assert(results[1].ok);
  expect_untagged_wav(&results[1].metadata);
  assert(results[2].ok == false);
  assert(results[2].error.message != null);
  assert(results[2].metadata.tags == null);
  assert(results[3].ok == false);
  assert(results[3].error.message != null);
  assert(results[3].metadata.tags == null);
  assert(ham_metadata_probe_batch(arena, null, 0u, null, &err));

  assert(ham_metadata_probe_batch(arena, null, 1u, results, &err) == false);
  assert(err.message != null);
  assert(ham_metadata_probe_batch(null, batch_sources, 1u, results, &err) ==
         false);
  assert(err.message != null);

  ham_metadata_t empty = {0};
  assert(ham_metadata_probe(arena, &rich_source, &empty, &err));
  assert(ham_metadata_probe(arena, &rich_source, &empty, &err));
  assert(ham_metadata_probe(null, &rich_source, &empty, &err) == false);
  assert(ham_metadata_probe(arena, null, &empty, &err) == false);
  assert(ham_metadata_probe(arena, &rich_source, null, &err) == false);

  arena_free(arena);
  return 0;
}
