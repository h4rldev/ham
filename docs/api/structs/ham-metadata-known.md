# ham_metadata_known Struct Reference

Normalized known tags derived from the tag map.

`#include <types.h>`

## Data Fields

- const cstr \* title

- const cstr \* sort_title

- const cstr \* album

- const cstr \* sort_album

- const cstr \* album_artist

- const cstr \*\* artists

- u32 artist_count

- const cstr \*\* genres

- u32 genre_count

- const cstr \*\* composers

- u32 composer_count

- const cstr \*\* lyricists

- u32 lyricist_count

- u32 track_number

- u32 track_total

- u32 disc_number

- u32 disc_total

- const cstr \* date

- const cstr \* original_date

- f64 bpm

- b32 has_bpm

- b32 compilation

- b32 has_compilation

- const cstr \* comment

- const cstr \* lyrics

- const cstr \* label

- const cstr \* copyright

- const cstr \* isrc

- const cstr \* encoder

- const cstr \* grouping

- const cstr \* musicbrainz_recording_id

- const cstr \* musicbrainz_release_id

- const cstr \* musicbrainz_release_group_id

- const cstr \* musicbrainz_artist_id

- const cstr \* musicbrainz_work_id

## Detailed Description

Normalized known tags derived from the tag map.

Pointers reference arena-owned strings and arrays in the snapshot. Single-valued fields use the first value of their canonical header; list fields preserve every value of their multi-value header. Numeric and boolean fields are zero or false when absent or unparsable.

## Field Documentation

### album

`const cstr* ham_metadata_known::album`

Album title.

### album_artist

`const cstr* ham_metadata_known::album_artist`

Album artist.

### artist_count

`u32 ham_metadata_known::artist_count`

Number of artist values.

### artists

`const cstr** ham_metadata_known::artists`

Artist values, or null when empty.

### bpm

`f64 ham_metadata_known::bpm`

Beats per minute when parsed.

### comment

`const cstr* ham_metadata_known::comment`

Comment text.

### compilation

`b32 ham_metadata_known::compilation`

Compilation flag when parsed.

### composer_count

`u32 ham_metadata_known::composer_count`

Number of composer values.

### composers

`const cstr** ham_metadata_known::composers`

Composer values, or null when empty.

### copyright

`const cstr* ham_metadata_known::copyright`

Copyright notice.

### date

`const cstr* ham_metadata_known::date`

Date or year string.

### disc_number

`u32 ham_metadata_known::disc_number`

Disc number, or zero when unknown.

### disc_total

`u32 ham_metadata_known::disc_total`

Disc total, or zero when unknown.

### encoder

`const cstr* ham_metadata_known::encoder`

Encoder name.

### genre_count

`u32 ham_metadata_known::genre_count`

Number of genre values.

### genres

`const cstr** ham_metadata_known::genres`

Genre values, or null when empty.

### grouping

`const cstr* ham_metadata_known::grouping`

Grouping text.

### has_bpm

`b32 ham_metadata_known::has_bpm`

True when `bpm` was parsed.

### has_compilation

`b32 ham_metadata_known::has_compilation`

True when `compilation` is known.

### isrc

`const cstr* ham_metadata_known::isrc`

ISRC code.

### label

`const cstr* ham_metadata_known::label`

Record label.

### lyricist_count

`u32 ham_metadata_known::lyricist_count`

Number of lyricist values.

### lyricists

`const cstr** ham_metadata_known::lyricists`

Lyricist values, or null when empty.

### lyrics

`const cstr* ham_metadata_known::lyrics`

Lyrics text.

### musicbrainz_artist_id

`const cstr* ham_metadata_known::musicbrainz_artist_id`

MusicBrainz artist ID.

### musicbrainz_recording_id

`const cstr* ham_metadata_known::musicbrainz_recording_id`

MusicBrainz recording ID.

### musicbrainz_release_group_id

`const cstr* ham_metadata_known::musicbrainz_release_group_id`

MusicBrainz release group ID.

### musicbrainz_release_id

`const cstr* ham_metadata_known::musicbrainz_release_id`

MusicBrainz release ID.

### musicbrainz_work_id

`const cstr* ham_metadata_known::musicbrainz_work_id`

MusicBrainz work ID.

### original_date

`const cstr* ham_metadata_known::original_date`

Original date or year string.

### sort_album

`const cstr* ham_metadata_known::sort_album`

Sort album.

### sort_title

`const cstr* ham_metadata_known::sort_title`

Sort title.

### title

`const cstr* ham_metadata_known::title`

Track title.

### track_number

`u32 ham_metadata_known::track_number`

Track number, or zero when unknown.

### track_total

`u32 ham_metadata_known::track_total`

Track total, or zero when unknown.

The documentation for this struct was generated from the following file:

include/ham/types.h
