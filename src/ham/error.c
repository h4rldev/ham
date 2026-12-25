/***********************************/

#include <ham/error.h>
#include <ham/types.h>

/***********************************/

void ham_error_clear(ham_error_t *err) {
  if (!err)
    return;

  err->message = null;
}

void ham_error_set(ham_error_t *err, const cstr *message) {
  if (!err)
    return;

  err->message = message;
}
