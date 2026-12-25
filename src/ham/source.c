/***********************************/

#include <ham/error.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

/** @brief Lowercase an ASCII letter, leaving other bytes unchanged. */
static u8 source_ascii_lower(u8 c) {
  if (c >= 'A' && c <= 'Z')
    return (u8)(c + ('a' - 'A'));
  return c;
}

//
//
//

/**
 * @brief Check whether a string starts with an ASCII prefix, ignoring case.
 *
 * @param text The string to inspect.
 * @param prefix Lowercase ASCII prefix to compare.
 * @param size Number of bytes to compare.
 *
 * @return True when the prefix matches.
 */
static b32 source_prefix_ci(const cstr *text, const cstr *prefix, size_t size) {
  for (size_t i = 0; i < size; i++) {
    if (!text[i] || source_ascii_lower((u8)text[i]) != (u8)prefix[i])
      return false;
  }
  return true;
}

//
//
//

/**
 * @brief Validate an HTTP(S) URL string and its length cap.
 *
 * @param url Borrowed URL string, or null.
 *
 * @return True when the URL is valid HTTP(S) text.
 */
static b32 source_url_valid(const cstr *url) {
  if (!url)
    return false;

  size_t length = 0;
  while (url[length]) {
    if (length + 1 >= HAM_SOURCE_URL_MAX)
      return false;
    u8 c = (u8)url[length];
    if (c <= 0x20 || c >= 0x7f)
      return false;
    length++;
  }

  if (length == 0)
    return false;
  if (length > 7 && source_prefix_ci(url, "http://", 7))
    return true;
  return length > 8 && source_prefix_ci(url, "https://", 8);
}

//
//
//

/**
 * @brief Check whether a byte is a valid HTTP header-name token byte.
 *
 * @param c Byte to inspect.
 *
 * @return True for ASCII token characters.
 */
static b32 source_token_char(u8 c) {
  if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
      (c >= '0' && c <= '9'))
    return true;
  switch (c) {
  case '!':
  case '#':
  case '$':
  case '%':
  case '&':
  case '\'':
  case '*':
  case '+':
  case '-':
  case '.':
  case '^':
  case '_':
  case '`':
  case '|':
  case '~':
    return true;
  default:
    return false;
  }
}

//
//
//

/**
 * @brief Validate optional CRLF-delimited HTTP header text.
 *
 * @param headers Borrowed header text, or null.
 *
 * @return True when null or valid header lines ending in CRLF.
 */
static b32 source_headers_valid(const cstr *headers) {
  if (!headers)
    return true;

  size_t length = 0;
  while (headers[length]) {
    if (length + 1 >= HAM_SOURCE_HEADERS_MAX)
      return false;
    length++;
  }

  if (length == 0)
    return false;

  size_t pos = 0;
  while (pos < length) {
    size_t name_start = pos;
    while (pos < length && headers[pos] != ':') {
      if (!source_token_char((u8)headers[pos]))
        return false;
      pos++;
    }

    if (pos == name_start || pos >= length || headers[pos] != ':')
      return false;
    pos++;

    b32 ended = false;
    while (pos < length) {
      u8 c = (u8)headers[pos];
      if (c == '\r') {
        if (pos + 1 >= length || headers[pos + 1] != '\n')
          return false;
        pos += 2;
        ended = true;
        break;
      }
      if (c == '\n' || c == 0x7f || (c < 0x20 && c != '\t') || c > 0x7e)
        return false;
      pos++;
    }

    if (!ended)
      return false;
  }

  return true;
}

//
//
//

b32 ham_source_init_memory(ham_source_t *out, const u8 *bytes, u64 size,
                           ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "source output is null");
    return false;
  }

  *out = (ham_source_t){0};
  if (!bytes) {
    ham_error_set(err, "memory source is null");
    return false;
  }

  if (size == 0) {
    ham_error_set(err, "memory source is empty");
    return false;
  }

  out->kind = HAM_SOURCE_MEMORY;
  out->data.memory.bytes = bytes;
  out->data.memory.size = size;
  return true;
}

b32 ham_source_init_path(ham_source_t *out, const cstr *path,
                         ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "source output is null");
    return false;
  }

  *out = (ham_source_t){0};
  if (!path) {
    ham_error_set(err, "source path is null");
    return false;
  }

  if (path[0] == '\0') {
    ham_error_set(err, "source path is empty");
    return false;
  }

  out->kind = HAM_SOURCE_PATH;
  out->data.path.path = path;
  return true;
}

b32 ham_source_init_url(ham_source_t *out, const cstr *url, const cstr *headers,
                        u32 timeout_ms, ham_error_t *err) {
  ham_error_clear(err);
  if (!out) {
    ham_error_set(err, "source output is null");
    return false;
  }

  *out = (ham_source_t){0};
  if (!url) {
    ham_error_set(err, "source url is null");
    return false;
  }

  if (!source_url_valid(url)) {
    ham_error_set(err, "source url is invalid");
    return false;
  }

  if (!source_headers_valid(headers)) {
    ham_error_set(err, "source headers are invalid");
    return false;
  }

  if (timeout_ms == 0) {
    ham_error_set(err, "source timeout is invalid");
    return false;
  }

  out->kind = HAM_SOURCE_URL;
  out->data.url.url = url;
  out->data.url.headers = headers;
  out->data.url.timeout_ms = timeout_ms;
  return true;
}
