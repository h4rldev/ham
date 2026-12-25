#ifndef HAM_SOURCE_H
#define HAM_SOURCE_H

/**
 * @file source.h
 * @brief Source constructors for memory, file paths, and HTTP(S) URLs.
 */

/***********************************/

#include <htils/basictypes.h>

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

/**
 * @brief Initialize a source over caller-owned memory.
 *
 * @details Clears @p err on entry. The bytes are borrowed, not copied, and
 * must stay valid until the decoder opened on this source is closed. The
 * source owns no resources, so discarding the value after the decoder closes
 * is enough.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p bytes may be null only when this call is expected to fail.
 * - Any thread may call this; the value is not shared until stored.
 *
 * @param out Receives the initialized source, or a zeroed value on failure.
 * @param bytes Borrowed encoded bytes, nonzero length.
 * @param size The size of @p bytes in bytes, nonzero.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments with @p err set.
 */
b32 ham_source_init_memory(ham_source_t *out, const u8 *bytes, u64 size,
                           ham_error_t *err);

//
//
//

/**
 * @brief Initialize a source over a file system path.
 *
 * @details Clears @p err on entry. The path is borrowed, not copied, and must
 * stay valid until the decoder opened on this source is closed. The file is
 * not opened until @ref ham_decoder_open runs.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p path may be null only when this call is expected to fail.
 * - Any thread may call this; the value is not shared until stored.
 *
 * @param out Receives the initialized source, or a zeroed value on failure.
 * @param path Borrowed null-terminated path, nonempty.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments with @p err set.
 */
b32 ham_source_init_path(ham_source_t *out, const cstr *path, ham_error_t *err);

//
//
//

/**
 * @brief Initialize a source over an HTTP or HTTPS URL.
 *
 * @details Clears @p err on entry. The URL and optional headers are borrowed,
 * not copied, and must stay valid until the decoder opened on this source is
 * closed. The URL must start with `http://` or `https://` and contain no
 * whitespace or control bytes; its string length includes the terminator and
 * cannot reach @ref HAM_SOURCE_URL_MAX. When non-null, @p headers is a
 * CRLF-delimited block of `Name: value\r\n` lines, each with a valid HTTP
 * token name and a final CRLF, within @ref HAM_SOURCE_HEADERS_MAX bytes
 * including the terminator. No connection is made until
 * @ref ham_decoder_open runs; the URL opens through libavformat's HTTP
 * protocol with the timeout applied to network I/O and bounded probing.
 *
 * @pre
 * - @p out must be valid and cannot be null.
 * - @p url may be null or malformed only when this call is expected to fail.
 * - @p headers may be null for no custom headers, otherwise valid borrowed
 *   header text.
 * - @p timeout_ms must be nonzero and is applied in milliseconds to source
 *   I/O operations.
 * - Any thread may call this; the value is not shared until stored.
 *
 * @param out Receives the initialized source, or a zeroed value on failure.
 * @param url Borrowed HTTP or HTTPS URL.
 * @param headers Optional borrowed CRLF-delimited header lines, or null.
 * @param timeout_ms I/O timeout in milliseconds, nonzero.
 * @param err Optional error string, or null.
 *
 * @return True on success, false on invalid arguments with @p err set.
 */
b32 ham_source_init_url(ham_source_t *out, const cstr *url, const cstr *headers,
                        u32 timeout_ms, ham_error_t *err);

#endif // !HAM_SOURCE_H
