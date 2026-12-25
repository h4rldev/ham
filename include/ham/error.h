#ifndef HAM_ERROR_H
#define HAM_ERROR_H

/**
 * @file error.h
 * @brief Error message helpers for @ref ham_error_t.
 */

/***********************************/

#include <htils/basictypes.h>

#include <ham/types.h>

/***********************************/

/**
 * @brief Clear an error so it reads as no error.
 *
 * @details Sets @p err's message to null. Passing null does nothing.
 *
 * @pre @p err may be null.
 *
 * @param err The error to clear, or null.
 */
void ham_error_clear(ham_error_t *err);

//
//
//

/**
 * @brief Set an error to a static ASCII message.
 *
 * @details Does not allocate. If @p err or @p message is null, does nothing.
 * The caller must ensure @p message outlives the error.
 *
 * @pre
 * - @p err may be null.
 * - @p message may be null, otherwise it must be a null-terminated ASCII
 *   string with static storage duration.
 *
 * @param err The error to set, or null.
 * @param message The static message, or null.
 */
void ham_error_set(ham_error_t *err, const cstr *message);

#endif // !HAM_ERROR_H
