#ifndef EXAMPLES_APPS_PLAYER_H
#define EXAMPLES_APPS_PLAYER_H

/***********************************/

#include <htils/basictypes.h>
#include <htils/string.h>
#include <htils/thread.h>

#include <cheese.h>
#include <ham.h>

#include "../animations.h"
#include "ham/types.h"

/***********************************/

/** @brief How many audio files the player can list. */
#define PLAYER_TRACK_MAX 128

/** @brief Style class of the output configuration fields. */
#define PLAYER_OUTPUT_CLASS "player-output-field"

/** @brief Tap ring capacity in output frames. */
#define PLAYER_TAP_FRAMES 2048u

/** @brief Real transform length for the spectrum view. */
#define PLAYER_FFT_SIZE 1024u

/** @brief Number of spectrum bars drawn by the scope view. */
#define PLAYER_SPECTRUM_BARS 32u

//
//
//

/** @brief Named styles for the player app, refreshed once per frame. */
typedef struct {
  cheese_style_t page;             /**< Window background. */
  cheese_style_t surface;          /**< Right-hand panel surface. */
  cheese_style_t dialog;           /**< Now-playing detail panel surface. */
  cheese_style_t header;           /**< Queue header measurement style. */
  cheese_style_t small;            /**< 13 px metadata text. */
  cheese_style_t value;            /**< 15 px values and controls. */
  cheese_style_t value_rtl;        /**< 15 px value in RTL reading order. */
  cheese_style_t lyric;            /**< 20 px lyric line. */
  cheese_style_t lyric_rtl;        /**< 20 px lyric line in RTL order. */
  cheese_style_t detail_title;     /**< 22 px detail title. */
  cheese_style_t detail_title_rtl; /**< 22 px detail title in RTL order. */
  cheese_style_t title;            /**< 24 px main title. */
  cheese_style_t title_rtl;        /**< 24 px main title in RTL order. */
  cheese_style_t body;             /**< 16 px lyrics placeholder. */
  cheese_style_t detail_body;      /**< 14 px detail body. */
  cheese_style_t detail_body_rtl;  /**< 14 px detail body in RTL order. */
  cheese_style_t underline; /**< Underline decoration for the current lyric. */
  cheese_style_t progress;  /**< Seek bar skin. */
  cheese_style_t scrollbar; /**< Queue scrollbar skin. */
  cheese_style_t queue_current; /**< Playing queue row fill. */
  cheese_style_t queue_hover;   /**< Hovered queue row fill. */
  cheese_style_t tip;           /**< Tooltip surface class. */
  cheese_style_t scrim;         /**< Detail modal scrim class. */
  cheese_style_t tabs;          /**< Tab bar class. */
  cheese_style_t queue_list;    /**< Queue list class. */
  cheese_style_t queue_head;    /**< Queue header divider class. */
  cheese_style_t output_field;  /**< Output configuration field class. */
} example_player_styles_t;

//
//
//

/**
 * @brief One audio file discovered in the player's music directory.
 */
typedef struct {
  const string *title;  /**< Metadata title, or the file stem. */
  const string *path;   /**< Path passed to @ref ham_source_init_path. */
  const string *artist; /**< Joined artist names, or null. */
  const string *album;  /**< Album title, or null. */
  const string *genre;  /**< Joined genre names, or null. */
  const string *date;   /**< Date or year text, or null. */
  const string *lyrics; /**< Lyrics text, or null. */
  const cstr *codec;    /**< Codec name reported by ham. */
  u32 sample_rate;      /**< Native sample rate in Hz. */
  u32 channels;         /**< Native channel count. */
  u32 bit_rate;         /**< Native bit rate in bits per second, or zero. */
  u32 artwork_count;    /**< Embedded artwork entries reported by ham. */
  f64 duration;         /**< Duration in seconds, or zero when unknown. */
  b32 has_duration;     /**< True when @c duration is meaningful. */
  u32 seed;             /**< Seed for the generated cover art. */
} player_track_t;

//
//
//

/**
 * @brief Caller-owned state of the player example app.
 * @details Scans `music/` for audio files, probes their metadata with ham, and
 * plays the selected file through @ref ham_player_t and its PipeWire output.
 * The playing track is held in `player/track`, while the queue is a mutable
 * array of track ids, so reordering the queue never changes which track plays.
 */
typedef struct {
  arena_t *persistent;         /**< Arena that owns strings and app state. */
  cheese_t *cheese;            /**< The cheese instance, for frame wakeups. */
  cheese_state_store_t *store; /**< The frame's value store. */
  cheese_font_t *font;         /**< The window font. */
  cheese_state_t *track;       /**< `player/track`, the track id. */
  cheese_state_t *position;    /**< `player/position`, seconds elapsed. */
  cheese_state_t *playing;     /**< `player/playing`, the transport latch. */
  cheese_state_t *volume;      /**< `player/volume`, linear gain 0..1. */
  cheese_state_t *latency_offset; /**< `player/latency_ms`, milliseconds. */
  cheese_state_t *latency_auto;   /**< `player/latency/auto`, auto toggle. */
  cheese_state_t *latency_input;  /**< `player/latency/input`, text field. */
  cheese_state_t *pregain;    /**< `player/pregain`, normalized -24..24 dB. */
  cheese_state_t *replaygain; /**< `player/replaygain`, mode 0..2. */
  cheese_state_t *prevent_clipping; /**< `player/clipping`, clip guard. */
  cheese_state_t *crossfade;     /**< `player/crossfade`, normalized 0..5 s. */
  cheese_state_t *queue_scroll;  /**< `player/queue/scroll`, queue offset. */
  cheese_state_t *tab;           /**< `player/tab`, the selected panel. */
  cheese_state_t *output_app;    /**< `player/output/app`, app name text. */
  cheese_state_t *output_stream; /**< `player/output/stream`, stream text. */
  cheese_state_t
      *output_target_index; /**< `player/output/target`, sink index. */
  cheese_text_input_t output_app_state;    /**< App name field state. */
  cheese_text_input_t output_stream_state; /**< Stream name field state. */
  cheese_text_input_t latency_input_state; /**< Latency field state. */
  cheese_popup_t output_target_popup;      /**< Target sink dropdown state. */
  cheese_popup_t replaygain_popup;         /**< ReplayGain dropdown state. */
  ham_sink_list_t sinks;                   /**< Queried PipeWire sinks. */
  cstr output_message[512];     /**< Last output switch result text. */
  b32 output_message_error;     /**< True when @c output_message is an error. */
  cstr processing_message[256]; /**< Last processing apply result text. */
  b32 processing_message_error; /**< True when @c processing_message is an
                                   error. */
  cheese_anim_state_t anims;    /**< Transport hover channels. */
  cheese_anim_marquee_t marquee; /**< The now-playing title scroller. */
  cheese_anim_marquee_t
      subtitle_marquee;      /**< The now-playing subtitle scroller. */
  cheese_texture_t art;      /**< The current track's cover. */
  u32 art_track;             /**< The track id the cover belongs to. */
  b32 art_ready;             /**< A cover has been uploaded. */
  htils_thread_t art_thread; /**< Background artwork decode thread. */
  htils_mutex_t art_mutex;   /**< Protects the artwork request handoff. */
  htils_cond_t art_cond;     /**< Wakes the artwork worker on requests. */
  b32 art_thread_started;    /**< True when @c art_thread is joinable. */
  b32 art_stop;              /**< Tells the artwork worker to exit. */
  u32 art_request_seq;       /**< Latest requested artwork sequence. */
  u32 art_request_track;     /**< Track id paired with @c art_request_seq. */
  u32 art_handled_seq;       /**< Last sequence the worker consumed. */
  b32 art_result_ready;      /**< True while a result is waiting to upload. */
  u32 art_result_track;      /**< Track id paired with the ready result. */
  u8 *art_result_pixels;     /**< Worker-owned 512 px RGBA result pixels. */
  u32 marquee_track;         /**< The track the marquee was reset for. */
  player_track_t tracks[PLAYER_TRACK_MAX]; /**< Scanned tracks. */
  u32 track_count;                         /**< Number of scanned tracks. */
  arena_t *player_arena;         /**< Resettable arena that owns the player. */
  ham_player_t *player;          /**< Player created lazily on first play. */
  ham_player_status_t status;    /**< Last polled player snapshot. */
  u32 output_rate;               /**< Output sample rate in Hz. */
  u32 output_channels;           /**< Output channel count. */
  u32 opened_track;              /**< Track id currently open in the player. */
  b32 has_opened;                /**< A track is open in the player. */
  b32 ended_handled;             /**< The current track's end was handled. */
  b32 seeking;                   /**< The seek slider is being dragged. */
  u64 seek_frame;                /**< Last frame sent for the active drag. */
  b32 seek_frame_valid;          /**< True once @c seek_frame was sent. */
  u32 next_track;                /**< Queued next catalogue id. */
  b32 next_queued;               /**< True while a next track is queued. */
  u64 last_position;             /**< Previous native position in frames. */
  b32 suppress_track_restart;    /**< True during a gapless track switch. */
  ham_fft_t *fft;                /**< Real FFT plan for the scope view. */
  f32 *tap_scratch;              /**< Interleaved tap read buffer. */
  f32 fft_mono[PLAYER_FFT_SIZE]; /**< Windowed mono transform input. */
  ham_complex_t fft_bins[PLAYER_FFT_SIZE / 2u + 1u]; /**< FFT output bins. */
  f32 spectrum[PLAYER_SPECTRUM_BARS]; /**< Smoothed bar magnitudes. */
  const cstr *error;                  /**< Last player error, or null. */
  u32 queue[PLAYER_TRACK_MAX];        /**< Track ids, in play order. */
  u32 queue_count;                    /**< Number of ids in the queue. */
  cheese_drag_reorder_t reorder;      /**< The queue's drag-to-reorder state. */
  i32 queue_press;             /**< Queue row pressed for a click, or -1. */
  cheese_table_t queue_header; /**< The playlist header's press state. */
  f32 queue_col_x[4];          /**< Playlist column offsets, 0 .. width. */
  f32 queue_widths[3];         /**< Playlist widths the header drag edits. */
  f32 queue_fit_w;       /**< Playlist width the columns were fitted to. */
  cheese_tooltip_t tip;  /**< The transport tooltip. */
  cheese_popup_t detail; /**< The now-playing detail popup. */
  u64 sub_track;         /**< The `player/track` subscription. */
  example_player_styles_t styles; /**< App-local style table. */
} example_player_t;

//
//
//

/**
 * @brief Initialise the player's state, music directory queue and bindings.
 * @details Creates the bound values, scans `music/` relative to the working
 * directory, probes each supported audio file with ham's metadata probe, fills
 * the queue with the discovered tracks, and subscribes to `player/track` so
 * selecting a track opens and starts it.
 *
 * @param p The state to initialise.
 * @param cheese The cheese instance used to request redraws.
 * @param persistent The app's persistent arena, which owns strings, tracks,
 * and animation channels.
 * @param store The frame's value store.
 * @param font The window font.
 */
void player_init(example_player_t *p, cheese_t *cheese, arena_t *persistent,
                 cheese_state_store_t *store, cheese_font_t *font);

//
//
//

/**
 * @brief Poll ham playback and advance the UI state by one frame.
 * @details Copies the player's position, duration, and playing state into the
 * bound values, and advances to the next queue entry when a track ends.
 *
 * @param p The player state.
 * @param dt The frame's delta time in seconds.
 */
void player_tick(example_player_t *p, f32 dt);

//
//
//

/**
 * @brief Draw one frame of the player.
 * @details The left column carries the square cover, title, subtitle, seek
 * bar, and transport; the right column switches between the queue, the lyrics,
 * the track's metadata, and the PipeWire output controls. Clicking the cover
 * opens the now-playing detail.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 */
void player_draw(cheese_t *cheese, example_player_t *p);

//
//
//

/**
 * @brief Release the player's cover texture, ham player, and subscriptions.
 *
 * @param cheese The frame's cheese context.
 * @param p The player state.
 */
void player_destroy(cheese_t *cheese, example_player_t *p);

//
//
//

#endif // !EXAMPLES_APPS_PLAYER_H
