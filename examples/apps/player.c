/***********************************/

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <htils/arena.h>
#include <htils/basictypes.h>
#include <htils/darray.h>
#include <htils/math.h>
#include <htils/path.h>
#include <htils/string.h>
#include <htils/thread.h>

#include <cheese.h>
#include <mozzarella.h>

#include "player.h"

/***********************************/

#define PLAYER_ART_SIZE 512
#define PLAYER_ART_SOURCE_MAX 4096u
#define PLAYER_TWO_PI 6.2831853f
#define PLAYER_MARGIN 32.0f
#define PLAYER_COLUMN_W 320.0f
#define PLAYER_COLUMN_GAP 40.0f
#define PLAYER_COVER_SIZE 296.0f
#define PLAYER_ROW_H 44.0f
#define PLAYER_CELL_PAD 8.0f
#define PLAYER_TRANSPORT 52.0f
#define PLAYER_RTL_WEIGHT 500.0f

/** @brief The transport glyph a button draws. */
typedef enum {
  PLAYER_ICON_PREV,
  PLAYER_ICON_PLAY,
  PLAYER_ICON_PAUSE,
  PLAYER_ICON_STOP,
  PLAYER_ICON_NEXT,
} player_icon_t;

//
//
//

/**
 * @brief Mix a 32-bit value into a well-spread hash.
 * @details The cover art's only randomness, so a track's art is identical on
 * every run and the golden scenes stay stable.
 *
 * @param x The value to mix.
 *
 * @return The mixed value.
 */
static u32 player_mix(u32 x) {
  x ^= x >> 16;
  x *= 0x7FEB352Du;
  x ^= x >> 15;
  x *= 0x846CA68Bu;
  x ^= x >> 16;
  return x;
}

//
//
//

/**
 * @brief Fill an RGBA8 buffer with deterministic procedural cover art.
 * @details A diagonal two-colour wash, a radial highlight, and per-pixel grain,
 * all derived from @p seed. There is no decoder and no image file.
 *
 * @param out The destination buffer, @c size * @c size * 4 bytes.
 * @param size The square edge length in pixels.
 * @param seed The catalogue entry's seed.
 */
static void player_make_art(u8 *out, u32 size, u32 seed) {
  u32 a = player_mix(seed);
  u32 b = player_mix(seed ^ 0x9E3779B9u);
  u8 from[3] = {(u8)(40 + a % 160), (u8)(30 + (a >> 8) % 140),
                (u8)(60 + (a >> 16) % 160)};
  u8 to[3] = {(u8)(60 + b % 195), (u8)(60 + (b >> 8) % 195),
              (u8)(60 + (b >> 16) % 195)};

  for (u32 y = 0; y < size; y++) {
    for (u32 x = 0; x < size; x++) {
      f32 t = ((f32)x + (f32)y) / (2.0f * (f32)size);
      f32 nx = ((f32)x / (f32)size) - 0.5f;
      f32 ny = ((f32)y / (f32)size) - 0.5f;
      f32 glow = 1.0f - (nx * nx + ny * ny) * 1.6f;
      glow = htils_max(0.0f, glow);

      u32 noise = player_mix(seed ^ (x * 0x9E3779B1u) ^ (y * 0x85EBCA77u));
      f32 grain = ((f32)(noise & 0xFFu) - 128.0f) * 0.09f;
      u8 *px = out + ((u64)y * size + x) * 4;

      for (u32 c = 0; c < 3; c++) {
        f32 v = (f32)from[c] + ((f32)to[c] - (f32)from[c]) * t;
        v = v * (0.55f + 0.65f * glow) + grain;
        v = f32_clamp(v, 0.0f, 255.0f);
        px[c] = (u8)v;
      }

      px[3] = 255;
    }
  }
}

//
//
//

/**
 * @brief Clamp one normalized colour channel to a byte.
 *
 * @param v The channel value in 0..255.
 *
 * @return The rounded, clamped byte.
 */
static u8 player_art_byte(f32 v) {
  if (v <= 0.0f)
    return 0;
  if (v >= 255.0f)
    return 255;
  return (u8)(v + 0.5f);
}

//
//
//

/**
 * @brief Bilinearly resize decoded artwork into the fixed cover texture size.
 *
 * @param out The destination RGBA8 buffer, @c size * @c size * 4 bytes.
 * @param size The destination edge length in pixels.
 * @param image The decoded source image.
 */
static void player_resize_art(u8 *out, u32 size,
                              const mozzarella_image_t *image) {
  for (u32 y = 0; y < size; y++) {
    f32 sy = ((f32)y + 0.5f) * (f32)image->height / (f32)size - 0.5f;
    i32 y0 = (i32)floorf(sy);
    f32 fy = sy - (f32)y0;
    i32 y1 = y0 + 1;
    if (y0 < 0)
      y0 = 0;
    if (y1 < 0)
      y1 = 0;
    if (y0 >= (i32)image->height)
      y0 = (i32)image->height - 1;
    if (y1 >= (i32)image->height)
      y1 = (i32)image->height - 1;

    for (u32 x = 0; x < size; x++) {
      f32 sx = ((f32)x + 0.5f) * (f32)image->width / (f32)size - 0.5f;
      i32 x0 = (i32)floorf(sx);
      f32 fx = sx - (f32)x0;
      i32 x1 = x0 + 1;
      if (x0 < 0)
        x0 = 0;
      if (x1 < 0)
        x1 = 0;
      if (x0 >= (i32)image->width)
        x0 = (i32)image->width - 1;
      if (x1 >= (i32)image->width)
        x1 = (i32)image->width - 1;

      const u8 *p00 =
          image->pixels + ((u64)(u32)y0 * image->width + (u32)x0) * 4;
      const u8 *p10 =
          image->pixels + ((u64)(u32)y0 * image->width + (u32)x1) * 4;
      const u8 *p01 =
          image->pixels + ((u64)(u32)y1 * image->width + (u32)x0) * 4;
      const u8 *p11 =
          image->pixels + ((u64)(u32)y1 * image->width + (u32)x1) * 4;
      u8 *dest = out + ((u64)y * size + x) * 4;

      for (u32 c = 0; c < 4; c++) {
        f32 top = (f32)p00[c] + ((f32)p10[c] - (f32)p00[c]) * fx;
        f32 bottom = (f32)p01[c] + ((f32)p11[c] - (f32)p01[c]) * fx;
        dest[c] = player_art_byte(top + (bottom - top) * fy);
      }
    }
  }
}

//
//
//

/**
 * @brief Choose the artwork entry to show for a track.
 * @details Prefers a front cover and falls back to the first non-empty
 * attached picture.
 *
 * @param meta The probed metadata snapshot.
 *
 * @return The chosen artwork entry, or null when none is usable.
 */
static const ham_metadata_artwork_t *
player_pick_artwork(const ham_metadata_t *meta) {
  const ham_metadata_artwork_t *fallback = null;
  for (u32 i = 0; i < meta->artwork_count; i++) {
    const ham_metadata_artwork_t *entry = &meta->artwork[i];
    if (!entry->bytes || entry->size == 0)
      continue;
    if (entry->type == HAM_ARTWORK_FRONT_COVER)
      return entry;
    if (!fallback)
      fallback = entry;
  }

  return fallback;
}

//
//
//

/**
 * @brief Build a track's cover into a fixed-size RGBA8 buffer.
 * @details Probes the track in @p arena, decodes embedded artwork through
 * mozzarella when present and valid, and falls back to the deterministic
 * generated cover otherwise.
 *
 * @param arena The scratch arena for metadata and decoded pixels.
 * @param p The player state.
 * @param track The track id to build art for.
 * @param out The destination buffer, @c PLAYER_ART_SIZE squared, times 4.
 */
static void player_art_build(arena_t *arena, example_player_t *p, u32 track,
                             u8 *out) {
  const player_track_t *t = &p->tracks[track];
  mozzarella_image_t image = {0};
  if (t->artwork_count > 0) {
    ham_source_t source;
    ham_error_t err = {0};

    if (ham_source_init_path(&source, string_to_cstr(t->path), &err)) {
      ham_metadata_t meta = {0};
      if (ham_metadata_probe(arena, &source, &meta, &err)) {
        const ham_metadata_artwork_t *art = player_pick_artwork(&meta);
        if (art) {
          mozzarella_metadata_t info = {0};
          string image_err = {0};
          /* shortcut: covers above 4096 px fall back to generated art; lift
           * this when a real library needs larger embedded covers. */
          if (mozzarella_probe(art->bytes, art->size, &info, &image_err) &&
              info.width > 0 && info.height > 0 &&
              info.width <= PLAYER_ART_SOURCE_MAX &&
              info.height <= PLAYER_ART_SOURCE_MAX)
            (void)mozzarella_decode(arena, art->bytes, art->size, &image,
                                    &image_err);
        }
      }
    }
  }

  if (image.pixels)
    player_resize_art(out, PLAYER_ART_SIZE, &image);
  else
    player_make_art(out, PLAYER_ART_SIZE, t->seed);
}

//
//
//

/**
 * @brief Decode cover art off the frame thread.
 * @details Waits for the latest requested track, builds its 512 px RGBA cover
 * in a private arena, and publishes the pixels until the frame thread consumes
 * them. Stale requests are skipped instead of decoded twice.
 *
 * @param arg The player state.
 */
static void player_art_worker(void *arg) {
  example_player_t *p = (example_player_t *)arg;
  arena_t *arena = arena_new(MiB(128), MiB(1));
  if (!arena)
    return;

  for (;;) {
    htils_mutex_lock(&p->art_mutex);
    while (!p->art_stop &&
           (p->art_request_seq == p->art_handled_seq || p->art_result_ready))
      htils_cond_wait(&p->art_cond, &p->art_mutex);
    if (p->art_stop) {
      htils_mutex_unlock(&p->art_mutex);
      break;
    }
    u32 seq = p->art_request_seq;
    u32 track = p->art_request_track;
    htils_mutex_unlock(&p->art_mutex);

    arena_clear(arena);
    u8 *pixels = arena_alloc(arena, u8, PLAYER_ART_SIZE * PLAYER_ART_SIZE * 4);
    if (pixels && track < p->track_count)
      player_art_build(arena, p, track, pixels);

    htils_mutex_lock(&p->art_mutex);
    p->art_handled_seq = seq;
    b32 published = pixels && seq == p->art_request_seq && !p->art_stop;
    if (published) {
      p->art_result_track = track;
      p->art_result_pixels = pixels;
      p->art_result_ready = true;
    }

    htils_mutex_unlock(&p->art_mutex);
    if (published)
      cheese_request_frame(p->cheese);
  }

  arena_free(arena);
}

//
//
//

/**
 * @brief Upload the current track's cover when it changed.
 * @details Requests artwork from the background worker instead of decoding on
 * the frame thread, consumes a ready cover by copying it into the frame arena
 * before upload, and updates the fixed 512 px texture in place so a track
 * change never recreates the GPU texture. The previous cover stays visible
 * until the new one is ready.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param track The playing catalogue id.
 */
static void player_art_sync(cheese_t *cheese, example_player_t *p, u32 track) {
  if (track >= p->track_count || !p->art_thread_started)
    return;
  if (p->art_ready && p->art_track == track)
    return;

  u8 *pixels = null;
  htils_mutex_lock(&p->art_mutex);
  if (p->art_result_ready) {
    if (p->art_result_track == track) {
      pixels = arena_alloc(cheese->frame_arena, u8,
                           PLAYER_ART_SIZE * PLAYER_ART_SIZE * 4);
      if (pixels)
        memcpy(pixels, p->art_result_pixels,
               PLAYER_ART_SIZE * PLAYER_ART_SIZE * 4);
    }
    p->art_result_ready = false;
    p->art_result_pixels = null;
    htils_cond_broadcast(&p->art_cond);
  }
  if (p->art_request_seq == 0 || p->art_request_track != track) {
    p->art_request_seq++;
    p->art_request_track = track;
    htils_cond_signal(&p->art_cond);
  }
  htils_mutex_unlock(&p->art_mutex);

  if (!pixels)
    return;

  if (p->art.id == 0) {
    p->art = cheese_texture_upload(cheese, PLAYER_ART_SIZE, PLAYER_ART_SIZE,
                                   pixels, cheese_texture_filter_linear());
    if (p->art.id == 0)
      return;
  } else {
    cheese_update_texture_region(cheese, p->art, 0, 0, PLAYER_ART_SIZE,
                                 PLAYER_ART_SIZE, pixels,
                                 PLAYER_ART_SIZE * PLAYER_ART_SIZE * 4);
  }

  p->art_track = track;
  p->art_ready = true;
}

//
//
//

/**
 * @brief Format a duration as `m:ss`.
 *
 * @param seconds The duration in seconds.
 * @param out The destination buffer.
 * @param cap The buffer's capacity in bytes.
 */
static void player_time(f64 seconds, cstr *out, u32 cap) {
  if (seconds < 0.0)
    seconds = 0.0;

  u32 total = (u32)seconds;
  snprintf(out, cap, "%u:%02u", total / 60u, total % 60u);
}

//
//
//

/**
 * @brief Format a bit rate as kibit/s, or a dash when unknown.
 *
 * @param bit_rate The bit rate in bits per second.
 * @param out The destination buffer.
 * @param cap The buffer's capacity in bytes.
 */
static void player_bitrate(u32 bit_rate, cstr *out, u32 cap) {
  if (bit_rate > 0)
    snprintf(out, cap, "%u kibps", bit_rate >> 10);
  else
    snprintf(out, cap, "-");
}

//
//
//

/**
 * @brief Find a catalogue id's position in the queue.
 *
 * @param p The player state.
 * @param track The catalogue id.
 *
 * @return The queue index, or -1 when the id is not queued.
 */
static i32 player_queue_index(const example_player_t *p, u32 track) {
  for (u32 i = 0; i < p->queue_count; i++) {
    if (p->queue[i] == track)
      return (i32)i;
  }
  return -1;
}

//
//
//

/**
 * @brief Start a catalogue entry, which the track subscription turns into a
 * fresh position and a running transport.
 *
 * @param p The player state.
 * @param track The catalogue id to play.
 */
static void player_play(example_player_t *p, u32 track) {
  cheese_state_set_u32(p->track, track);
}

//
//
//

/**
 * @brief Open a scanned track in the ham player if it is not already open.
 * @details Creates the ham player lazily on the first call, then opens the
 * track's file path. A track left in the ended or error state is reopened.
 *
 * @param p The player state.
 * @param track The scanned track id to open.
 *
 * @return True when the track is open and ready for transport commands.
 */
static b32 player_ensure_open(example_player_t *p, u32 track) {
  if (track >= p->track_count) {
    p->error = "no audio files in music/";
    return false;
  }

  if (p->player && p->has_opened && p->opened_track == track) {
    ham_player_status_t status = {0};
    if (ham_player_state(p->player, &status) &&
        status.state != HAM_PLAYER_ENDED && status.state != HAM_PLAYER_ERROR)
      return true;
  }

  ham_error_t err = {0};
  if (!p->player) {
    ham_player_config_t cfg = {.format = {48000, 2}};
    if (!ham_player_create(&p->player, p->persistent, &cfg, &err)) {
      p->error = err.message ? err.message : "could not open output";
      cheese_log_warning("ham: %s", p->error);
      return false;
    }
  }

  ham_source_t source;
  if (!ham_source_init_path(&source, string_to_cstr(p->tracks[track].path),
                            &err)) {
    p->error = err.message ? err.message : "could not open source";
    cheese_log_warning("ham: %s", p->error);
    return false;
  }

  p->has_opened = false;
  if (!ham_player_open(p->player, &source, &err)) {
    p->error = err.message ? err.message : "could not open track";
    cheese_log_warning("ham: %s", p->error);
    return false;
  }

  p->opened_track = track;
  p->has_opened = true;
  p->ended_handled = false;
  p->error = null;
  return true;
}

//
//
//

/**
 * @brief Open a track if needed and request playback from ham.
 *
 * @param p The player state.
 * @param track The scanned track id to play.
 *
 * @return True when ham accepted the play request.
 */
static b32 player_start_track(example_player_t *p, u32 track) {
  if (!player_ensure_open(p, track))
    return false;

  ham_error_t err = {0};
  if (!ham_player_play(p->player, &err)) {
    p->error = err.message ? err.message : "could not start playback";
    cheese_log_warning("ham: %s", p->error);
    return false;
  }

  p->error = null;
  return true;
}

//
//
//

/**
 * @brief Seek the open ham player using native stream frames.
 *
 * @param p The player state.
 * @param seconds The target position in seconds.
 *
 * @return True when the target was already requested or ham accepted it.
 */
static b32 player_seek_seconds(example_player_t *p, f64 seconds) {
  if (!p->player || !p->has_opened)
    return false;

  ham_player_status_t status = {0};
  if (!ham_player_state(p->player, &status) || status.sample_rate == 0)
    return false;

  u64 frame = (u64)(seconds * (f64)status.sample_rate);
  if (status.has_duration && frame > status.duration_frames)
    frame = status.duration_frames;
  if (p->seek_frame_valid && p->seek_frame == frame)
    return true;

  ham_error_t err = {0};
  if (!ham_player_seek(p->player, frame, &err)) {
    p->error = err.message ? err.message : "could not seek";
    return false;
  }

  p->seek_frame = frame;
  p->seek_frame_valid = true;
  p->ended_handled = false;
  p->error = null;
  return true;
}

//
//
//

/**
 * @brief Step to the neighbouring queue entry, wrapping at both ends.
 *
 * @param p The player state.
 * @param delta -1 for the previous track, 1 for the next.
 */
static void player_step(example_player_t *p, i32 delta) {
  if (p->queue_count == 0)
    return;

  i32 at = player_queue_index(p, cheese_state_get_u32(p->track));
  if (at < 0)
    at = 0;

  i32 next = (at + delta) % (i32)p->queue_count;
  if (next < 0)
    next += (i32)p->queue_count;

  player_play(p, p->queue[next]);
}

//
//
//

/**
 * @brief Flip the transport latch.
 *
 * @param p The player state.
 */
static void player_toggle(example_player_t *p) {
  if (cheese_state_get_b32(p->playing)) {
    if (!p->player || !p->has_opened) {
      cheese_state_set_b32(p->playing, false);
      return;
    }

    ham_error_t err = {0};
    if (ham_player_pause(p->player, &err)) {
      p->error = null;
      cheese_state_set_b32(p->playing, false);
    } else {
      p->error = err.message ? err.message : "could not pause";
      cheese_log_warning("ham: %s", p->error);
    }
    return;
  }

  u32 track = cheese_state_get_u32(p->track);
  cheese_state_set_b32(p->playing, player_start_track(p, track));
}

//
//
//

/**
 * @brief Stop playback and rewind to the start of the track.
 *
 * @param p The player state.
 */
static void player_stop(example_player_t *p) {
  if (p->player && p->has_opened) {
    ham_error_t err = {0};
    if (!ham_player_stop(p->player, &err)) {
      p->error = err.message ? err.message : "could not stop";
      cheese_log_warning("ham: %s", p->error);
    } else {
      p->ended_handled = false;
      p->error = null;
    }
  }

  cheese_state_set_b32(p->playing, false);
  cheese_state_set_f64(p->position, 0.0);
}

//
//
//

/**
 * @brief Restart playback whenever the playing track changes.
 * @details Reached through @ref cheese_state_dispatch, so a selection made by
 * the queue, the transport, a shortcut, or the end of a track all take the same
 * path.
 *
 * @param state The value that changed.
 * @param userdata The `example_player_t`.
 */
static void player_track_changed(cheese_state_t *state, void *userdata) {
  example_player_t *p = (example_player_t *)userdata;
  (void)state;

  cheese_state_set_f64(p->position, 0.0);
  u32 track = cheese_state_get_u32(p->track);
  cheese_state_set_b32(p->playing, player_start_track(p, track));
}

//
//
//

/**
 * @brief Apply the player's RTL text modifier to one style.
 * @details Sets the fallback face weight and right-to-left direction used by
 * every RTL variant in the player style table.
 *
 * @param cheese The frame's cheese context.
 * @param style The style to modify.
 */
static void player_style_rtl(cheese_t *cheese, cheese_style_t *style) {
  cheese_style_set_text_weight(cheese, style, PLAYER_RTL_WEIGHT);
  cheese_style_set_text_direction(cheese, style, CHEESE_TEXT_DIRECTION_RTL);
}

//
//
//

/**
 * @brief Build the player style table and register its classes.
 * @details Refreshed every frame because palette colors, prop-bag widget
 * styles, decoration, and RTL text props allocate from the current frame
 * arena.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state whose table is filled.
 * @param pal The active palette.
 */
static void player_styles_update(cheese_t *cheese, example_player_t *p,
                                 const cheese_theme_t *pal) {
  example_player_styles_t *styles = &p->styles;

  styles->page = (cheese_style_t){.bg_color = pal->background};
  styles->surface = (cheese_style_t){
      .bg_color = pal->surface,
      .corner_radius = cheese_style_radii_uniform(pal->radius_md),
  };

  cheese_style_set_shadow_color(cheese, &styles->surface, 0x55000000);
  cheese_style_set_shadow_blur(cheese, &styles->surface, 14.0f);
  cheese_style_set_shadow_spread(cheese, &styles->surface, 1.0f);
  cheese_style_set_shadow_offset(cheese, &styles->surface, 2.0f, 4.0f);
  styles->dialog = styles->surface;
  styles->dialog.corner_radius = cheese_style_radii_uniform(12.0f);
  cheese_style_set_shadow_color(cheese, &styles->dialog, 0x66000000);
  cheese_style_set_shadow_blur(cheese, &styles->dialog, 24.0f);
  cheese_style_set_shadow_spread(cheese, &styles->dialog, 2.0f);
  cheese_style_set_shadow_offset(cheese, &styles->dialog, 0.0f, 8.0f);
  styles->header = (cheese_style_t){0};
  styles->small = (cheese_style_t){.font_size = 13};
  styles->value = (cheese_style_t){.font_size = 15};
  styles->value_rtl = styles->value;
  player_style_rtl(cheese, &styles->value_rtl);
  styles->lyric = (cheese_style_t){.font_size = 20};
  styles->lyric_rtl = styles->lyric;
  player_style_rtl(cheese, &styles->lyric_rtl);
  styles->detail_title = (cheese_style_t){.font_size = 22};
  styles->detail_title_rtl = styles->detail_title;
  player_style_rtl(cheese, &styles->detail_title_rtl);
  styles->title = (cheese_style_t){.font_size = 24};
  styles->title_rtl = styles->title;
  player_style_rtl(cheese, &styles->title_rtl);
  styles->body = (cheese_style_t){.font_size = 16};
  styles->detail_body = (cheese_style_t){.font_size = 14};
  styles->detail_body_rtl = styles->detail_body;
  player_style_rtl(cheese, &styles->detail_body_rtl);
  styles->underline = (cheese_style_t){0};
  cheese_style_set_text_decoration(cheese, &styles->underline,
                                   CHEESE_TEXT_DECORATION_UNDERLINE);
  styles->progress = (cheese_style_t){0};
  cheese_progress_set_track_color(
      cheese, &styles->progress,
      cheese_color_lerp(pal->surface_variant, pal->on_surface, 0.14f));
  cheese_progress_set_fill_color(cheese, &styles->progress, pal->primary);
  cheese_progress_set_fill_gradient(cheese, &styles->progress,
                                    (cheese_gradient_t){
                                        .top_left = pal->primary,
                                        .top_right = pal->primary_container,
                                        .bottom_right = pal->primary_container,
                                        .bottom_left = pal->primary,
                                    });
  cheese_progress_set_track_opacity(cheese, &styles->progress, 0.8f);
  cheese_progress_set_fill_opacity(cheese, &styles->progress, 1.0f);
  styles->scrollbar = (cheese_style_t){0};
  cheese_scrollbar_set_thumb_color(cheese, &styles->scrollbar, pal->primary);
  cheese_scrollbar_set_track_color(
      cheese, &styles->scrollbar,
      cheese_color_lerp(pal->surface, pal->outline, 0.35f));
  cheese_scrollbar_set_thickness(cheese, &styles->scrollbar, 6.0f);
  cheese_scrollbar_set_thumb_opacity(cheese, &styles->scrollbar, 0.85f);
  cheese_scrollbar_set_track_opacity(cheese, &styles->scrollbar, 0.55f);
  cheese_scrollbar_set_min_thumb(cheese, &styles->scrollbar, 36.0f);
  cheese_scrollbar_set_line_step(cheese, &styles->scrollbar, 28.0f);
  styles->queue_current = (cheese_style_t){
      .bg_color =
          cheese_color_lerp(pal->surface, pal->primary_container, 0.55f),
      .corner_radius = cheese_style_radii_uniform(6.0f),
  };

  styles->queue_hover = (cheese_style_t){
      .bg_color = cheese_color_lerp(pal->surface, pal->on_surface, 0.06f),
      .corner_radius = cheese_style_radii_uniform(6.0f),
  };

  styles->tip = (cheese_style_t){
      .bg_color = pal->surface_variant,
      .text_color = pal->on_surface,
      .corner_radius = cheese_style_radii_uniform(pal->radius_sm),
  };

  cheese_tooltip_set_gap(cheese, &styles->tip, 8.0f);
  cheese_tooltip_set_pad(cheese, &styles->tip, 7.0f);
  cheese_style_set_shadow_color(cheese, &styles->tip, 0x55000000);
  cheese_style_set_shadow_blur(cheese, &styles->tip, 8.0f);
  cheese_style_set_shadow_spread(cheese, &styles->tip, 1.0f);
  cheese_style_set_shadow_offset(cheese, &styles->tip, 0.0f, 3.0f);
  styles->scrim = (cheese_style_t){
      .bg_color = cheese_color_rgba(0, 0, 0, 120),
  };

  styles->tabs = (cheese_style_t){0};
  cheese_tabs_set_indicator_height(cheese, &styles->tabs, 3.0f);
  cheese_tabs_set_indicator_color(cheese, &styles->tabs, pal->primary);
  cheese_tabs_set_indicator_radius(cheese, &styles->tabs, 1.5f);
  cheese_tabs_set_tab_min_width(cheese, &styles->tabs, 56.0f);
  cheese_tabs_set_background_opacity(cheese, &styles->tabs, 0.88f);
  cheese_style_class_register(cheese, "player-tabs", styles->tabs);

  styles->queue_list = (cheese_style_t){0};
  cheese_list_set_wheel_step(cheese, &styles->queue_list, PLAYER_ROW_H * 4.0f);
  cheese_style_class_register(cheese, "player-queue", styles->queue_list);

  styles->queue_head = (cheese_style_t){0};
  cheese_table_set_divider_inset(cheese, &styles->queue_head, 5.0f);
  cheese_table_set_divider_width(cheese, &styles->queue_head, 1.0f);
  cheese_table_set_divider_hot_width(cheese, &styles->queue_head, 2.0f);
  cheese_table_set_resize_grab(cheese, &styles->queue_head, 5.0f);
  cheese_table_set_min_width(cheese, &styles->queue_head, 52.0f);
  cheese_style_class_register(cheese, "player-queue-head", styles->queue_head);

  cheese_style_class_register(cheese, "player-tip", styles->tip);
  cheese_style_class_register(cheese, "player-scrim", styles->scrim);
}

//
//
//

/**
 * @brief Bind the player's global chords and apply the ones that fired.
 * @details Space toggles, the arrows step through the queue and S stops. The
 * bindings are frame-scoped, so they exist only while this app is drawn.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 */
static void player_shortcuts(cheese_t *cheese, example_player_t *p) {
  cheese_shortcut_bind(cheese, "player/toggle", CHEESE_KEY_SPACE, 0u);
  cheese_shortcut_bind(cheese, "player/next", CHEESE_KEY_RIGHT, 0u);
  cheese_shortcut_bind(cheese, "player/prev", CHEESE_KEY_LEFT, 0u);
  cheese_shortcut_bind(cheese, "player/stop", CHEESE_KEY_S, 0u);

  if (cheese_shortcut(cheese, "player/toggle"))
    player_toggle(p);
  if (cheese_shortcut(cheese, "player/next"))
    player_step(p, 1);
  if (cheese_shortcut(cheese, "player/prev"))
    player_step(p, -1);
  if (cheese_shortcut(cheese, "player/stop"))
    player_stop(p);
}

//
//
//

/**
 * @brief Draw one transport glyph.
 *
 * @param cheese The frame's cheese context.
 * @param icon The glyph to draw.
 * @param cx The glyph's horizontal centre.
 * @param cy The glyph's vertical centre.
 * @param size The glyph's extent in logical pixels.
 * @param color The glyph's colour.
 */
static void player_icon(cheese_t *cheese, player_icon_t icon, f32 cx, f32 cy,
                        f32 size, cheese_color_t color) {
  cheese_vertex_t v[3];
  f32 half = size * 0.5f;
  cheese_gradient_t solid = cheese_gradient_solid(color);

  switch (icon) {
  case PLAYER_ICON_PLAY:
    v[0] = (cheese_vertex_t){cx - half * 0.7f, cy - half, color};
    v[1] = (cheese_vertex_t){cx - half * 0.7f, cy + half, color};
    v[2] = (cheese_vertex_t){cx + half * 0.9f, cy, color};
    cheese_draw_triangles(cheese, v, 3);
    break;
  case PLAYER_ICON_PREV:
  case PLAYER_ICON_NEXT: {
    f32 dir = icon == PLAYER_ICON_PREV ? -1.0f : 1.0f;
    f32 base = cx - dir * half * 0.55f;
    f32 apex = cx + dir * half * 0.35f;
    v[0] = (cheese_vertex_t){base, cy - half, color};
    v[1] = (cheese_vertex_t){base, cy + half, color};
    v[2] = (cheese_vertex_t){apex, cy, color};
    cheese_draw_triangles(cheese, v, 3);
    cheese_corners_t bar = {1.0f, 1.0f, 1.0f, 1.0f};
    f32 bar_w = half * 0.16f;
    cheese_draw_rect(cheese, bar, cx + dir * half * 0.62f - bar_w * 0.5f,
                     cy - half, bar_w, size, solid);
    break;
  }
  case PLAYER_ICON_PAUSE: {
    cheese_corners_t bar = {1.0f, 1.0f, 1.0f, 1.0f};
    cheese_draw_rect(cheese, bar, cx - half * 0.7f, cy - half, size * 0.24f,
                     size, solid);
    cheese_draw_rect(cheese, bar, cx + half * 0.46f, cy - half, size * 0.24f,
                     size, solid);
    break;
  }
  case PLAYER_ICON_STOP: {
    cheese_corners_t bar = {2.0f, 2.0f, 2.0f, 2.0f};
    cheese_draw_rect(cheese, bar, cx - half * 0.72f, cy - half * 0.72f,
                     size * 0.72f, size * 0.72f, solid);
    break;
  }
  }
}

//
//
//

/**
 * @brief Draw and hit-test one transport button.
 * @details The button is a plain widget scope with a circular fill, an eased
 * hover scale from the app's animation channels, and a tooltip. The caller
 * applies the returned activation.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param channel The animation channel name that carries the hover scale.
 * @param name The button's accessible name and tooltip.
 * @param x The button's left edge.
 * @param y The button's top edge.
 * @param size The button's edge length.
 * @param icon The glyph to draw.
 * @param primary True for the filled play/pause button.
 *
 * @return True when the button was activated this frame.
 */
static b32 player_transport_button(cheese_t *cheese, example_player_t *p,
                                   const cstr *channel, const cstr *name, f32 x,
                                   f32 y, f32 size, player_icon_t icon,
                                   b32 primary) {
  const cheese_theme_t *pal = cheese_theme_palette(cheese);
  cheese_widget_t scope = {0};
  cheese_widget_begin(cheese, (cheese_semantics_t){.name = name},
                      CHEESE_ROLE_BUTTON, x, y, size, size, &scope);

  u32 state = scope.state;
  b32 activated = cheese_widget_activated(cheese, &scope);
  if (activated)
    cheese_capture(cheese, scope.id);

  cheese_anim_f32_t *scale =
      cheese_anim_state_f32_init(&p->anims, channel, 1.0f, 18.0f);
  if (scale)
    cheese_anim_f32_to(scale, scope.hovered ? 1.09f : 1.0f);

  f32 s = scale ? scale->current : 1.0f;
  f32 cx = x + size * 0.5f;
  f32 cy = y + size * 0.5f;

  cheese_push_transform(
      cheese, cheese_transform_around(cheese_transform_scale(s, s), cx, cy));

  cheese_color_t fill = primary ? pal->primary : pal->surface_variant;
  cheese_color_t ink = primary ? pal->on_primary : pal->on_surface;
  if (scope.hovered)
    fill = cheese_color_lerp(fill, ink, primary ? 0.12f : 0.08f);
  if (state & CHEESE_STATE_PRESSED)
    fill = cheese_color_lerp(fill, ink, 0.20f);

  cheese_draw_arc(cheese, cx, cy, size * 0.5f, 0.0f, PLAYER_TWO_PI, 0.0f, fill);
  player_icon(cheese, icon, cx, cy, size * 0.34f, ink);

  cheese_pop_transform(cheese);

  cheese_widget_cursor(cheese, &scope, null, CHEESE_CURSOR_POINTER);
  cheese_widget_emit(cheese, (cheese_semantics_t){.name = name},
                     CHEESE_ROLE_BUTTON, name, null, 0, &scope);
  cheese_tooltip(cheese, "player-tip", &p->tip,
                 cheese_rect_from_f32(cheese_rect_f(x, y, size, size)), name,
                 p->font);

  return activated;
}

//
//
//

/**
 * @brief Draw the square cover and open the detail on a click.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param x The cover's left edge.
 * @param y The cover's top edge.
 * @param size The cover's edge length.
 */
static void player_draw_cover(cheese_t *cheese, example_player_t *p, f32 x,
                              f32 y, f32 size) {
  cheese_style_t cover = {.corner_radius = cheese_style_radii_uniform(8.0f)};
  cheese_push_style(cheese, cover);
  cheese_image(cheese, null,
               (cheese_semantics_t){.name = "cover", .role = CHEESE_ROLE_IMAGE},
               x, y, size, size, p->art, CHEESE_FIT_COVER, 0);
  cheese_pop_style(cheese);

  f32 mx = 0.0f;
  f32 my = 0.0f;
  cheese_mouse_local(cheese, &mx, &my);
  if (mx >= x && mx <= x + size && my >= y && my <= y + size) {
    cheese_cursor_request(cheese, CHEESE_CURSOR_POINTER);
    if (cheese_mouse_pressed(cheese, CHEESE_MOUSE_LEFT))
      cheese_popup_open(cheese, &p->detail);
  }
}

//
//
//

/**
 * @brief Draw the seek bar and apply a drag to the position.
 * @details The bar is a progress widget; the knob, the minute ticks and the
 * capture live here, so a press anywhere on the bar jumps and a held drag
 * scrubs.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param pal The active palette.
 * @param x The bar's left edge.
 * @param y The bar's top edge.
 * @param w The bar's width.
 * @param duration The track's length in seconds.
 * @param pos The elapsed position in seconds.
 */
static void player_seek(cheese_t *cheese, example_player_t *p,
                        const cheese_theme_t *pal, f32 x, f32 y, f32 w,
                        f32 duration, f64 pos) {
  cheese_widget_t scope = {0};
  cheese_widget_begin(cheese, (cheese_semantics_t){.name = "Seek"},
                      CHEESE_ROLE_SLIDER, x, y - 7.0f, w, 22.0f, &scope);
  if (scope.pressed)
    cheese_capture(cheese, scope.id);

  b32 active_seek = scope.active && duration > 0.0f && w > 0.0f;
  p->seeking = active_seek;
  if (!active_seek)
    p->seek_frame_valid = false;
  else {
    f32 mx = 0.0f;
    f32 my = 0.0f;
    cheese_mouse_local(cheese, &mx, &my);

    f32 t = f32_clamp((mx - x) / w, 0.0f, 1.0f);
    pos = (f64)t * (f64)duration;
    if (player_seek_seconds(p, pos))
      cheese_state_set_f64(p->position, pos);
  }

  cheese_widget_cursor(cheese, &scope, null, CHEESE_CURSOR_POINTER);

  f32 t = duration > 0.0f ? (f32)(pos / (f64)duration) : 0.0f;
  t = f32_clamp(t, 0.0f, 1.0f);
  f32 cy = y + 4.0f;

  u32 marks = (u32)(duration / 30.0f + 0.5f);
  for (u32 i = 1; i < marks; i++) {
    f32 tx = x + w * (f32)i / (f32)marks;
    tx = floorf(tx) + 0.5f;
    cheese_draw_line(cheese, tx, cy + 9.0f, tx, cy + 13.0f, 1.0f, pal->outline);
  }

  cheese_push_style(cheese, p->styles.progress);
  cheese_progress_bar(
      cheese, null,
      (cheese_semantics_t){.name = "Progress", .role = CHEESE_ROLE_NONE}, x,
      cy - 3.0f, w, 6.0f, cheese_val_f32(t));
  cheese_pop_style(cheese);

  f32 kx = x + w * t;
  cheese_draw_arc(cheese, kx, cy, 7.0f, 0.0f, PLAYER_TWO_PI, 0.0f,
                  pal->surface);
  cheese_draw_arc(cheese, kx, cy, 7.0f, 0.0f, PLAYER_TWO_PI, 2.0f,
                  pal->primary);
}

//
//
//

/**
 * @brief Draw the lyrics panel from the track's metadata text.
 * @details Splits lyrics on line breaks and draws each line until it would
 * exceed the panel's height. Falls back to the placeholder label when the
 * track has no lyrics.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param pal The active palette.
 * @param x The panel's left edge.
 * @param y The panel's top edge.
 * @param w The panel's width.
 * @param h The panel's height.
 * @param track The playing catalogue id.
 */
static void player_draw_lyrics(cheese_t *cheese, example_player_t *p,
                               const cheese_theme_t *pal, f32 x, f32 y, f32 w,
                               f32 h, u32 track) {
  const cstr *text = track < p->track_count && p->tracks[track].lyrics
                         ? string_to_cstr(p->tracks[track].lyrics)
                         : "";
  if (text[0] == '\0') {
    string_slice empty = HTILS_STR_SLICE("No lyrics for this track.");
    cheese_draw_label(cheese, &p->styles.body, x, y, &empty, p->font,
                      pal->on_surface_variant);
    return;
  }

  const cheese_style_t *lyric = &p->styles.lyric;
  f32 line_h = cheese_text_line_height(cheese, lyric, p->font);
  f32 step = line_h + 14.0f;
  f32 top = y;
  const cstr *cursor = text;
  while (*cursor && top + line_h <= y + h) {
    const cstr *newline = strchr(cursor, '\n');
    u64 len = newline ? (u64)(newline - cursor) : (u64)strlen(cursor);
    if (len > 0 && cursor[len - 1u] == '\r')
      len--;

    if (len > 0) {
      string_slice line = string_slice_from_cstr((u8 *)cursor, len);
      cheese_draw_text_box(cheese, lyric, x, top, w, line_h, &line, p->font,
                           pal->on_surface_variant, CHEESE_ALIGN_START,
                           CHEESE_ALIGN_START);
    }

    top += step;
    if (!newline)
      break;

    cursor = newline + 1;
  }
}

//
//
//

/**
 * @brief Draw the metadata panel for the playing track.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param pal The active palette.
 * @param x The panel's left edge.
 * @param y The panel's top edge.
 * @param w The panel's width.
 * @param track The playing catalogue id.
 */
static void player_draw_info(cheese_t *cheese, example_player_t *p,
                             const cheese_theme_t *pal, f32 x, f32 y, f32 w,
                             u32 track) {
  if (track >= p->track_count)
    return;

  const player_track_t *t = &p->tracks[track];
  cstr duration[16];
  cstr rate[32];
  cstr channels[16];
  cstr bitrate[32];
  cstr artwork[16];

  player_time(t->duration, duration, sizeof duration);
  snprintf(rate, sizeof rate, "%u Hz", t->sample_rate);
  snprintf(channels, sizeof channels, "%u", t->channels);
  player_bitrate(t->bit_rate, bitrate, sizeof(bitrate));
  snprintf(artwork, sizeof artwork, "%u", t->artwork_count);

  const cstr *labels[] = {
      "Title",   "Artist",      "Album",    "Genre",    "Date",    "Format",
      "Bitrate", "Sample rate", "Channels", "Duration", "Artwork", "Path",
  };

  const cstr *values[] = {
      string_to_cstr(t->title),
      t->artist ? string_to_cstr(t->artist) : "-",
      t->album ? string_to_cstr(t->album) : "-",
      t->genre ? string_to_cstr(t->genre) : "-",
      t->date ? string_to_cstr(t->date) : "-",
      t->codec,
      bitrate,
      rate,
      channels,
      duration,
      artwork,
      string_to_cstr(t->path),
  };

  f32 row_h = 34.0f;

  for (u32 i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
    f32 ry = y + (f32)i * row_h;
    if (i > 0)
      cheese_draw_line(cheese, x, ry, x + w, ry, 1.0f,
                       cheese_color_lerp(pal->surface, pal->outline, 0.5f));

    string_slice label_view = HTILS_STR_SLICE(labels[i]);
    string_slice value_view = HTILS_STR_SLICE(values[i]);
    cheese_draw_text_box(cheese, &p->styles.small, x, ry, w, row_h, &label_view,
                         p->font, pal->on_surface_variant, CHEESE_ALIGN_START,
                         CHEESE_ALIGN_CENTER);

    cheese_draw_text_box(cheese, &p->styles.value, x + 132.0f, ry, w - 132.0f,
                         row_h, &value_view, p->font, pal->on_surface,
                         CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);
  }
}

//
//
//

/**
 * @brief Draw the now-playing detail panel over the dimmed window.
 * @details Opened by clicking the cover. Closes on its button, Escape or a
 * click outside the panel.
 *
 * @param cheese The frame's cheese context.
 * @param userdata The `example_player_t`.
 */
static void player_detail_draw(cheese_t *cheese, void *userdata) {
  example_player_t *p = (example_player_t *)userdata;
  const cheese_theme_t *pal = cheese_theme_palette(cheese);
  cheese_rect_t panel = cheese_modal_rect(cheese);
  f32 px = (f32)panel.x;
  f32 py = (f32)panel.y;
  f32 pw = (f32)panel.w;
  f32 ph = (f32)panel.h;

  u32 track = cheese_state_get_u32(p->track);
  if (track >= p->track_count)
    track = 0;
  if (track >= p->track_count)
    return;
  const player_track_t *t = &p->tracks[track];

  cheese_draw_bg(cheese, &p->styles.dialog, px, py, pw, ph,
                 p->styles.dialog.bg_color, 0, 1.0f);

  f32 art = 148.0f;
  f32 ax = px + 20.0f;
  f32 ay = py + 20.0f;
  cheese_style_t cover = {.corner_radius = cheese_style_radii_uniform(8.0f)};
  cheese_push_style(cheese, cover);
  cheese_image(
      cheese, null,
      (cheese_semantics_t){.name = "detail cover", .role = CHEESE_ROLE_IMAGE},
      ax, ay, art, art, p->art, CHEESE_FIT_COVER, 0);
  cheese_pop_style(cheese);

  f32 tx = ax + art + 20.0f;
  f32 tw = px + pw - 20.0f - tx;

  const cheese_style_t *title = &p->styles.detail_title;
  f32 title_h = cheese_text_line_height(cheese, title, p->font);
  string_slice title_text = HTILS_STR_SLICE(string_to_cstr(t->title));
  cheese_push_clip(cheese, tx, ay, tw, title_h + 6.0f);
  cheese_draw_text_box(cheese, title, tx, ay, tw, title_h, &title_text, p->font,
                       pal->on_surface, CHEESE_ALIGN_START, CHEESE_ALIGN_START);
  cheese_pop_clip(cheese);

  const cheese_style_t *body = &p->styles.detail_body;
  f32 body_h = cheese_text_line_height(cheese, body, p->font);
  cstr line[128];
  cstr length[16];

  if (t->artist && t->album)
    snprintf(line, sizeof line, "%s - %s", string_to_cstr(t->artist),
             string_to_cstr(t->album));
  else if (t->artist)
    snprintf(line, sizeof line, "%s", string_to_cstr(t->artist));
  else
    snprintf(line, sizeof line, "%s - %u Hz", t->codec, t->sample_rate);

  string_slice line_text = HTILS_STR_SLICE(line);

  cheese_push_clip(cheese, tx, ay + title_h + 4.0f, tw, body_h * 2.0f + 4.0f);
  cheese_draw_text_box(cheese, body, tx, ay + title_h + 4.0f, tw, body_h,
                       &line_text, p->font, pal->on_surface_variant,
                       CHEESE_ALIGN_START, CHEESE_ALIGN_START);

  player_time(t->duration, length, sizeof length);
  string_slice length_text = HTILS_STR_SLICE(length);

  cheese_draw_text_box(cheese, body, tx, ay + title_h + 4.0f + body_h, tw,
                       body_h, &length_text, p->font, pal->on_surface_variant,
                       CHEESE_ALIGN_START, CHEESE_ALIGN_START);
  cheese_pop_clip(cheese);

  cstr rate[32];
  cstr channels[16];
  cstr bitrate[32];
  cstr artwork[16];
  snprintf(rate, sizeof(rate), "%u Hz", t->sample_rate);
  snprintf(channels, sizeof(channels), "%u", t->channels);
  player_bitrate(t->bit_rate, bitrate, sizeof(bitrate));
  snprintf(artwork, sizeof(artwork), "%u", t->artwork_count);

  const cstr *labels[] = {
      "Genre",       "Date",     "Format",  "Bitrate",
      "Sample rate", "Channels", "Artwork",
  };

  const cstr *values[] = {
      t->genre ? string_to_cstr(t->genre) : "-",
      t->date ? string_to_cstr(t->date) : "-",
      t->codec,
      bitrate,
      rate,
      channels,
      artwork,
  };

  f32 grid_x = px + 20.0f;
  f32 grid_y = ay + art + 20.0f;
  f32 grid_w = pw - 40.0f;
  f32 col_w = (grid_w - 16.0f) * 0.5f;
  f32 row_h = 24.0f;

  for (u32 i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
    f32 cx = grid_x + (f32)(i % 2) * (col_w * 16.0f);
    f32 ry = grid_y + (f32)(i / 2) * row_h;

    string_slice label_view = HTILS_STR_SLICE(labels[i]);
    string_slice value_view = HTILS_STR_SLICE(values[i]);

    cheese_draw_text_box(cheese, &p->styles.small, cx, ry, 74.0f, row_h,
                         &label_view, p->font, pal->on_surface_variant,
                         CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);
    cheese_push_clip(cheese, cx + 78.0f, ry, col_w - 78.0f, row_h);
    cheese_draw_text_box(cheese, body, cx + 78.0f, ry, col_w - 78.0f, row_h,
                         &value_view, p->font, pal->on_surface,
                         CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);
    cheese_pop_clip(cheese);
  }

  f32 path_y = grid_y + 3.0f * row_h;
  string_slice path_label = HTILS_STR_SLICE("Path");
  string_slice path_value = HTILS_STR_SLICE(string_to_cstr(t->path));
  cheese_draw_text_box(cheese, &p->styles.small, grid_x, path_y, 74.0f, row_h,
                       &path_label, p->font, pal->on_surface_variant,
                       CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);
  cheese_push_clip(cheese, grid_x + 78.0f, path_y, grid_w - 78.0f, row_h);
  cheese_draw_text_box(cheese, body, grid_x + 78.0f, path_y, grid_w - 78.0f,
                       row_h, &path_value, p->font, pal->on_surface,
                       CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);
  cheese_pop_clip(cheese);

  const f32 bw = 96.0f;
  const f32 bh = 34.0f;
  f32 by = py + ph - 20.0f - bh;
  cheese_push_style(cheese, p->styles.value);
  b32 close =
      cheese_button(cheese, null, (cheese_semantics_t){.name = "close detail"},
                    px + pw - 20.0f - bw, by, bw, bh, cheese_val_str("Close"),
                    p->font, 0, 0, pal->on_primary);
  cheese_pop_style(cheese);

  if (close)
    cheese_popup_dismiss(cheese, &p->detail);
  else
    cheese_popup_dismissed(cheese, &p->detail,
                           cheese_rect_from_f32(cheese_rect_f(px, py, pw, ph)));
}

//
//
//

/**
 * @brief Draw one queue row's position, title and length cells.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param pal The active palette.
 * @param index The queue row index.
 * @param x The row's left edge.
 * @param y The row's top edge.
 * @param h The row's height.
 */
static void player_queue_cells(cheese_t *cheese, example_player_t *p,
                               const cheese_theme_t *pal, i32 index, f32 x,
                               f32 y, f32 h) {
  u32 track = p->queue[index];
  const player_track_t *t = &p->tracks[track];
  b32 current = cheese_state_bind_u32(p->track) == track;

  cstr number[8];
  snprintf(number, sizeof number, "%02d", index + 1);
  string_slice number_view = HTILS_STR_SLICE(number);
  cheese_table_cell(cheese, &p->styles.small, p->queue_col_x, 3, 0, x, y, h,
                    &number_view, p->font,
                    current ? pal->primary : pal->on_surface_variant,
                    CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);

  string_slice row_title = HTILS_STR_SLICE(string_to_cstr(t->title));
  cheese_table_cell(cheese, &p->styles.value, p->queue_col_x, 3, 1, x, y, h,
                    &row_title, p->font,
                    current ? pal->on_surface : pal->on_surface_variant,
                    CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);

  cstr length[16];
  player_time(t->duration, length, sizeof length);
  string_slice length_view = HTILS_STR_SLICE(length);
  cheese_table_cell(cheese, &p->styles.small, p->queue_col_x, 3, 2, x, y, h,
                    &length_view, p->font, pal->on_surface_variant,
                    CHEESE_ALIGN_START, CHEESE_ALIGN_CENTER);
}

//
//
//

/**
 * @brief Draw one queue row: its position, title and length.
 * @details The row is also where the drag-to-reorder pattern is armed; the
 * source row skips its fill so the ghost gap reads as the row's absence.
 *
 * @param cheese The frame's cheese context.
 * @param row The list row context.
 * @param userdata The `example_player_t`.
 */
static void player_queue_row(cheese_t *cheese, cheese_list_row_t *row,
                             void *userdata) {
  example_player_t *p = (example_player_t *)userdata;
  i32 index = row->index;
  if (index < 0 || (u32)index >= p->queue_count)
    return;

  const cheese_theme_t *pal = cheese_theme_palette(cheese);
  u32 track = p->queue[index];
  if (track >= p->track_count)
    return;
  const player_track_t *t = &p->tracks[track];
  b32 current = cheese_state_bind_u32(p->track) == track;
  b32 hovered = row->widget->hovered;
  cheese_rect_t rect = row->rect;
  row->name = string_to_cstr(t->title);
  f32 x = (f32)rect.x;
  f32 y = (f32)rect.y;
  f32 w = (f32)rect.w;
  f32 h = (f32)rect.h;

  cheese_drag_reorder_row(cheese, &p->reorder, index, (i32)p->queue_count, x, y,
                          w, h);

  if (!(p->reorder.dragging && p->reorder.source == index)) {
    if (current || hovered) {
      const cheese_style_t *skin =
          current ? &p->styles.queue_current : &p->styles.queue_hover;
      cheese_corners_t round = cheese_style_get_corner_radii(skin);
      cheese_draw_rect_solid(cheese, round, x + 4.0f, y + 2.0f, w - 8.0f,
                             h - 4.0f, skin->bg_color);
      if (current)
        cheese_draw_rect_solid(cheese, round, x + 4.0f, y + 2.0f, 3.0f,
                               h - 4.0f, pal->primary);
    }
  }

  player_queue_cells(cheese, p, pal, index, x, y, h);
}

//
//
//

/**
 * @brief Fit the queue's column widths to its content and the list width.
 * @details The first call measures each column from its content and from its
 * header label, then hands the leftover width to the length column so the
 * table fills the list. Later calls only follow a change of @p list_w, which
 * widens or narrows the length column by the same amount, so a width the user
 * dragged survives a window resize.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param list_w The width the rows are drawn into.
 */
static void player_queue_sizes(cheese_t *cheese, example_player_t *p,
                               f32 list_w) {
  if (p->queue_widths[0] > 0.0f) {
    if (list_w != p->queue_fit_w) {
      p->queue_widths[1] += list_w - p->queue_fit_w;
      p->queue_fit_w = list_w;
    }

    return;
  }

  string_slice zeroes = HTILS_STR_SLICE("00");
  string_slice clock = HTILS_STR_SLICE("00:00");
  f32 number_w =
      cheese_text_measure(cheese, &p->styles.small, p->font, &zeroes);
  f32 length_w = cheese_text_measure(cheese, &p->styles.small, p->font, &clock);
  f32 title_w = 0.0f;
  cstr time[16];

  for (u32 i = 0; i < p->queue_count; i++) {
    const player_track_t *t = &p->tracks[p->queue[i]];
    const cstr *name = string_to_cstr(t->title);
    string_slice name_view = HTILS_STR_SLICE(name);
    f32 w = cheese_text_measure(cheese, &p->styles.value, p->font, &name_view);
    if (w > title_w)
      title_w = w;

    player_time(t->duration, time, sizeof time);
    string_slice time_view = HTILS_STR_SLICE(time);
    w = cheese_text_measure(cheese, &p->styles.small, p->font, &time_view);
    if (w > length_w)
      length_w = w;
  }

  string_slice hash = HTILS_STR_SLICE("#");
  string_slice title_head = HTILS_STR_SLICE("Title");
  string_slice length_head = HTILS_STR_SLICE("Length");
  f32 w = cheese_text_measure(cheese, &p->styles.header, p->font, &hash);
  if (w > number_w)
    number_w = w;

  w = cheese_text_measure(cheese, &p->styles.header, p->font, &title_head);
  if (w > title_w)
    title_w = w;

  w = cheese_text_measure(cheese, &p->styles.header, p->font, &length_head);
  if (w > length_w)
    length_w = w;

  p->queue_widths[0] = number_w + PLAYER_CELL_PAD * 2.0f;
  p->queue_widths[1] = title_w + PLAYER_CELL_PAD * 2.0f;
  p->queue_widths[2] = length_w + PLAYER_CELL_PAD * 2.0f;
  f32 slack = list_w - p->queue_widths[0] - p->queue_widths[2];
  if (slack > p->queue_widths[1])
    p->queue_widths[1] = slack;
  p->queue_fit_w = list_w;
}

//
//
//

/**
 * @brief Draw the queue panel: rows, drag-to-reorder and the scrollbar.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 * @param pal The active palette.
 * @param x The panel's left edge.
 * @param y The panel's top edge.
 * @param w The panel's width.
 * @param h The panel's height.
 */
static void player_draw_queue(cheese_t *cheese, example_player_t *p,
                              const cheese_theme_t *pal, f32 x, f32 y, f32 w,
                              f32 h) {
  f32 content = (f32)p->queue_count * PLAYER_ROW_H;
  f32 max_scroll = htils_max(0.0f, content - h);

  if (cheese_state_bind_f32(p->queue_scroll) > max_scroll)
    cheese_state_set_f32(p->queue_scroll, max_scroll);

  b32 overflowing = content > h + 0.5f;
  f32 list_w = overflowing ? w - 12.0f : w;

  static const cheese_table_col_t cols[3] = {
      {.label = "#"},
      {.label = "Title"},
      {.label = "Length"},
  };

  player_queue_sizes(cheese, p, list_w);

  f32 head_h =
      cheese_table_header_height(cheese, "player-queue-head", cols, 3, p->font);
  p->queue_col_x[0] = 0.0f;
  p->queue_col_x[1] = p->queue_widths[0];
  p->queue_col_x[2] = p->queue_col_x[1] + p->queue_widths[1];
  p->queue_col_x[3] = p->queue_col_x[2] + p->queue_widths[2];

  cheese_table_header(cheese, "player-queue-head", &p->queue_header, x, y,
                      list_w, head_h, p->queue_col_x, 3, cols, p->queue_widths,
                      p->font);
  f32 rows_h = htils_max(0.0f, h - head_h);

  i32 clicked = cheese_list(
      cheese, "player-queue", (cheese_semantics_t){.name = "Queue"}, x,
      y + head_h, list_w, rows_h, cheese_val_state(p->queue_scroll),
      p->queue_count, PLAYER_ROW_H, player_queue_row, p);
  b32 dragged = p->reorder.dragging;
  if (cheese_drag_reorder_frame(cheese, &p->reorder, 8.0f)) {
    u32 from = (u32)p->reorder.move_from;
    u32 to = (u32)p->reorder.move_to;
    if (from < p->queue_count && to < p->queue_count && from != to) {
      u32 moved = p->queue[from];
      if (from < to)
        memmove(&p->queue[from], &p->queue[from + 1],
                (to - from) * sizeof(u32));
      else
        memmove(&p->queue[to + 1], &p->queue[to], (from - to) * sizeof(u32));
      p->queue[to] = moved;
    }
  }

  if (clicked >= 0 && (u32)clicked < p->queue_count)
    p->queue_press = clicked;
  else if (p->queue_press >= 0) {
    if (dragged || p->reorder.dragging)
      p->queue_press = -1;
    else if (cheese_mouse_released(cheese, CHEESE_MOUSE_LEFT)) {
      player_play(p, p->queue[p->queue_press]);
      p->queue_press = -1;
    } else if (!p->reorder.down &&
               cheese_mouse_down(cheese, CHEESE_MOUSE_LEFT)) {
      p->queue_press = -1;
    }
  }

  if (p->reorder.dragging) {
    cheese_corners_t round = {6.0f, 6.0f, 6.0f, 6.0f};
    cheese_draw_rect_solid(cheese, round, p->reorder.gap_x, p->reorder.gap_y,
                           p->reorder.gap_w, 3.0f, pal->primary);

    i32 source = p->reorder.source;
    if (source >= 0 && (u32)source < p->queue_count &&
        p->queue[source] < p->track_count) {
      f32 gx = p->reorder.ghost_x;
      f32 gy = p->reorder.ghost_y;
      f32 gw = p->reorder.ghost_w;
      f32 gh = p->reorder.ghost_h;
      cheese_color_t edge = (pal->primary & 0x00FFFFFFu) | 0xE6000000u;
      cheese_color_t fill =
          (cheese_color_lerp(pal->surface_variant, pal->primary, 0.16f) &
           0x00FFFFFFu) |
          0xE6000000u;
      cheese_draw_rect_solid(cheese, round, gx, gy, gw, gh, edge);
      cheese_draw_rect_solid(cheese, round, gx + 1.0f, gy + 1.0f, gw - 2.0f,
                             gh - 2.0f, fill);
      player_queue_cells(cheese, p, pal, source, gx, gy, gh);
    }
  }

  if (overflowing) {
    cheese_push_style(cheese, p->styles.scrollbar);
    cheese_scrollbar(cheese, null, (cheese_semantics_t){.name = "Queue bar"},
                     x + w - 6.0f, y, 6.0f, h,
                     cheese_val_state(p->queue_scroll), h, content,
                     CHEESE_SCROLLBAR_VERTICAL);
    cheese_pop_style(cheese);
  }
}

//
//
//

/** @brief File extensions accepted by the music scanner. */
static const cstr *const player_audio_exts[] = {
    ".aac", ".aif", ".aiff", ".alac", ".ape",  ".flac", ".m4a",  ".m4b", ".mka",
    ".mp3", ".mp4", ".oga",  ".ogg",  ".opus", ".wav",  ".webm", ".wma", ".wv",
};

//
//
//

/**
 * @brief Check whether a filename has a common audio extension.
 *
 * @param name The file name.
 *
 * @return True when the extension is one the player scans.
 */
static b32 player_is_audio(const cstr *name) {
  const cstr *dot = strrchr(name, '.');
  if (!dot)
    return false;

  for (u32 i = 0; i < sizeof(player_audio_exts) / sizeof(*player_audio_exts);
       i++) {
    if (strcasecmp(dot, player_audio_exts[i]) == 0)
      return true;
  }
  return false;
}

//
//
//

/**
 * @brief Hash a path into a stable cover-art seed.
 *
 * @param text The path text.
 *
 * @return The mixed 32-bit value.
 */
static u32 player_hash_text(const cstr *text) {
  u32 hash = 2166136261u;
  while (*text) {
    hash ^= (u8)*text++;
    hash *= 16777619u;
  }
  return player_mix(hash);
}

//
//
//

/**
 * @brief Copy one optional metadata string into persistent storage.
 *
 * @param persistent The arena that owns the track strings.
 * @param text The source text, or null.
 *
 * @return The copied string, or null when the text is absent or empty.
 */
static const string *player_copy_meta(arena_t *persistent, const cstr *text) {
  if (!text || text[0] == '\0')
    return null;
  return string_from_cstr(persistent, text);
}

//
//
//

/**
 * @brief Join metadata name values with commas into persistent storage.
 *
 * @param persistent The arena that owns the track strings.
 * @param items The values to join, or null.
 * @param count Number of entries in @p items.
 *
 * @return The joined string, or null when no non-empty value exists.
 */
static const string *player_join_meta(arena_t *persistent, const cstr **items,
                                      u32 count) {
  u64 len = 0;
  u32 used = 0;
  for (u32 i = 0; i < count; i++) {
    const cstr *item = items ? items[i] : null;
    if (!item || item[0] == '\0')
      continue;
    len += (u64)strlen(item) + (used ? 2u : 0u);
    used++;
  }
  if (used == 0)
    return null;

  char *buffer = arena_alloc(persistent, char, len + 1u);
  if (!buffer)
    return null;

  u64 at = 0;
  used = 0;
  for (u32 i = 0; i < count; i++) {
    const cstr *item = items ? items[i] : null;
    if (!item || item[0] == '\0')
      continue;
    if (used++) {
      buffer[at++] = ',';
      buffer[at++] = ' ';
    }
    u64 item_len = (u64)strlen(item);
    memcpy(buffer + at, item, item_len);
    at += item_len;
  }
  buffer[at] = '\0';
  return string_from_cstr(persistent, buffer);
}

//
//
//

/**
 * @brief Scan `music/` for audio files and probe their metadata.
 * @details Uses ham's metadata probe to verify each candidate and read its
 * title, artists, album, genre, date, lyrics, codec, format, and embedded
 * artwork count. Unsupported or unreadable files are skipped; the resulting
 * tracks are sorted by title.
 *
 * @param p The player state receiving the tracks.
 * @param persistent The arena that owns the track strings.
 *
 * @return The number of tracks discovered, at most @ref PLAYER_TRACK_MAX.
 */
static u32 player_scan(example_player_t *p, arena_t *persistent) {
  const string *dir = string_from_cstr(persistent, "music");
  dir_entry_t *entries = list_dir(persistent, dir);
  if (!entries) {
    cheese_log_warning("ham: could not read music/ directory");
    return 0;
  }

  arena_t *probe = arena_new(MiB(64), MiB(1));
  u32 count = 0;
  u64 entry_count = da_len(entries);

  for (u64 i = 0; i < entry_count && count < PLAYER_TRACK_MAX; i++) {
    if (entries[i].is_dir)
      continue;
    const cstr *name = string_to_cstr(entries[i].name);
    if (!player_is_audio(name))
      continue;

    const string *path = path_join(persistent, dir, entries[i].name);
    ham_source_t source;
    ham_error_t err = {0};
    if (!ham_source_init_path(&source, string_to_cstr(path), &err))
      continue;

    ham_metadata_t meta = {0};
    b32 ok = ham_metadata_probe(probe, &source, &meta, &err);
    if (!ok || meta.technical.sample_rate == 0) {
      arena_clear(probe);
      continue;
    }

    const string *stem = path_stem(persistent, entries[i].name);
    if (!stem) {
      arena_clear(probe);
      continue;
    }

    const string *title = player_copy_meta(persistent, meta.known.title);
    const string *artist = player_join_meta(persistent, meta.known.artists,
                                            meta.known.artist_count);
    const string *album = player_copy_meta(persistent, meta.known.album);
    const string *genre =
        player_join_meta(persistent, meta.known.genres, meta.known.genre_count);
    const string *date = player_copy_meta(
        persistent,
        meta.known.date ? meta.known.date : meta.known.original_date);
    const string *lyrics = player_copy_meta(persistent, meta.known.lyrics);
    const cstr *codec = meta.technical.codec && meta.technical.codec[0]
                            ? meta.technical.codec
                            : "unknown";

    player_track_t *t = &p->tracks[count++];
    t->title = title ? title : stem;
    t->path = path;
    t->artist = artist;
    t->album = album;
    t->genre = genre;
    t->date = date;
    t->lyrics = lyrics;
    t->codec = string_to_cstr(string_from_cstr(persistent, codec));
    t->sample_rate = meta.technical.sample_rate;
    t->channels = meta.technical.channels;
    t->bit_rate = meta.technical.bit_rate;
    t->artwork_count = meta.artwork_count;
    t->has_duration = meta.technical.has_duration;
    t->duration = meta.technical.has_duration
                      ? (f64)meta.technical.duration_frames /
                            (f64)meta.technical.sample_rate
                      : 0.0;
    t->seed = player_hash_text(string_to_cstr(path));
    arena_clear(probe);
  }

  arena_free(probe);

  for (u32 i = 1; i < count; i++) {
    player_track_t key = p->tracks[i];
    u32 j = i;
    while (j > 0 && strcasecmp(string_to_cstr(p->tracks[j - 1].title),
                               string_to_cstr(key.title)) > 0) {
      p->tracks[j] = p->tracks[j - 1];
      j--;
    }
    p->tracks[j] = key;
  }

  return count;
}

//
//
//

void player_init(example_player_t *p, cheese_t *cheese, arena_t *persistent,
                 cheese_state_store_t *store, cheese_font_t *font) {
  p->persistent = persistent;
  p->cheese = cheese;
  p->store = store;
  p->font = font;
  p->track = cheese_state_u32(store, "player/track", 0);
  p->position = cheese_state_f64(store, "player/position", 0.0);
  p->playing = cheese_state_b32(store, "player/playing", false);
  p->queue_scroll = cheese_state_f32(store, "player/queue/scroll", 0.0f);
  p->tab = cheese_state_i32(store, "player/tab", 0);

  cheese_anim_state_init(&p->anims, persistent);
  cheese_anim_marquee_init(&p->marquee, 34.0f, 48.0f);
  cheese_anim_marquee_init(&p->subtitle_marquee, 28.0f, 48.0f);

  p->track_count = player_scan(p, persistent);
  p->queue_count = p->track_count;
  for (u32 i = 0; i < p->queue_count; i++)
    p->queue[i] = i;
  p->queue_press = -1;

  if (htils_mutex_init(&p->art_mutex)) {
    if (htils_cond_init(&p->art_cond)) {
      if (htils_thread_start(&p->art_thread, player_art_worker, p))
        p->art_thread_started = true;
      else
        htils_cond_destroy(&p->art_cond);
    }

    if (!p->art_thread_started)
      htils_mutex_destroy(&p->art_mutex);
  }

  p->sub_track = cheese_state_subscribe(p->track, player_track_changed, p);
}

void player_tick(example_player_t *p, f32 dt) {
  (void)dt;
  if (p->seeking || !p->player || !p->has_opened)
    return;

  ham_player_status_t status = {0};
  if (!ham_player_state(p->player, &status))
    return;

  u32 track = cheese_state_get_u32(p->track);
  if (track < p->track_count && status.has_duration && status.sample_rate > 0) {
    p->tracks[track].has_duration = true;
    p->tracks[track].duration =
        (f64)status.duration_frames / (f64)status.sample_rate;
  }

  if (status.state == HAM_PLAYER_ERROR && status.error.message)
    p->error = status.error.message;

  if (status.state == HAM_PLAYER_ENDED) {
    if (!p->ended_handled) {
      p->ended_handled = true;
      if (p->queue_count > 1) {
        player_step(p, 1);
      } else {
        ham_error_t err = {0};
        if (ham_player_seek(p->player, 0, &err) &&
            ham_player_play(p->player, &err)) {
          p->ended_handled = false;
          p->error = null;
          cheese_state_set_f64(p->position, 0.0);
          cheese_state_set_b32(p->playing, true);
        } else {
          p->error = err.message ? err.message : "could not restart";
          cheese_state_set_b32(p->playing, false);
        }
      }
    }
    return;
  }

  p->ended_handled = false;
  cheese_state_set_f64(p->position, status.position_seconds);
  cheese_state_set_b32(p->playing, status.state == HAM_PLAYER_PLAYING);
}

void player_draw(cheese_t *cheese, example_player_t *p) {
  cheese_anim_state_begin(&p->anims);
  cheese_anim_state_tick(cheese, &p->anims, cheese_delta_time(cheese));
  if (!cheese_theme_palette(cheese)) {
    cheese_theme_t dark = cheese_theme_dark();
    cheese_theme_apply(cheese, &dark);
  }

  const cheese_theme_t *pal = cheese_theme_palette(cheese);
  f32 win_w = cheese_window_width(cheese);
  f32 win_h = cheese_window_height(cheese);

  u32 track = cheese_state_bind_u32(p->track);
  if (track >= p->track_count)
    track = 0;

  f64 pos = cheese_state_bind_f64(p->position);
  b32 playing = cheese_state_bind_b32(p->playing);
  i32 tab = cheese_state_bind_i32(p->tab);

  if (playing)
    cheese_request_frame(cheese);

  player_styles_update(cheese, p, pal);
  player_shortcuts(cheese, p);

  cheese_draw_bg(cheese, &p->styles.page, 0.0f, 0.0f, win_w, win_h,
                 pal->background, 0, 1.0f);

  if (p->track_count == 0) {
    string_slice empty = HTILS_STR_SLICE("Place audio files in music/.");
    f32 empty_h = cheese_text_line_height(cheese, &p->styles.body, p->font);
    f32 empty_w = htils_max(0.0f, win_w - PLAYER_MARGIN * 2.0f);
    cheese_draw_text_box(cheese, &p->styles.body, PLAYER_MARGIN,
                         (win_h - empty_h) * 0.5f, empty_w, empty_h, &empty,
                         p->font, pal->on_surface_variant, CHEESE_ALIGN_CENTER,
                         CHEESE_ALIGN_CENTER);
    return;
  }

  player_art_sync(cheese, p, track);

  const player_track_t *t = &p->tracks[track];
  f32 left_x = PLAYER_MARGIN;
  f32 cover_x = left_x + (PLAYER_COLUMN_W - PLAYER_COVER_SIZE) * 0.5f;
  f32 cover_y = 56.0f;
  player_draw_cover(cheese, p, cover_x, cover_y, PLAYER_COVER_SIZE);

  f32 title_base = cover_y + PLAYER_COVER_SIZE + 46.0f;
  const cheese_style_t *title_style = &p->styles.title;

  string_slice title = HTILS_STR_SLICE(string_to_cstr(t->title));
  f32 title_w = cheese_text_measure(cheese, title_style, p->font, &title);
  f32 title_h = cheese_text_line_height(cheese, title_style, p->font);
  cheese_push_style(cheese, *title_style);
  cheese_push_clip(cheese, left_x, title_base - title_h, PLAYER_COLUMN_W,
                   title_h + 6.0f);
  if (p->marquee_track != track) {
    cheese_anim_marquee_init(&p->marquee, 34.0f, 48.0f);
    cheese_anim_marquee_init(&p->subtitle_marquee, 28.0f, 48.0f);
    p->marquee_track = track;
  }

  cheese_anim_marquee_tick(cheese, &p->marquee, title_w, PLAYER_COLUMN_W);
  cheese_anim_marquee_draw(cheese, &p->marquee, left_x, title_base, &title,
                           p->font, pal->on_surface, title_w);

  cheese_pop_clip(cheese);
  cheese_pop_style(cheese);

  const cheese_style_t *meta = &p->styles.value;

  f32 meta_h = cheese_text_line_height(cheese, meta, p->font);
  cstr subtitle[160];
  if (p->error)
    snprintf(subtitle, sizeof subtitle, "Error: %s", p->error);
  else if (t->artist && t->album)
    snprintf(subtitle, sizeof subtitle, "%s - %s", string_to_cstr(t->artist),
             string_to_cstr(t->album));
  else if (t->artist)
    snprintf(subtitle, sizeof subtitle, "%s", string_to_cstr(t->artist));
  else
    snprintf(subtitle, sizeof subtitle, "%s - %u Hz", t->codec, t->sample_rate);

  string_slice subtitle_text = HTILS_STR_SLICE(subtitle);
  f32 subtitle_top = title_base + 6.0f;
  f32 subtitle_w = cheese_text_measure(cheese, meta, p->font, &subtitle_text);
  f32 subtitle_base =
      subtitle_top + cheese_text_baseline_offset(cheese, meta, p->font);
  cheese_push_style(cheese, *meta);
  cheese_push_clip(cheese, left_x, subtitle_top, PLAYER_COLUMN_W, meta_h);
  cheese_anim_marquee_tick(cheese, &p->subtitle_marquee, subtitle_w,
                           PLAYER_COLUMN_W);
  cheese_anim_marquee_draw(cheese, &p->subtitle_marquee, left_x, subtitle_base,
                           &subtitle_text, p->font, pal->on_surface_variant,
                           subtitle_w);
  cheese_pop_clip(cheese);
  cheese_pop_style(cheese);

  f32 seek_y = title_base + 44.0f;
  player_seek(cheese, p, pal, left_x, seek_y, PLAYER_COLUMN_W, (f32)t->duration,
              pos);

  f32 clock_h = cheese_text_line_height(cheese, &p->styles.small, p->font);
  cstr elapsed[16];
  cstr total[16];

  player_time(pos, elapsed, sizeof elapsed);
  player_time(t->duration, total, sizeof total);

  string_slice elapsed_view = HTILS_STR_SLICE(elapsed);
  string_slice total_view = HTILS_STR_SLICE(total);
  cheese_draw_text_box(cheese, &p->styles.small, left_x, seek_y + 20.0f,
                       PLAYER_COLUMN_W, clock_h, &elapsed_view, p->font,
                       pal->on_surface_variant, CHEESE_ALIGN_START,
                       CHEESE_ALIGN_START);

  cheese_draw_text_box(cheese, &p->styles.small, left_x, seek_y + 20.0f,
                       PLAYER_COLUMN_W, clock_h, &total_view, p->font,
                       pal->on_surface_variant, CHEESE_ALIGN_END,
                       CHEESE_ALIGN_START);

  f32 transport_x =
      left_x + (PLAYER_COLUMN_W - (PLAYER_TRANSPORT * 4.0f + 42.0f)) * 0.5f;
  f32 transport_y = seek_y + 54.0f;
  f32 step = PLAYER_TRANSPORT + 14.0f;
  if (player_transport_button(cheese, p, "transport/prev", "Previous",
                              transport_x, transport_y, PLAYER_TRANSPORT,
                              PLAYER_ICON_PREV, false))
    player_step(p, -1);

  if (player_transport_button(
          cheese, p, "transport/toggle", playing ? "Pause" : "Play",
          transport_x + step, transport_y, PLAYER_TRANSPORT,
          playing ? PLAYER_ICON_PAUSE : PLAYER_ICON_PLAY, true))
    player_toggle(p);

  if (player_transport_button(cheese, p, "transport/stop", "Stop",
                              transport_x + step * 2.0f, transport_y,
                              PLAYER_TRANSPORT, PLAYER_ICON_STOP, false))
    player_stop(p);

  if (player_transport_button(cheese, p, "transport/next", "Next",
                              transport_x + step * 3.0f, transport_y,
                              PLAYER_TRANSPORT, PLAYER_ICON_NEXT, false))
    player_step(p, 1);

  f32 right_x = left_x + PLAYER_COLUMN_W + PLAYER_COLUMN_GAP;
  f32 right_w = htils_max(220.0f, win_w - right_x - PLAYER_MARGIN);

  f32 panel_y = 56.0f + 52.0f;
  f32 panel_h = htils_max(120.0f, win_h - panel_y - PLAYER_MARGIN);

  static const cstr *const tab_labels[] = {"Queue", "Lyrics", "Info"};
  i32 selected = cheese_tab_bar(
      cheese, "player-tabs", (cheese_semantics_t){.name = "Player panels"},
      right_x, 56.0f, right_w, 40.0f, cheese_val_state(p->tab), tab_labels, 3,
      p->font);
  if (selected != tab)
    cheese_state_set_i32(p->tab, selected);
  tab = selected;
  cheese_draw_bg(cheese, &p->styles.surface, right_x, panel_y, right_w, panel_h,
                 p->styles.surface.bg_color, 0, 1.0f);

  f32 pad = 12.0f;
  if (tab == 0)
    player_draw_queue(cheese, p, pal, right_x + pad, panel_y + pad,
                      right_w - pad * 2.0f, panel_h - pad * 2.0f);
  else if (tab == 1)
    player_draw_lyrics(cheese, p, pal, right_x + pad * 2.0f,
                       panel_y + pad * 2.0f, right_w - pad * 4.0f,
                       panel_h - pad * 4.0f, track);
  else
    player_draw_info(cheese, p, pal, right_x + pad * 2.0f, panel_y + pad,
                     right_w - pad * 4.0f, track);

  if (p->detail.open) {
    f32 pw = 420.0f;
    f32 ph = 380.0f;
    f32 px = (win_w - pw) * 0.5f;
    f32 py = (win_h - ph) * 0.5f;
    cheese_overlay_modal(cheese, "player-scrim", px, py, pw, ph,
                         player_detail_draw, p);
  }
}

void player_destroy(cheese_t *cheese, example_player_t *p) {
  if (!p)
    return;

  cheese_state_unsubscribe(p->track, p->sub_track);
  if (p->art_thread_started) {
    htils_mutex_lock(&p->art_mutex);
    p->art_stop = true;
    htils_cond_broadcast(&p->art_cond);
    htils_mutex_unlock(&p->art_mutex);
    htils_thread_join(&p->art_thread);
    p->art_thread_started = false;
    htils_cond_destroy(&p->art_cond);
    htils_mutex_destroy(&p->art_mutex);
  }

  if (p->player) {
    ham_player_destroy(p->player);
    p->player = null;
  }

  if (p->art.id != 0) {
    cheese_texture_destroy(cheese, p->art);
    p->art.id = 0;
  }
}
