# ham_sink_list Struct Reference

Arena-owned list of PipeWire output sinks.

`#include <types.h>`

## Data Fields

- ham_sink_t \* items

- u32 count

## Detailed Description

Arena-owned list of PipeWire output sinks.

Returned by ham_output_query_sinks, sorted by description then name. `items` is null when `count` is zero.

## Field Documentation

### count

`u32 ham_sink_list::count`

Number of entries, at most HAM_SINK_MAX.

### items

`ham_sink_t* ham_sink_list::items`

Sink entries in sorted order, or null when empty.

The documentation for this struct was generated from the following file:

include/ham/types.h
