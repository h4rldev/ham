# ham_player_config Struct Reference

Configuration for ham_player_create.

`#include <types.h>`

## Data Fields

- ham_output_format_t format

- ham_output_t \* output

## Detailed Description

Configuration for ham_player_create.

The output format must be nonzero and within the caps in this header. When `output` is null the player opens and owns a PipeWire output with this format; when non-null the player borrows the caller's open output and pushes to it, leaving device start and stop to the caller.

## Field Documentation

### format

`ham_output_format_t ham_player_config::format`

Requested sample rate and channels.

### output

`ham_output_t* ham_player_config::output`

Optional borrowed output, or null.

The documentation for this struct was generated from the following file:

include/ham/types.h
