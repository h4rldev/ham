# include/ham/error.h File Reference

Error message helpers for ham_error_t.

    #include <htils/basictypes.h>
    #include <ham/types.h>

## Functions

- void ham_error_clear (ham_error_t \*err)

  Clear an error so it reads as no error.

- void ham_error_set (ham_error_t \*err, const cstr \*message)

  Set an error to a static ASCII message.

## Detailed Description

Error message helpers for ham_error_t.

## Function Documentation

### ham_error_clear()

`void ham_error_clear (ham_error_t * err)`

Clear an error so it reads as no error.

Sets `err's` message to null. Passing null does nothing.

**Precondition**

`err` may be null.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| err | The error to clear, or null. |

### ham_error_set()

`void ham_error_set (ham_error_t * err, const cstr * message)`

Set an error to a static ASCII message.

Does not allocate. If `err` or `message` is null, does nothing. The caller must ensure `message` outlives the error.

**Precondition**

- `err` may be null.

- `message` may be null, otherwise it must be a null-terminated ASCII string with static storage duration.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| err     | The error to set, or null.   |
| message | The static message, or null. |

