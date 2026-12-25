# ham_error Struct Reference

Last error message from a ham call.

`#include <types.h>`

## Data Fields

- const cstr \* message

## Detailed Description

Last error message from a ham call.

The message is a static ASCII string owned by ham and stays valid after the call returns. A null message means no error has been recorded.

## Field Documentation

### message

`const cstr* ham_error::message`

Static ASCII error text, or null when unset.

The documentation for this struct was generated from the following file:

include/ham/types.h
