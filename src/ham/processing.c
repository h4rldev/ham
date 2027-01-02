/***********************************/

#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>

#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/metadata.h>
#include <ham/processing.h>
#include <ham/types.h>

/***********************************/

#define HAM_PROCESSING_PREGAIN_DB_MIN (-120.0f)
#define HAM_PROCESSING_PREGAIN_DB_MAX 24.0f

//
//
//

/**
 * @brief Parse a finite number with optional surrounding space and dB suffix.
 *
 * @param text Null-terminated tag text.
 * @param out Receives the parsed value.
 *
 * @return True when @p text is valid, false otherwise.
 */
static b32 processing_parse_number(const cstr *text, f32 *out) {
  if (!text || !out)
    return false;

  const cstr *start = text;
  while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
    start++;

  if (*start != '+' && *start != '-' && *start != '.' &&
      (*start < '0' || *start > '9'))
    return false;

  errno = 0;
  cstr *end = null;
  f32 value = strtof(start, &end);
  if (end == start || errno == ERANGE || !isfinite(value))
    return false;

  while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
    end++;

  if (*end != '\0') {
    if ((*end != 'd' && *end != 'D') || (end[1] != 'b' && end[1] != 'B'))
      return false;

    end += 2;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
      end++;
    if (*end != '\0')
      return false;
  }

  *out = value;
  return true;
}

//
//
//

/**
 * @brief Read the first value of a normalized metadata tag as a number.
 *
 * @param metadata Metadata snapshot, or null.
 * @param key Normalized tag key.
 * @param out Receives the parsed value.
 *
 * @return True when the tag exists and parses as a finite number.
 */
static b32 processing_tag_number(const ham_metadata_t *metadata,
                                 const cstr *key, f32 *out) {
  if (!metadata || !key || !out)
    return false;

  const ham_tag_values_t *values = ham_metadata_tag(metadata, key);
  if (!values || values->count == 0u || !values->values || !values->values[0])
    return false;

  return processing_parse_number(values->values[0], out);
}

//
//
//

/**
 * @brief Read a ReplayGain dB tag as a usable linear gain.
 *
 * @param metadata Metadata snapshot, or null.
 * @param key Normalized gain tag key.
 * @param gain Receives the linear gain.
 *
 * @return True when the tag is valid and converts to a positive f32.
 */
static b32 processing_tag_gain(const ham_metadata_t *metadata, const cstr *key,
                               f32 *gain) {
  if (!gain)
    return false;

  f32 db = 0.0f;
  if (!processing_tag_number(metadata, key, &db))
    return false;

  f64 linear = pow(10.0, (f64)db / 20.0);
  if (!isfinite(linear) || linear <= 0.0 || linear > (f64)FLT_MAX)
    return false;

  f32 converted = (f32)linear;
  if (!(converted > 0.0f) || !isfinite(converted))
    return false;

  *gain = converted;
  return true;
}

//
//
//

/**
 * @brief Read a positive ReplayGain peak tag.
 *
 * @param metadata Metadata snapshot, or null.
 * @param key Normalized peak tag key.
 * @param peak Receives the peak value.
 *
 * @return True when the tag is valid and positive.
 */
static b32 processing_tag_peak(const ham_metadata_t *metadata, const cstr *key,
                               f32 *peak) {
  if (!peak)
    return false;

  f32 value = 0.0f;
  if (!processing_tag_number(metadata, key, &value) || !(value > 0.0f))
    return false;

  *peak = value;
  return true;
}

//
//
//

/**
 * @brief Select a ReplayGain linear gain and matching peak for one mode.
 *
 * @param metadata Metadata snapshot, or null.
 * @param mode Requested ReplayGain mode.
 * @param has_peak Receives true when @p peak is valid.
 * @param peak Receives the selected peak, zero when absent.
 *
 * @return Selected linear gain, or 1.0 when tags are absent.
 */
static f32 processing_select_gain(const ham_metadata_t *metadata,
                                  ham_replaygain_mode_t mode, b32 *has_peak,
                                  f32 *peak) {
  *has_peak = false;
  *peak = 0.0f;
  if (!metadata || mode == HAM_REPLAYGAIN_OFF)
    return 1.0f;

  const cstr *gain_key = mode == HAM_REPLAYGAIN_TRACK ? "replaygain_track_gain"
                                                      : "replaygain_album_gain";
  const cstr *peak_key = mode == HAM_REPLAYGAIN_TRACK ? "replaygain_track_peak"
                                                      : "replaygain_album_peak";
  const cstr *other_gain = mode == HAM_REPLAYGAIN_TRACK
                               ? "replaygain_album_gain"
                               : "replaygain_track_gain";
  const cstr *other_peak = mode == HAM_REPLAYGAIN_TRACK
                               ? "replaygain_album_peak"
                               : "replaygain_track_peak";

  f32 gain = 1.0f;
  if (processing_tag_gain(metadata, gain_key, &gain)) {
    if (processing_tag_peak(metadata, peak_key, peak))
      *has_peak = true;

    return gain;
  }

  if (processing_tag_gain(metadata, other_gain, &gain)) {
    if (processing_tag_peak(metadata, other_peak, peak))
      *has_peak = true;

    return gain;
  }

  return 1.0f;
}

//
//
//

b32 ham_processing_resolve(ham_processing_t *out,
                           const ham_processing_config_t *cfg,
                           const ham_metadata_t *metadata, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "processing output is null");
    return false;
  }

  *out = (ham_processing_t){0};
  if (!cfg) {
    ham_error_set(err, "processing config is null");
    return false;
  }

  if (!(cfg->pregain_db >= HAM_PROCESSING_PREGAIN_DB_MIN &&
        cfg->pregain_db <= HAM_PROCESSING_PREGAIN_DB_MAX)) {
    ham_error_set(err, "processing pregain is out of range");
    return false;
  }

  if (cfg->replaygain != HAM_REPLAYGAIN_OFF &&
      cfg->replaygain != HAM_REPLAYGAIN_TRACK &&
      cfg->replaygain != HAM_REPLAYGAIN_ALBUM) {
    ham_error_set(err, "processing replaygain mode is invalid");
    return false;
  }

  f64 pregain = pow(10.0, (f64)cfg->pregain_db / 20.0);
  if (!isfinite(pregain) || pregain <= 0.0 || pregain > (f64)FLT_MAX) {
    ham_error_set(err, "processing pregain conversion failed");
    return false;
  }

  b32 has_peak = false;
  f32 peak = 0.0f;
  f64 replaygain =
      (f64)processing_select_gain(metadata, cfg->replaygain, &has_peak, &peak);
  f64 total = pregain * replaygain;
  if (!isfinite(total) || total > (f64)FLT_MAX) {
    replaygain = 1.0;
    total = pregain;
  }

  b32 prevent = cfg->prevent_clipping ? true : false;
  if (prevent && has_peak && peak > 0.0f) {
    f64 limit = 1.0 / (f64)peak;
    if (total > limit)
      replaygain = limit / pregain;
  }

  out->pregain_gain = (f32)pregain;
  out->replaygain_gain = (f32)replaygain;
  out->prevent_clipping = prevent;
  return true;
}

void ham_processing_apply(const ham_processing_t *proc, f32 *samples,
                          u32 frames, u32 channels) {
  if (!proc || !samples || frames == 0u || channels == 0u)
    return;

  b32 has_gain = proc->pregain_gain != 1.0f || proc->replaygain_gain != 1.0f;
  if (!has_gain && !proc->prevent_clipping)
    return;

  u64 count = (u64)frames * (u64)channels;
  for (u64 i = 0; i < count; i++) {
    f32 value = samples[i];
    if (proc->pregain_gain != 1.0f)
      value *= proc->pregain_gain;
    if (proc->replaygain_gain != 1.0f)
      value *= proc->replaygain_gain;
    if (proc->prevent_clipping) {
      if (value > 1.0f)
        value = 1.0f;
      else if (value < -1.0f)
        value = -1.0f;
    }

    samples[i] = value;
  }
}
