# ham_complex Struct Reference

One complex floating-point value.

`#include <types.h>`

## Data Fields

- f32 re

- f32 im

## Detailed Description

One complex floating-point value.

Layout matches a pair of `f32` values, real then imaginary, and is used by ham_fft_transform for complex inputs, outputs, and real transform bins.

## Field Documentation

### im

`f32 ham_complex::im`

Imaginary component.

### re

`f32 ham_complex::re`

Real component.

The documentation for this struct was generated from the following file:

include/ham/types.h
