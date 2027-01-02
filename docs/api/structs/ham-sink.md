# ham_sink Struct Reference

One PipeWire output sink discovered by ham_output_query_sinks.

`#include <types.h>`

## Data Fields

- cstr name \[HAM_OUTPUT_NAME_MAX\]

- cstr description \[HAM_OUTPUT_NAME_MAX\]

## Detailed Description

One PipeWire output sink discovered by ham_output_query_sinks.

Both strings are bounded copies owned by the query arena.

## Field Documentation

### description

`cstr ham_sink::description[HAM_OUTPUT_NAME_MAX]`

Human-readable description.

### name

`cstr ham_sink::name[HAM_OUTPUT_NAME_MAX]`

PipeWire `node.name` target value.

The documentation for this struct was generated from the following file:

include/ham/types.h
