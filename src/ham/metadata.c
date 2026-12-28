/***********************************/

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <htils/arena.h>
#include <htils/basictypes.h>
#include <htils/string.h>
#include <htils/stringmap.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>

#include <ham/error.h>
#include <ham/ffmpeg_types.h>
#include <ham/metadata.h>
#include <ham/types.h>

/***********************************/

#define HAM_AVIO_BUFFER_SIZE 32768
#define HAM_URL_PROBE_BYTES 1048576u
#define HAM_URL_ANALYZE_US 2000000

/** @brief One normalized header alias. */
typedef struct metadata_alias {
  const cstr *from; /**< Alias spelling before normalization. */
  const cstr *to;   /**< Canonical header spelling. */
} metadata_alias_t;

//
//
//

/** @brief Borrowed memory position for metadata probe AVIO callbacks. */
typedef struct metadata_memory_io {
  const u8 *bytes; /**< Borrowed encoded bytes. */
  u64 size;        /**< Size of @c bytes in bytes. */
  u64 pos;         /**< Current read position in bytes. */
} metadata_memory_io_t;

//
//
//

/** @brief Reusable bounded probe scratch resources. */
typedef struct metadata_scratch {
  u8 *avio_buffer;      /**< Reused custom AVIO buffer, or null. */
  i32 avio_buffer_size; /**< Size of @c avio_buffer in bytes. */
} metadata_scratch_t;

//
//
//

/** @brief Open demuxer state for one probe. */
typedef struct metadata_open {
  av_format_context_t *fmt_ctx;   /**< Demuxer context. */
  av_io_context_t *avio;          /**< Custom memory AVIO, or null. */
  metadata_memory_io_t memory_io; /**< State for custom memory AVIO. */
} metadata_open_t;

//
//
//

/** @brief Builder state shared by probe and merge snapshot construction. */
typedef struct metadata_builder {
  arena_t *arena;       /**< Arena that owns the snapshot. */
  ham_metadata_t *meta; /**< Snapshot being filled. */
  stringmap_t *map;     /**< Normalized tag map of @c meta. */
  u64 used;             /**< Charged snapshot payload bytes. */
  u32 tag_values;       /**< Number of tag values retained. */
} metadata_builder_t;

//
//
//

/** @brief Aliases canonicalized in memory before lookup and merge. */
static const metadata_alias_t metadata_aliases[] = {
    {"albumartist", "album_artist"},
    {"tracknumber", "track"},
    {"track_number", "track"},
    {"track_total", "tracktotal"},
    {"totaltracks", "tracktotal"},
    {"discnumber", "disc"},
    {"disc_number", "disc"},
    {"disc_total", "disctotal"},
    {"totaldiscs", "disctotal"},
    {"year", "date"},
    {"original_date", "originaldate"},
    {"originalyear", "originaldate"},
    {"sorttitle", "sort_title"},
    {"sortalbum", "sort_album"},
    {"titlesort", "sort_title"},
    {"albumsort", "sort_album"},
    {"musicbrainz_recording_id", "musicbrainz_trackid"},
    {"musicbrainz_release_id", "musicbrainz_albumid"},
    {"musicbrainz_release_group_id", "musicbrainz_releasegroupid"},
    {"musicbrainz_artist_id", "musicbrainz_artistid"},
    {"musicbrainz_work_id", "musicbrainz_workid"},
};

//
//
//

/** @brief Read encoded bytes from a memory source. */
static i32 metadata_memory_read(void *opaque, u8 *buf, i32 buf_size) {
  metadata_memory_io_t *io = opaque;
  if (!io || !buf || buf_size <= 0)
    return AVERROR(EINVAL);

  if (io->pos >= io->size)
    return AVERROR_EOF;

  u64 remaining = io->size - io->pos;
  u64 want = buf_size;
  if (want > remaining)
    want = remaining;

  memcpy(buf, io->bytes + (size_t)io->pos, (size_t)want);
  io->pos += want;
  return (i32)want;
}

//
//
//

/** @brief Seek a memory source for the metadata prove. */
static i64 metadata_memory_seek(void *opaque, i64 offset, i32 whence) {
  metadata_memory_io_t *io = opaque;
  if (!io)
    return AVERROR(EINVAL);

  i32 mode = whence & ~AVSEEK_FORCE;
  if (mode == AVSEEK_SIZE) {
    if (io->size > (u64)INT64_MAX)
      return AVERROR(EINVAL);

    return (i64)io->size;
  }

  i64 base = 0;
  switch (mode) {
  case SEEK_SET:
    base = 0;
    break;

  case SEEK_CUR:
    base = (i64)io->pos;
    break;

  case SEEK_END:
    if (io->size > (u64)INT64_MAX)
      return AVERROR(EINVAL);

    base = (i64)io->size;
    break;

  default:
    return AVERROR(EINVAL);
  }

  if (offset > 0 && base > INT64_MAX - offset)
    return AVERROR(EINVAL);
  if (offset < 0 && base < INT64_MIN - offset)
    return AVERROR(EINVAL);

  i64 target = base + offset;
  if (target < 0 || (u64)target > io->size)
    return AVERROR(EINVAL);

  io->pos = (u64)target;
  return target;
}

//
//
//

/** @brief Close a probe demuxer and return or release its AVIO buffer. */
static void metadata_open_close(metadata_open_t *open,
                                metadata_scratch_t *scratch) {
  if (!open)
    return;

  if (open->fmt_ctx)
    avformat_close_input(&open->fmt_ctx);

  if (open->avio) {
    if (scratch) {
      if (open->avio->buffer && open->avio->buffer_size > 0) {
        scratch->avio_buffer = open->avio->buffer;
        scratch->avio_buffer_size = open->avio->buffer_size;
        open->avio->buffer = null;
      }
    } else
      av_freep(&open->avio->buffer);

    avio_context_free(&open->avio);
  }

  memset(open, 0, sizeof(*open));
}

//
//
//

/** @brief Open a source with libavformat for metadata probing. */
static b32 metadata_open_source(const ham_source_t *source,
                                metadata_scratch_t *scratch,
                                metadata_open_t *open, ham_error_t *err) {
  memset(open, 0, sizeof(*open));
  switch (source->kind) {
  case HAM_SOURCE_MEMORY:
    open->memory_io.bytes = source->data.memory.bytes;
    open->memory_io.size = source->data.memory.size;

    i32 buffer_size = HAM_AVIO_BUFFER_SIZE;
    u8 *buffer = null;

    // FFmpeg requires an av_malloc buffer for AVIO and may replace or free it.
    if (scratch && scratch->avio_buffer && scratch->avio_buffer_size > 0) {
      buffer = scratch->avio_buffer;
      buffer_size = scratch->avio_buffer_size;

      scratch->avio_buffer = null;
      scratch->avio_buffer_size = 0;
    } else {
      buffer = av_malloc((size_t)buffer_size);
      if (!buffer) {
        ham_error_set(err, "failed to allocate input buffer");
        return false;
      }
    }

    open->avio =
        avio_alloc_context(buffer, buffer_size, 0, &open->memory_io,
                           metadata_memory_read, null, metadata_memory_seek);
    if (!open->avio) {
      av_free(buffer);
      ham_error_set(err, "failed to allocate input context");
      return false;
    }

    open->avio->seekable = AVIO_SEEKABLE_NORMAL;
    open->fmt_ctx = avformat_alloc_context();
    if (!open->fmt_ctx) {
      ham_error_set(err, "failed to allocate demuxer context");
      return false;
    }

    open->fmt_ctx->pb = open->avio;
    open->fmt_ctx->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&open->fmt_ctx, null, null, null) < 0) {
      ham_error_set(err, "failed to open memory source");
      return false;
    }

    break;

  case HAM_SOURCE_PATH:
    if (avformat_open_input(&open->fmt_ctx, source->data.path.path, null,
                            null) < 0) {
      ham_error_set(err, "failed to open source path");
      return false;
    }

    break;

  case HAM_SOURCE_URL:
    open->fmt_ctx = avformat_alloc_context();
    if (!open->fmt_ctx) {
      ham_error_set(err, "failed to allocate demuxer context");
      return false;
    }

    open->fmt_ctx->probesize = HAM_URL_PROBE_BYTES;
    open->fmt_ctx->max_analyze_duration = HAM_URL_ANALYZE_US;

    av_dictionary_t *options = null;
    i32 option_result = 0;
    if (source->data.url.headers)
      option_result =
          av_dict_set(&options, "headers", source->data.url.headers, 0);

    if (option_result >= 0) {
      u64 timeout_us = (u64)source->data.url.timeout_ms * 1000u;
      option_result =
          av_dict_set_int(&options, "rw_timeout", (i64)timeout_us, 0);
    }

    if (option_result < 0) {
      av_dict_free(&options);
      ham_error_set(err, "failed to configure source url options");
      return false;
    }

    i32 opened = avformat_open_input(&open->fmt_ctx, source->data.url.url, null,
                                     &options);
    av_dict_free(&options);
    if (opened < 0) {
      ham_error_set(err, "failed to open source url");
      return false;
    }

    break;

  default:
    ham_error_set(err, "source kind is unknown");
    return false;
  }

  if (avformat_find_stream_info(open->fmt_ctx, null) < 0) {
    ham_error_set(err, "failed to read stream information");
    return false;
  }

  return true;
}

//
//
//

/** @brief Validate UTF-8 bytes for a metadata value. */
static b32 metadata_utf8_valid(const u8 *data, size_t len) {
  if (!data)
    return len == 0;

  size_t i = 0;
  while (i < len) {
    u8 c = data[i++];
    if (c < 0x80u) {
      if (c == 0)
        return false;

      continue;
    }

    u32 cp = 0;
    size_t need = 0;

    u8 min_second = 0x80u;
    u8 max_second = 0xbfu;

    if (c >= 0xc2u && c <= 0xdfu) {
      cp = c & 0x1fu;
      need = 1;
    }

    else if (c >= 0xe0u && c <= 0xefu) {
      cp = c & 0x0fu;
      need = 2;

      if (c == 0xe0u)
        min_second = 0xa0u;
      else if (c == 0xedu)
        max_second = 0x9fu;
    }

    else if (c >= 0xf0u && c <= 0xf4u) {
      cp = c & 0x07u;
      need = 3;

      if (c == 0xf0u)
        min_second = 0x90u;
      else if (c == 0xf4u)
        max_second = 0x8fu;
    } else
      return false;

    if (len - i < need)
      return false;

    if (data[i] < min_second || data[i] > max_second)
      return false;

    cp = (cp << 6) | (u32)(data[i++] & 0x3fu);
    for (size_t j = 1; j < need; j++) {
      u8 next = data[i++];
      if (next < 0x80u || next > 0xbfu)
        return false;

      cp = (cp << 6) | (u32)(next & 0x3fu);
    }

    if (cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu))
      return false;
  }

  return true;
}

//
//
//

/** @brief Charge snapshot bytes against the total cap. */
static b32 metadata_charge(metadata_builder_t *builder, u64 bytes) {
  u64 cap = (u64)HAM_METADATA_SNAPSHOT_MAX;
  if (builder->used > cap || bytes > cap - builder->used) {
    builder->meta->truncated = true;
    return false;
  }

  builder->used += bytes;
  return true;
}

//
//
//

/** @brief Canonicalize a tag header from a byte span. */
static b32 metadata_key_canonical(const u8 *data, size_t len, cstr *out,
                                  size_t cap) {
  if (!data || !out || cap == 0 || len == 0 || len >= HAM_METADATA_KEY_MAX)
    return false;

  cstr lower[HAM_METADATA_KEY_MAX];
  for (size_t i = 0; i < len; i++) {
    u8 c = data[i];
    if (c < 0x20u || c > 0x7eu)
      return false;
    if (c >= 'A' && c <= 'Z')
      c = (u8)(c + ('a' - 'A'));

    lower[i] = (cstr)c;
  }

  lower[len] = '\0';
  const cstr *canonical = lower;
  for (size_t i = 0; i < sizeof(metadata_aliases) / sizeof(metadata_aliases[0]);
       i++)
    if (strcmp(lower, metadata_aliases[i].from) == 0) {
      canonical = metadata_aliases[i].to;
      break;
    }

  size_t out_len = strlen(canonical);
  if (out_len >= cap)
    return false;

  memcpy(out, canonical, out_len + 1u);
  return true;
}

//
//
//

/** @brief Canonicalize a null-terminated tag header. */
static b32 metadata_key_from_cstr(const cstr *key, cstr *out, size_t cap) {
  if (!key)
    return false;

  size_t len = strnlen(key, HAM_METADATA_KEY_MAX);
  if (len >= HAM_METADATA_KEY_MAX)
    return false;

  return metadata_key_canonical((const u8 *)key, len, out, cap);
}

//
//
//

/** @brief Look up canonical values in a tag map. */
static ham_tag_values_t *metadata_map_get(stringmap_t *map, const cstr *key) {
  if (!map || !key)
    return null;

  string key_string = {.base = (u8 *)key, .len = strlen(key)};
  return sm_get(map, &key_string);
}

//
//
//

/** @brief Check whether a tag map contains a canonical header. */
static b32 metadata_map_has(stringmap_t *map, const cstr *key) {
  return metadata_map_get(map, key) != null;
}

//
//
//

/** @brief Return the first value of a canonical header, or null. */
static const cstr *metadata_first_value(stringmap_t *map, const cstr *key) {
  const ham_tag_values_t *values = metadata_map_get(map, key);
  return values && values->count > 0 ? values->values[0] : null;
}

//
//
//

/** @brief Return a header's value list and count, or null when empty. */
static const cstr **metadata_values(stringmap_t *map, const cstr *key,
                                    u32 *count) {
  *count = 0;
  const ham_tag_values_t *values = metadata_map_get(map, key);
  if (!values || values->count == 0)
    return null;
  *count = values->count;
  return values->values;
}

//
//
//

/** @brief Copy a UTF-8 string into the builder arena and charge it. */
static const cstr *metadata_copy_text(metadata_builder_t *builder,
                                      const cstr *text, size_t max_len) {
  if (!text || text[0] == '\0')
    return null;

  size_t len = strnlen(text, max_len);
  if (len == 0 || len >= max_len) {
    builder->meta->truncated = true;
    return null;
  }

  if (!metadata_utf8_valid((const u8 *)text, len)) {
    builder->meta->truncated = true;
    return null;
  }

  if (!metadata_charge(builder, (u64)len + 1u))
    return null;

  u8 *copy = arena_alloc(builder->arena, u8, len + 1u);
  memcpy(copy, text, len);

  copy[len] = 0;
  return (const cstr *)copy;
}

//
//
//

/** @brief Append one UTF-8 value to a normalized header's list. */
static void metadata_add_value(metadata_builder_t *builder, const cstr *key,
                               const u8 *data, size_t len) {
  if (!data || len == 0)
    return;

  if (len >= HAM_METADATA_VALUE_MAX) {
    builder->meta->truncated = true;
    return;
  }

  if (!metadata_utf8_valid(data, len)) {
    builder->meta->truncated = true;
    return;
  }

  if (builder->tag_values >= HAM_METADATA_TAG_MAX) {
    builder->meta->truncated = true;
    return;
  }

  ham_tag_values_t *existing = metadata_map_get(builder->map, key);
  u32 old_count = existing ? existing->count : 0;
  u32 new_count = old_count + 1u;
  u64 array_bytes = (u64)new_count * (u64)sizeof(const cstr *);
  u64 key_bytes = existing ? 0u : (u64)strlen(key) + 1u;
  u64 total = array_bytes + (u64)len + 1u + key_bytes;
  if (!metadata_charge(builder, total))
    return;

  const cstr **values = arena_alloc(builder->arena, const cstr *, new_count);
  if (existing && existing->values)
    for (u32 i = 0; i < old_count; i++)
      values[i] = existing->values[i];

  u8 *copy = arena_alloc(builder->arena, u8, len + 1u);
  memcpy(copy, data, len);
  copy[len] = 0;
  values[new_count - 1u] = (const cstr *)copy;

  if (existing) {
    existing->values = values;
    existing->count = new_count;
  } else {
    ham_tag_values_t created = {
        .values = values,
        .count = new_count,
    };

    string key_string = {.base = (u8 *)key, .len = strlen(key)};
    sm_insert(builder->map, &key_string, &created);
  }

  builder->tag_values++;
}

//
//
//

/** @brief Check whether a canonical header preserves multiple values. */
static b32 metadata_is_multivalue(const cstr *key) {
  return strcmp(key, "artist") == 0 || strcmp(key, "genre") == 0 ||
         strcmp(key, "composer") == 0 || strcmp(key, "lyricist") == 0;
}

//
//
//

/** @brief Add one FFmpeg dictionary entry to the normalized tag map. */
static void metadata_add_ffmpeg_tag(metadata_builder_t *builder,
                                    const cstr *raw_key,
                                    const cstr *raw_value) {
  if (!raw_key || !raw_value)
    return;

  cstr key[HAM_METADATA_KEY_MAX];
  if (!metadata_key_from_cstr(raw_key, key, sizeof(key))) {
    builder->meta->truncated = true;
    return;
  }

  if (metadata_is_multivalue(key)) {
    const cstr *cursor = raw_value;
    while (*cursor) {
      const cstr *start = cursor;
      while (*cursor && *cursor != ';')
        cursor++;

      const cstr *end = cursor;
      while (start < end && (*start == ' ' || *start == '\t'))
        start++;
      while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
        end--;

      if (end > start)
        metadata_add_value(builder, key, (const u8 *)start,
                           (size_t)(end - start));

      if (*cursor == ';')
        cursor++;
    }

    return;
  }

  size_t len = strnlen(raw_value, HAM_METADATA_VALUE_MAX);
  if (len >= HAM_METADATA_VALUE_MAX) {
    builder->meta->truncated = true;
    return;
  }

  metadata_add_value(builder, key, (const u8 *)raw_value, len);
}

//
//
//

/** @brief Add an explicit provider value list to the normalized tag map. */
static void metadata_add_provider_tag(metadata_builder_t *builder,
                                      const u8 *raw_key, size_t raw_key_len,
                                      const cstr **values, u32 count) {
  if (!values || count == 0 || !raw_key)
    return;

  cstr key[HAM_METADATA_KEY_MAX];
  if (!metadata_key_canonical(raw_key, raw_key_len, key, sizeof(key))) {
    builder->meta->truncated = true;
    return;
  }

  for (u32 i = 0; i < count; i++) {
    const cstr *value = values[i];
    if (!value)
      continue;

    size_t len = strnlen(value, HAM_METADATA_VALUE_MAX);
    if (len >= HAM_METADATA_VALUE_MAX) {
      builder->meta->truncated = true;
      continue;
    }

    metadata_add_value(builder, key, (const u8 *)value, len);
  }
}

//
//
//

/** @brief Parse an unsigned integer token from a string position. */
static b32 metadata_parse_number(const cstr *text, size_t *pos, u32 *out) {
  if (!text || !pos || !out)
    return false;

  while (text[*pos] == ' ' || text[*pos] == '\t')
    (*pos)++;

  if (text[*pos] < '0' || text[*pos] > '9')
    return false;

  u64 value = 0;
  while (text[*pos] >= '0' && text[*pos] <= '9') {
    value = value * 10u + (u64)(text[*pos] - '0');
    if (value > UINT32_MAX)
      return false;

    (*pos)++;
  }

  *out = (u32)value;
  return true;
}

//
//
//

/** @brief Parse a whole numeric tag value. */
static b32 metadata_parse_u32(const cstr *text, u32 *out) {
  if (!text)
    return false;

  size_t pos = 0;
  u32 value = 0;
  if (!metadata_parse_number(text, &pos, &value))
    return false;

  while (text[pos] == ' ' || text[pos] == '\t')
    pos++;

  if (text[pos] != '\0')
    return false;

  *out = value;
  return true;
}

//
//
//

/** @brief Parse a track or disc number with optional slash total. */
static void metadata_parse_pair(const ham_tag_values_t *values, u32 *number,
                                u32 *total) {
  *number = 0;
  *total = 0;

  if (!values || values->count == 0 || !values->values[0])
    return;

  const cstr *text = values->values[0];
  size_t pos = 0;
  u32 num = 0;
  if (!metadata_parse_number(text, &pos, &num) || num == 0)
    return;

  *number = num;
  while (text[pos] == ' ' || text[pos] == '\t')
    pos++;

  if (text[pos] == '/') {
    pos++;
    u32 many = 0;

    if (metadata_parse_number(text, &pos, &many) && many > 0)
      *total = many;
  }
}

//
//
//

/** @brief Compare a tag value to one of two ASCII strings case-insensitively.
 */
static b32 metadata_equals_ci(const cstr *text, const cstr *lower) {
  if (!text || !lower)
    return false;

  for (size_t i = 0; text[i] || lower[i]; i++) {
    u8 c = (u8)text[i];
    if (c >= 'A' && c <= 'Z')
      c = (u8)(c + ('a' - 'A'));

    if (c != (u8)lower[i])
      return false;
  }

  return true;
}

//
//
//

/** @brief Derive the normalized known-tag struct from a tag map. */
static void metadata_derive_known(stringmap_t *map,
                                  ham_metadata_known_t *known) {
  *known = (ham_metadata_known_t){0};
  if (!map)
    return;

  known->title = metadata_first_value(map, "title");
  known->sort_title = metadata_first_value(map, "sort_title");
  known->album = metadata_first_value(map, "album");
  known->sort_album = metadata_first_value(map, "sort_album");
  known->album_artist = metadata_first_value(map, "album_artist");
  known->artists = metadata_values(map, "artist", &known->artist_count);
  known->genres = metadata_values(map, "genre", &known->genre_count);
  known->composers = metadata_values(map, "composer", &known->composer_count);
  known->lyricists = metadata_values(map, "lyricist", &known->lyricist_count);

  metadata_parse_pair(metadata_map_get(map, "track"), &known->track_number,
                      &known->track_total);
  const cstr *text = metadata_first_value(map, "tracktotal");
  u32 number = 0;
  if (text && metadata_parse_u32(text, &number) && number > 0)
    known->track_total = number;

  metadata_parse_pair(metadata_map_get(map, "disc"), &known->disc_number,
                      &known->disc_total);
  text = metadata_first_value(map, "disctotal");
  if (text && metadata_parse_u32(text, &number) && number > 0)
    known->disc_total = number;

  known->date = metadata_first_value(map, "date");
  known->original_date = metadata_first_value(map, "originaldate");

  text = metadata_first_value(map, "bpm");
  if (text) {
    cstr *end = null;
    f64 bpm = (f64)strtod(text, &end);
    if (end != text && bpm > 0.0 && bpm <= 1000000.0) {
      while (*end == ' ' || *end == '\t')
        end++;
      if (*end == '\0') {
        known->bpm = bpm;
        known->has_bpm = true;
      }
    }
  }

  text = metadata_first_value(map, "compilation");
  if (text) {
    if (metadata_equals_ci(text, "true") || metadata_equals_ci(text, "yes") ||
        metadata_equals_ci(text, "on")) {
      known->compilation = true;
      known->has_compilation = true;
    } else if (metadata_equals_ci(text, "false") ||
               metadata_equals_ci(text, "no") ||
               metadata_equals_ci(text, "off")) {
      known->compilation = false;
      known->has_compilation = true;
    } else if (metadata_parse_u32(text, &number)) {
      known->compilation = number != 0;
      known->has_compilation = true;
    }
  }

  known->comment = metadata_first_value(map, "comment");
  known->lyrics = metadata_first_value(map, "lyrics");
  known->label = metadata_first_value(map, "label");
  known->copyright = metadata_first_value(map, "copyright");
  known->isrc = metadata_first_value(map, "isrc");
  known->encoder = metadata_first_value(map, "encoder");
  known->grouping = metadata_first_value(map, "grouping");
  known->musicbrainz_recording_id =
      metadata_first_value(map, "musicbrainz_trackid");
  known->musicbrainz_release_id =
      metadata_first_value(map, "musicbrainz_albumid");
  known->musicbrainz_release_group_id =
      metadata_first_value(map, "musicbrainz_releasegroupid");
  known->musicbrainz_artist_id =
      metadata_first_value(map, "musicbrainz_artistid");
  known->musicbrainz_work_id = metadata_first_value(map, "musicbrainz_workid");
}

//
//
//

/** @brief Report whether VOD adaptive streams can seek through their manifest.
 */
static b32 metadata_manifest_seekable(const av_format_context_t *ctx) {
  if (!ctx || !ctx->iformat || !ctx->iformat->name)
    return false;

  if (strcmp(ctx->iformat->name, "hls") != 0 &&
      strcmp(ctx->iformat->name, "dash") != 0)
    return false;

  return ctx->duration != AV_NOPTS_VALUE && ctx->duration > 0;
}

//
//
//

/** @brief Fill technical metadata fields from a demuxer and audio stream. */
static void metadata_fill_technical(metadata_builder_t *builder,
                                    av_format_context_t *ctx,
                                    av_stream_t *stream, u32 sample_rate,
                                    u32 channels) {
  ham_metadata_technical_t *tech = &builder->meta->technical;
  tech->sample_rate = sample_rate;
  tech->channels = channels;

  if (ctx->iformat && ctx->iformat->name)
    tech->container =
        metadata_copy_text(builder, ctx->iformat->name, HAM_METADATA_VALUE_MAX);

  if (stream && stream->codecpar) {
    const cstr *codec_name = avcodec_get_name(stream->codecpar->codec_id);
    if (codec_name)
      tech->codec =
          metadata_copy_text(builder, codec_name, HAM_METADATA_VALUE_MAX);

    u32 bits = 0;
    if (stream->codecpar->bits_per_raw_sample > 0)
      bits = (u32)stream->codecpar->bits_per_raw_sample;
    else if (stream->codecpar->bits_per_coded_sample > 0)
      bits = (u32)stream->codecpar->bits_per_coded_sample;

    tech->bits_per_sample = bits;
    i64 bit_rate = stream->codecpar->bit_rate;
    if (bit_rate <= 0)
      bit_rate = ctx->bit_rate;

    if (bit_rate > 0) {
      if ((u64)bit_rate > (u64)UINT32_MAX)
        tech->bit_rate = UINT32_MAX;
      else
        tech->bit_rate = (u32)bit_rate;
    }

    if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0) {
      i64 frames = av_rescale_q(stream->duration, stream->time_base,
                                (AVRational){1, (i32)sample_rate});
      if (frames > 0) {
        tech->duration_frames = (u64)frames;
        tech->has_duration = true;
      }
    }
  }

  if (!tech->has_duration && ctx->duration != AV_NOPTS_VALUE &&
      ctx->duration > 0) {
    i64 frames = av_rescale_q(ctx->duration, (AVRational){1, AV_TIME_BASE},
                              (AVRational){1, (i32)sample_rate});
    if (frames > 0) {
      tech->duration_frames = (u64)frames;
      tech->has_duration = true;
    }
  }

  tech->seekable =
      (ctx->pb && (ctx->pb->seekable & AVIO_SEEKABLE_NORMAL) != 0) ||
      metadata_manifest_seekable(ctx);
}

//
//
//

/** @brief Map an FFmpeg attached-picture label to a standard type. */
static ham_artwork_type_t metadata_artwork_type(const cstr *label) {
  if (!label)
    return HAM_ARTWORK_OTHER;

  if (metadata_equals_ci(label, "cover (front)") ||
      metadata_equals_ci(label, "front cover"))
    return HAM_ARTWORK_FRONT_COVER;

  if (metadata_equals_ci(label, "cover (back)") ||
      metadata_equals_ci(label, "back cover"))
    return HAM_ARTWORK_BACK_COVER;

  if (metadata_equals_ci(label, "leaflet page"))
    return HAM_ARTWORK_LEAFLET;

  if (metadata_equals_ci(label, "media (e.g. label side of cd)"))
    return HAM_ARTWORK_MEDIA;

  if (metadata_equals_ci(label, "lead artist/lead performer/soloist"))
    return HAM_ARTWORK_LEAD_ARTIST;

  if (metadata_equals_ci(label, "artist/performer"))
    return HAM_ARTWORK_ARTIST;

  if (metadata_equals_ci(label, "conductor"))
    return HAM_ARTWORK_CONDUCTOR;

  if (metadata_equals_ci(label, "band/orchestra"))
    return HAM_ARTWORK_BAND;

  if (metadata_equals_ci(label, "composer"))
    return HAM_ARTWORK_COMPOSER;

  if (metadata_equals_ci(label, "lyricist/text writer"))
    return HAM_ARTWORK_LYRICIST;

  if (metadata_equals_ci(label, "recording location"))
    return HAM_ARTWORK_RECORDING_LOCATION;

  if (metadata_equals_ci(label, "during recording"))
    return HAM_ARTWORK_DURING_RECORDING;

  if (metadata_equals_ci(label, "during performance"))
    return HAM_ARTWORK_DURING_PERFORMANCE;

  if (metadata_equals_ci(label, "movie/video screen capture"))
    return HAM_ARTWORK_SCREEN_CAPTURE;

  if (metadata_equals_ci(label, "a bright coloured fish"))
    return HAM_ARTWORK_BRIGHT_FISH;

  if (metadata_equals_ci(label, "illustration"))
    return HAM_ARTWORK_ILLUSTRATION;

  if (metadata_equals_ci(label, "band/artist logotype"))
    return HAM_ARTWORK_BAND_LOGO;

  if (metadata_equals_ci(label, "publisher/studio logotype"))
    return HAM_ARTWORK_PUBLISHER_LOGO;

  if (metadata_equals_ci(label, "32x32 pixels 'file icon' (png only)"))
    return HAM_ARTWORK_ICON_32;

  if (metadata_equals_ci(label, "other file icon"))
    return HAM_ARTWORK_ICON_OTHER;

  return HAM_ARTWORK_OTHER;
}

//
//
//

/** @brief Return a static MIME hint for an attached-picture codec. */
static const cstr *metadata_artwork_mime(enum AVCodecID codec_id) {
  switch (codec_id) {
  case AV_CODEC_ID_MJPEG:
    return "image/jpeg";

  case AV_CODEC_ID_PNG:
    return "image/png";

  case AV_CODEC_ID_BMP:
    return "image/bmp";

  case AV_CODEC_ID_GIF:
    return "image/gif";

  case AV_CODEC_ID_WEBP:
    return "image/webp";

  case AV_CODEC_ID_TIFF:
    return "image/tiff";

  default:
    return null;
  }
}

//
//
//

/** @brief Collect attached pictures from all streams into the snapshot. */
static void metadata_collect_artwork(metadata_builder_t *builder,
                                     av_format_context_t *ctx) {
  ham_metadata_t *meta = builder->meta;

  for (u32 i = 0; i < ctx->nb_streams; i++) {
    av_stream_t *stream = ctx->streams[i];
    if (!stream || !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC))
      continue;

    av_packet_t *picture = &stream->attached_pic;
    if (!picture->data || picture->size <= 0) {
      meta->truncated = true;
      continue;
    }

    if (meta->artwork_count >= HAM_METADATA_ARTWORK_MAX) {
      meta->truncated = true;
      break;
    }

    if (!meta->artwork) {
      u64 array_bytes =
          (u64)HAM_METADATA_ARTWORK_MAX * sizeof(ham_metadata_artwork_t);
      if (!metadata_charge(builder, array_bytes))
        break;

      meta->artwork = arena_alloc_zeroed(builder->arena, ham_metadata_artwork_t,
                                         HAM_METADATA_ARTWORK_MAX);
    }

    u64 size = (u64)picture->size;
    if (!metadata_charge(builder, size))
      break;

    u8 *bytes = arena_alloc(builder->arena, u8, size);
    memcpy(bytes, picture->data, (size_t)size);

    const av_dictionary_entry_t *title =
        stream->metadata ? av_dict_get(stream->metadata, "title", null, 0)
                         : null;
    const av_dictionary_entry_t *type_label =
        stream->metadata ? av_dict_get(stream->metadata, "comment", null, 0)
                         : null;

    ham_metadata_artwork_t *entry = &meta->artwork[meta->artwork_count];
    entry->bytes = bytes;
    entry->size = size;
    entry->index = meta->artwork_count;
    entry->type = metadata_artwork_type(type_label ? type_label->value : null);

    if (title && title->value)
      entry->description =
          metadata_copy_text(builder, title->value, HAM_METADATA_VALUE_MAX);

    const cstr *mime_base =
        stream->codecpar ? metadata_artwork_mime(stream->codecpar->codec_id)
                         : null;
    if (mime_base)
      entry->mime =
          metadata_copy_text(builder, mime_base, HAM_METADATA_VALUE_MAX);

    meta->artwork_count++;
  }
}

//
//
//

/** @brief Validate and probe one source into an arena snapshot. */
static b32 metadata_probe_one(arena_t *arena, const ham_source_t *source,
                              metadata_scratch_t *scratch, ham_metadata_t *out,
                              ham_error_t *err) {
  ham_error_clear(err);
  *out = (ham_metadata_t){0};

  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (!source) {
    ham_error_set(err, "source is null");
    return false;
  }

  if (source->kind == HAM_SOURCE_MEMORY) {
    if (!source->data.memory.bytes || source->data.memory.size == 0) {
      ham_error_set(err, "memory source is invalid");
      return false;
    }
  } else if (source->kind == HAM_SOURCE_PATH) {
    if (!source->data.path.path || source->data.path.path[0] == '\0') {
      ham_error_set(err, "source path is invalid");
      return false;
    }
  } else if (source->kind == HAM_SOURCE_URL) {
    if (!source->data.url.url || source->data.url.url[0] == '\0' ||
        source->data.url.timeout_ms == 0) {
      ham_error_set(err, "source url is invalid");
      return false;
    }

    if (source->data.url.headers && source->data.url.headers[0] == '\0') {
      ham_error_set(err, "source headers are invalid");
      return false;
    }
  } else {
    ham_error_set(err, "source kind is unknown");
    return false;
  }

  metadata_open_t open = {0};
  if (!metadata_open_source(source, scratch, &open, err)) {
    metadata_open_close(&open, scratch);
    return false;
  }

  i32 stream_index =
      av_find_best_stream(open.fmt_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, null, 0);
  if (stream_index < 0) {
    ham_error_set(err, "no audio stream found");
    metadata_open_close(&open, scratch);
    return false;
  }

  av_stream_t *stream = open.fmt_ctx->streams[stream_index];
  if (!stream || !stream->codecpar) {
    ham_error_set(err, "audio stream is invalid");
    metadata_open_close(&open, scratch);
    return false;
  }

  i32 sample_rate = stream->codecpar->sample_rate;
  i32 channels = stream->codecpar->ch_layout.nb_channels;
  if (channels <= 0 || channels > (i32)HAM_MAX_CHANNELS) {
    ham_error_set(err, "invalid audio channel count");
    metadata_open_close(&open, scratch);
    return false;
  }

  if (sample_rate <= 0 || sample_rate > (i32)HAM_MAX_SAMPLE_RATE) {
    ham_error_set(err, "invalid audio sample rate");
    metadata_open_close(&open, scratch);
    return false;
  }

  ham_metadata_capture(open.fmt_ctx, (u32)stream_index, (u32)sample_rate,
                       (u32)channels, arena, out);
  metadata_open_close(&open, scratch);
  return true;
}

//
//
//

/** @brief Merge callback appending one provider map entry. */
static b32 metadata_merge_provider_cb(const stringmap_entry_t *entry,
                                      void *userdata) {
  metadata_builder_t *builder = userdata;
  if (!entry || !entry->key || !entry->value)
    return true;

  const ham_tag_values_t *values = entry->value;
  metadata_add_provider_tag(builder, entry->key->base, entry->key->len,
                            values->values, values->count);
  return true;
}

//
//
//

/** @brief Merge callback copying a base map entry unless overridden. */
static b32 metadata_merge_base_cb(const stringmap_entry_t *entry,
                                  void *userdata) {
  metadata_builder_t *builder = userdata;
  if (!entry || !entry->key || !entry->value)
    return true;

  cstr key[HAM_METADATA_KEY_MAX];
  if (!metadata_key_canonical(entry->key->base, entry->key->len, key,
                              sizeof(key))) {
    builder->meta->truncated = true;
    return true;
  }

  if (metadata_map_has(builder->map, key))
    return true;

  const ham_tag_values_t *values = entry->value;
  for (u32 i = 0; i < values->count; i++) {
    const cstr *value = values->values[i];
    if (!value)
      continue;

    size_t len = strnlen(value, HAM_METADATA_VALUE_MAX);
    if (len >= HAM_METADATA_VALUE_MAX) {
      builder->meta->truncated = true;
      continue;
    }

    metadata_add_value(builder, key, (const u8 *)value, len);
  }

  return true;
}

//
//
//

/** @brief Replace one header's values in the builder tag map. */
static void metadata_replace_values(metadata_builder_t *builder,
                                    const cstr *key, const cstr *const *source,
                                    u32 count) {
  if (!builder || !key || !source || count == 0)
    return;

  if (count > HAM_METADATA_TAG_MAX) {
    builder->meta->truncated = true;
    count = HAM_METADATA_TAG_MAX;
  }

  ham_tag_values_t *existing = metadata_map_get(builder->map, key);
  u32 old_count = existing ? existing->count : 0;
  u32 available = builder->tag_values >= old_count
                      ? HAM_METADATA_TAG_MAX - (builder->tag_values - old_count)
                      : HAM_METADATA_TAG_MAX;

  u64 key_bytes = existing ? 0u : (u64)strlen(key) + 1u;
  u64 array_bytes = (u64)count * sizeof(const cstr *);
  if (!metadata_charge(builder, key_bytes + array_bytes))
    return;

  const cstr **copies = arena_alloc(builder->arena, const cstr *, count);
  u32 kept = 0;
  for (u32 i = 0; i < count; i++) {
    const cstr *text = source[i];
    if (!text || text[0] == '\0')
      continue;

    size_t len = strnlen(text, HAM_METADATA_VALUE_MAX);
    if (len >= HAM_METADATA_VALUE_MAX ||
        !metadata_utf8_valid((const u8 *)text, len)) {
      builder->meta->truncated = true;
      continue;
    }

    if (kept >= available) {
      builder->meta->truncated = true;
      break;
    }

    if (!metadata_charge(builder, (u64)len + 1u))
      break;

    u8 *copy = arena_alloc(builder->arena, u8, len + 1u);
    memcpy(copy, text, len);
    copy[len] = 0;
    copies[kept++] = (const cstr *)copy;
  }

  if (kept == 0)
    return;

  ham_tag_values_t updated = {
      .values = copies,
      .count = kept,
  };

  string key_string = {.base = (u8 *)key, .len = strlen(key)};
  sm_insert(builder->map, &key_string, &updated);
  builder->tag_values = builder->tag_values - old_count + kept;
}

//
//
//

/** @brief Replace one scalar text header from a provider known field. */
static void metadata_sync_text(metadata_builder_t *builder, const cstr *key,
                               const cstr *text) {
  if (!text || text[0] == '\0')
    return;

  const cstr *values[] = {text};
  metadata_replace_values(builder, key, values, 1u);
}

//
//
//

/** @brief Replace one list header from a provider known list. */
static void metadata_sync_list(metadata_builder_t *builder, const cstr *key,
                               const cstr **values, u32 count) {
  if (!values || count == 0)
    return;

  metadata_replace_values(builder, key, values, count);
}

//
//
//

/** @brief Format and replace one numeric header from a provider known field. */
static void metadata_sync_u32(metadata_builder_t *builder, const cstr *key,
                              u32 value) {
  cstr text[32];
  i32 len = snprintf(text, sizeof(text), "%u", value);
  if (len <= 0 || (size_t)len >= sizeof(text))
    return;

  const cstr *values[] = {text};
  metadata_replace_values(builder, key, values, 1u);
}

//
//
//

/** @brief Fold provider track/disc pair overrides into canonical headers. */
static void metadata_sync_pair(metadata_builder_t *builder, const cstr *key,
                               const cstr *total_key, u32 number, u32 total,
                               u32 fallback_total) {
  if (number != 0) {
    u32 effective_total = total != 0 ? total : fallback_total;
    cstr text[64];
    i32 len = 0;
    if (effective_total != 0)
      len = snprintf(text, sizeof(text), "%u/%u", number, effective_total);
    else
      len = snprintf(text, sizeof(text), "%u", number);

    if (len > 0 && (size_t)len < sizeof(text)) {
      const cstr *values[] = {text};
      metadata_replace_values(builder, key, values, 1u);
    }
  }

  if (total != 0)
    metadata_sync_u32(builder, total_key, total);
}

//
//
//

/** @brief Fold provider typed known fields into canonical tag headers. */
static void metadata_sync_provider_known(metadata_builder_t *builder,
                                         const ham_metadata_t *base,
                                         const ham_metadata_t *provider) {
  const ham_metadata_known_t *src = &provider->known;

  metadata_sync_text(builder, "title", src->title);
  metadata_sync_text(builder, "sort_title", src->sort_title);
  metadata_sync_text(builder, "album", src->album);
  metadata_sync_text(builder, "sort_album", src->sort_album);
  metadata_sync_text(builder, "album_artist", src->album_artist);
  metadata_sync_list(builder, "artist", src->artists, src->artist_count);
  metadata_sync_list(builder, "genre", src->genres, src->genre_count);
  metadata_sync_list(builder, "composer", src->composers, src->composer_count);
  metadata_sync_list(builder, "lyricist", src->lyricists, src->lyricist_count);
  metadata_sync_pair(builder, "track", "tracktotal", src->track_number,
                     src->track_total, base->known.track_total);
  metadata_sync_pair(builder, "disc", "disctotal", src->disc_number,
                     src->disc_total, base->known.disc_total);
  metadata_sync_text(builder, "date", src->date);
  metadata_sync_text(builder, "originaldate", src->original_date);
  if (src->has_bpm && src->bpm > 0.0 && src->bpm <= 1000000.0) {
    cstr text[64];
    i32 len = snprintf(text, sizeof(text), "%.17g", src->bpm);
    if (len > 0 && (size_t)len < sizeof(text)) {
      const cstr *values[] = {text};
      metadata_replace_values(builder, "bpm", values, 1u);
    }
  }

  if (src->has_compilation) {
    const cstr *values[] = {src->compilation ? "1" : "0"};
    metadata_replace_values(builder, "compilation", values, 1u);
  }

  metadata_sync_text(builder, "comment", src->comment);
  metadata_sync_text(builder, "lyrics", src->lyrics);
  metadata_sync_text(builder, "label", src->label);
  metadata_sync_text(builder, "copyright", src->copyright);
  metadata_sync_text(builder, "isrc", src->isrc);
  metadata_sync_text(builder, "encoder", src->encoder);
  metadata_sync_text(builder, "grouping", src->grouping);
  metadata_sync_text(builder, "musicbrainz_trackid",
                     src->musicbrainz_recording_id);
  metadata_sync_text(builder, "musicbrainz_albumid",
                     src->musicbrainz_release_id);
  metadata_sync_text(builder, "musicbrainz_releasegroupid",
                     src->musicbrainz_release_group_id);
  metadata_sync_text(builder, "musicbrainz_artistid",
                     src->musicbrainz_artist_id);
  metadata_sync_text(builder, "musicbrainz_workid", src->musicbrainz_work_id);
}

//
//
//

/** @brief Overlay provider technical fields onto base technical fields. */
static void metadata_overlay_technical(metadata_builder_t *builder,
                                       const ham_metadata_technical_t *base,
                                       const ham_metadata_technical_t *provider,
                                       ham_metadata_technical_t *dest) {
  *dest = (ham_metadata_technical_t){0};
  dest->codec =
      metadata_copy_text(builder, base->codec, HAM_METADATA_VALUE_MAX);
  dest->container =
      metadata_copy_text(builder, base->container, HAM_METADATA_VALUE_MAX);
  dest->sample_rate = base->sample_rate;
  dest->channels = base->channels;
  dest->bits_per_sample = base->bits_per_sample;
  dest->bit_rate = base->bit_rate;
  dest->duration_frames = base->duration_frames;
  dest->has_duration = base->has_duration;
  dest->seekable = base->seekable;

  if (provider->codec && provider->codec[0] != '\0') {
    const cstr *copy =
        metadata_copy_text(builder, provider->codec, HAM_METADATA_VALUE_MAX);
    if (copy)
      dest->codec = copy;
  }

  if (provider->container && provider->container[0] != '\0') {
    const cstr *copy = metadata_copy_text(builder, provider->container,
                                          HAM_METADATA_VALUE_MAX);
    if (copy)
      dest->container = copy;
  }

  if (provider->sample_rate != 0) {
    if (provider->sample_rate <= HAM_MAX_SAMPLE_RATE)
      dest->sample_rate = provider->sample_rate;
    else
      builder->meta->truncated = true;
  }

  if (provider->channels != 0) {
    if (provider->channels <= HAM_MAX_CHANNELS)
      dest->channels = provider->channels;
    else
      builder->meta->truncated = true;
  }

  if (provider->bits_per_sample != 0)
    dest->bits_per_sample = provider->bits_per_sample;
  if (provider->bit_rate != 0)
    dest->bit_rate = provider->bit_rate;
  if (provider->duration_frames != 0)
    dest->duration_frames = provider->duration_frames;
  if (provider->has_duration)
    dest->has_duration = true;
  if (provider->seekable)
    dest->seekable = true;
}

//
//
//

/** @brief Append one artwork entry to a merged snapshot. */
static void metadata_merge_artwork(metadata_builder_t *builder,
                                   const ham_metadata_artwork_t *source) {
  ham_metadata_t *meta = builder->meta;
  if (!source || !source->bytes || source->size == 0) {
    meta->truncated = true;
    return;
  }

  if (meta->artwork_count >= HAM_METADATA_ARTWORK_MAX) {
    meta->truncated = true;
    return;
  }

  if (!meta->artwork) {
    u64 array_bytes =
        (u64)HAM_METADATA_ARTWORK_MAX * sizeof(ham_metadata_artwork_t);
    if (!metadata_charge(builder, array_bytes))
      return;

    meta->artwork = arena_alloc_zeroed(builder->arena, ham_metadata_artwork_t,
                                       HAM_METADATA_ARTWORK_MAX);
  }

  if (!metadata_charge(builder, source->size))
    return;

  u8 *bytes = arena_alloc(builder->arena, u8, source->size);
  memcpy(bytes, source->bytes, (size_t)source->size);

  ham_metadata_artwork_t *dest = &meta->artwork[meta->artwork_count];
  dest->bytes = bytes;
  dest->size = source->size;
  dest->type = source->type;
  dest->index = meta->artwork_count;
  if (source->description)
    dest->description = metadata_copy_text(builder, source->description,
                                           HAM_METADATA_VALUE_MAX);
  if (source->mime)
    dest->mime =
        metadata_copy_text(builder, source->mime, HAM_METADATA_VALUE_MAX);

  meta->artwork_count++;
}

//
//
//

void ham_metadata_capture(av_format_context_t *ctx, u32 audio_stream,
                          u32 sample_rate, u32 channels, arena_t *arena,
                          ham_metadata_t *out) {
  if (!out)
    return;

  *out = (ham_metadata_t){0};
  if (!ctx || !arena)
    return;

  out->tags = sm_new(arena, 0);
  metadata_builder_t builder = {
      .arena = arena,
      .meta = out,
      .map = out->tags,
      .used = 0,
      .tag_values = 0,
  };

  av_stream_t *stream =
      audio_stream < ctx->nb_streams ? ctx->streams[audio_stream] : null;
  metadata_fill_technical(&builder, ctx, stream, sample_rate, channels);

  const av_dictionary_entry_t *entry = null;
  if (ctx->metadata) {
    while ((entry = av_dict_iterate(ctx->metadata, entry)) != null)
      metadata_add_ffmpeg_tag(&builder, entry->key, entry->value);
  }

  if (stream && stream->metadata) {
    entry = null;
    while ((entry = av_dict_iterate(stream->metadata, entry)) != null)
      metadata_add_ffmpeg_tag(&builder, entry->key, entry->value);
  }

  metadata_collect_artwork(&builder, ctx);
  metadata_derive_known(out->tags, &out->known);
}

b32 ham_metadata_probe(arena_t *arena, const ham_source_t *source,
                       ham_metadata_t *out, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "metadata output is null");
    return false;
  }

  *out = (ham_metadata_t){0};
  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (!source) {
    ham_error_set(err, "source is null");
    return false;
  }

  return metadata_probe_one(arena, source, null, out, err);
}

b32 ham_metadata_probe_batch(arena_t *arena, const ham_source_t *sources,
                             u32 count, ham_metadata_result_t *results,
                             ham_error_t *err) {
  ham_error_clear(err);

  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }

  if (count > 0 && !sources) {
    ham_error_set(err, "source array is null");
    return false;
  }

  if (count > 0 && !results) {
    ham_error_set(err, "result array is null");
    return false;
  }

  metadata_scratch_t scratch = {0};
  for (u32 i = 0; i < count; i++) {
    results[i].ok = false;
    results[i].metadata = (ham_metadata_t){0};
    results[i].error = (ham_error_t){0};
    results[i].ok = metadata_probe_one(arena, &sources[i], &scratch,
                                       &results[i].metadata, &results[i].error);
  }

  av_free(scratch.avio_buffer);
  return true;
}

const ham_tag_values_t *ham_metadata_tag(const ham_metadata_t *metadata,
                                         const cstr *key) {
  if (!metadata || !metadata->tags || !key)
    return null;

  cstr canonical[HAM_METADATA_KEY_MAX];
  if (!metadata_key_from_cstr(key, canonical, sizeof(canonical)))
    return null;

  return metadata_map_get(metadata->tags, canonical);
}

b32 ham_metadata_merge(arena_t *arena, const ham_metadata_t *base,
                       const ham_metadata_t *provider, ham_metadata_t *out,
                       ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "metadata output is null");
    return false;
  }

  *out = (ham_metadata_t){0};
  if (!arena) {
    ham_error_set(err, "arena is null");
    return false;
  }
  if (!base) {
    ham_error_set(err, "base metadata is null");
    return false;
  }
  if (!provider) {
    ham_error_set(err, "provider metadata is null");
    return false;
  }
  if (out == base || out == provider) {
    ham_error_set(err, "merge output aliases an input");
    return false;
  }

  out->tags = sm_new(arena, 0);
  metadata_builder_t builder = {
      .arena = arena,
      .meta = out,
      .map = out->tags,
      .used = 0,
      .tag_values = 0,
  };
  out->truncated = base->truncated || provider->truncated;

  if (provider->tags)
    sm_foreach(provider->tags, metadata_merge_provider_cb, &builder);
  metadata_sync_provider_known(&builder, base, provider);
  if (base->tags)
    sm_foreach(base->tags, metadata_merge_base_cb, &builder);

  metadata_derive_known(out->tags, &out->known);
  metadata_overlay_technical(&builder, &base->technical, &provider->technical,
                             &out->technical);

  if (base->artwork) {
    for (u32 i = 0; i < base->artwork_count; i++)
      metadata_merge_artwork(&builder, &base->artwork[i]);
  }
  if (provider->artwork) {
    for (u32 i = 0; i < provider->artwork_count; i++)
      metadata_merge_artwork(&builder, &provider->artwork[i]);
  }

  return true;
}
