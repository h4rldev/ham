# ham_tag_values Struct Reference

One or more UTF-8 values for a normalized tag header.

`#include <types.h>`

## Data Fields

- const cstr \*\* values

- u32 count

## Detailed Description

One or more UTF-8 values for a normalized tag header.

Values are arena-owned and immutable. Multi-value tags keep their source order; the values pointer is null when count is zero.

## Field Documentation

### count

`u32 ham_tag_values::count`

Number of values.

### values

`const cstr** ham_tag_values::values`

Arena-owned UTF-8 values, or null when empty.

The documentation for this struct was generated from the following file:

include/ham/types.h
