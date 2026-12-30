# ham_metadata_result Struct Reference

One batch probe result.

`#include <types.h>`

## Data Fields

- b32 ok

- ham_metadata_t metadata

- ham_error_t error

## Detailed Description

One batch probe result.

On failure `ok` is false, `error` holds the reason, and `metadata` is zeroed. On success `ok` is true and `metadata` is filled.

## Field Documentation

### error

`ham_error_t ham_metadata_result::error`

Per-item error, or null on success.

### metadata

`ham_metadata_t ham_metadata_result::metadata`

Metadata snapshot for this item.

### ok

`b32 ham_metadata_result::ok`

True when this item probed successfully.

The documentation for this struct was generated from the following file:

include/ham/types.h
