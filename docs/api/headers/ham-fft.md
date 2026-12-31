# include/ham/fft.h File Reference

Caller-driven complex FFT and real DFT plans.

    #include <htils/arena.h>
    #include <htils/basictypes.h>
    #include <ham/error.h>
    #include <ham/types.h>

## Functions

- b32 ham_fft_create (ham_fft_t \*\*out, arena_t \*arena, ham_fft_kind_t kind, b32 inverse, u32 length, ham_error_t \*err)

  Create a transform plan for one length, kind, and direction.

- b32 ham_fft_transform (ham_fft_t \*plan, void \*out, const void \*in, ham_error_t \*err)

  Execute a transform over caller-owned buffers.

- void ham_fft_close (ham_fft_t \*plan)

  Close a plan and release its backend transform context.

## Detailed Description

Caller-driven complex FFT and real DFT plans.

## Function Documentation

### ham_fft_close()

`void ham_fft_close (ham_fft_t * plan)`

Close a plan and release its backend transform context.

Calls the backend cleanup for the transform context created by ham_fft_create. The plan's arena memory is not freed here; releasing `arena` reclaims it. Passing null does nothing.

**Precondition**

`plan` may be null. It must not be in use by another thread.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| plan | Plan to close, or null. |

### ham_fft_create()

`b32 ham_fft_create (ham_fft_t ** out, arena_t * arena, ham_fft_kind_t kind, b32 inverse, u32 length, ham_error_t * err)`

Create a transform plan for one length, kind, and direction.

Allocates the opaque plan and any scratch in `arena` and initializes the backend transform internally. A complex plan transforms `length` ham_complex_t values; a real forward plan transforms `length` `f32` samples into `length / 2 + 1` complex bins; a real inverse plan transforms `length / 2 + 1` complex bins into `length` `f32` samples. Forward transforms are unnormalized and inverse transforms are scaled by `1 / length`, so an inverse round trip returns the input. Lengths are not limited to powers of two; real plans require a multiple of 4. The plan must be closed with ham_fft_close before `arena` is released.

**Precondition**

- `out` must be valid and cannot be null.

- `arena` may be null only when failure is expected.

- `length` must be in `1..HAM_FFT_MAX_LENGTH`; real plans additionally require `length % 4 == 0`.

- Any thread may call this; it allocates only in `arena`.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| out     | Receives the plan, or null on failure.            |
| arena   | Arena that owns the plan and its scratch buffers. |
| kind    | Complex FFT or real DFT.                          |
| inverse | True for an inverse transform, false for forward. |
| length  | Transform length in samples.                      |
| err     | Optional error string, or null.                   |

**Returns**

True on success, false on invalid arguments, unsupported length, or backend initialization failure with `err` set.

### ham_fft_transform()

`b32 ham_fft_transform (ham_fft_t * plan, void * out, const void * in, ham_error_t * err)`

Execute a transform over caller-owned buffers.

Writes the transform of `in` into `out` without allocating and without modifying `in`. Buffer extents follow the plan: a complex plan takes `length` ham_complex_t values for both `in` and `out`; a real forward plan takes `length` `f32` samples in `in` and `length / 2 + 1` ham_complex_t bins in `out`; a real inverse plan takes `length / 2 + 1` ham_complex_t bins in `in` and `length` `f32` samples in `out`. Forward output is unnormalized and inverse output is scaled by `1 / length`. `out` and `in` must not overlap. A single plan is not internally synchronized for concurrent calls.

**Precondition**

- `plan` must be open and not closed.

- `out` and `in` must be valid, non-overlapping, and large enough for the plan's kind, direction, and length.

- Any thread may call this on a plan it does not share concurrently.

**Parameters**

| Parameter | Description |
|-----------|-------------|
| plan | Open transform plan.            |
| out  | Output buffer.                  |
| in   | Input buffer, left unmodified.  |
| err  | Optional error string, or null. |

**Returns**

True on success, false on a null or closed plan or a null buffer with `err` set.

