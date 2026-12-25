/***********************************/

#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <htils/arena.h>
#include <htils/basictypes.h>
#include <htils/thread.h>

#include <libavutil/log.h>

#include <ham/decode.h>
#include <ham/error.h>
#include <ham/source.h>
#include <ham/types.h>

/***********************************/

#define TEST_FRAMES 24000u
#define TEST_RATE 8000u
#define TEST_CHANNELS 2u
#define TEST_WAV_HEADER 44u
#define HLS_DURATION_FRAMES 13312u

/** @brief Local test HTTP server behavior. */
typedef enum server_mode {
  SERVER_RANGE = 0,        /**< Serve byte ranges with 206 responses. */
  SERVER_NO_RANGE,         /**< Serve full bodies and advertise no ranges. */
  SERVER_HANG,             /**< Accept sockets without ever responding. */
  SERVER_HLS,              /**< Serve the embedded HLS fixture. */
  SERVER_HLS_HANG_SEGMENT, /**< Hang on the first HLS media segment. */
} server_mode_t;

//
//
//

/** @brief Embedded HLS VOD fixture served by the test server. */
typedef struct hls_fixture {
  const cstr *vod_playlist;  /**< VOD playlist ending in EXT-X-ENDLIST. */
  const cstr *live_playlist; /**< Live playlist without EXT-X-ENDLIST. */
  const u8 *init;            /**< fMP4 initialization segment. */
  size_t init_size;          /**< Size of @c init in bytes. */
  const u8 *seg0;            /**< First fMP4 media segment. */
  size_t seg0_size;          /**< Size of @c seg0 in bytes. */
  const u8 *seg1;            /**< Second fMP4 media segment. */
  size_t seg1_size;          /**< Size of @c seg1 in bytes. */
  const u8 *seg2;            /**< Third fMP4 media segment. */
  size_t seg2_size;          /**< Size of @c seg2 in bytes. */
  const u8 *seg3;            /**< Fourth fMP4 media segment. */
  size_t seg3_size;          /**< Size of @c seg3 in bytes. */
} hls_fixture_t;

//
//
//

/** @brief Minimal loopback HTTP server fixture. */
typedef struct test_server {
  i32 listen_fd;                   /**< Listening socket. */
  u16 port;                        /**< Bound loopback port. */
  server_mode_t mode;              /**< Response behavior. */
  const u8 *wav;                   /**< WAV bytes to serve. */
  size_t wav_size;                 /**< Size of @c wav in bytes. */
  const hls_fixture_t *hls;        /**< Optional HLS fixture. */
  atomic_int stop;                 /**< Set to stop the accept loop. */
  atomic_int requests;             /**< Total accepted HTTP requests. */
  atomic_int range_requests;       /**< Requests served with 206. */
  atomic_int header_seen;          /**< Set when X-Test arrives. */
  atomic_int hls_requests;         /**< Total HLS fixture requests. */
  atomic_int hls_header_requests;  /**< HLS requests carrying X-Test. */
  atomic_int hls_segment_requests; /**< HLS media segment requests. */
  htils_thread_t thread;           /**< Server thread. */
  cstr url[64];                    /**< URL for the WAV fixture. */
  cstr hls_url[96];                /**< URL for the HLS VOD playlist. */
  cstr live_url[96];               /**< URL for the HLS live playlist. */
  cstr dash_url[96];               /**< URL for the DASH VOD manifest. */
  cstr dash_live_url[96];          /**< URL for the DASH live manifest. */
} test_server_t;

//
//
//

/** @brief Embedded HLS VOD playlist fixture. */
static const cstr hls_vod_playlist[] = "#EXTM3U\n"
                                       "#EXT-X-VERSION:7\n"
                                       "#EXT-X-TARGETDURATION:1\n"
                                       "#EXT-X-MEDIA-SEQUENCE:0\n"
                                       "#EXT-X-MAP:URI=\"init.mp4\"\n"
                                       "#EXTINF:0.512000,\n"
                                       "seg0.m4s\n"
                                       "#EXTINF:0.512000,\n"
                                       "seg1.m4s\n"
                                       "#EXTINF:0.512000,\n"
                                       "seg2.m4s\n"
                                       "#EXTINF:0.128000,\n"
                                       "seg3.m4s\n"
                                       "#EXT-X-ENDLIST\n";

//
//
//

/** @brief Embedded HLS live playlist fixture. */
static const cstr hls_live_playlist[] = "#EXTM3U\n"
                                        "#EXT-X-VERSION:7\n"
                                        "#EXT-X-TARGETDURATION:1\n"
                                        "#EXT-X-MEDIA-SEQUENCE:0\n"
                                        "#EXT-X-MAP:URI=\"init.mp4\"\n"
                                        "#EXTINF:0.512000,\n"
                                        "seg0.m4s\n"
                                        "#EXTINF:0.512000,\n"
                                        "seg1.m4s\n"
                                        "#EXTINF:0.512000,\n"
                                        "seg2.m4s\n"
                                        "#EXTINF:0.128000,\n"
                                        "seg3.m4s\n";

//
//
//

/** @brief Embedded DASH VOD manifest fixture. */
static const cstr dash_vod_manifest[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\"\n"
    "     profiles=\"urn:mpeg:dash:profile:isoff-live:2011\"\n"
    "     type=\"static\" mediaPresentationDuration=\"PT1.664S\"\n"
    "     minBufferTime=\"PT1S\">\n"
    "  <Period id=\"0\" start=\"PT0S\">\n"
    "    <AdaptationSet id=\"0\" contentType=\"audio\" startWithSAP=\"1\"\n"
    "                 segmentAlignment=\"true\">\n"
    "      <Representation id=\"0\" mimeType=\"audio/mp4\"\n"
    "                    codecs=\"mp4a.40.2\" bandwidth=\"8000\"\n"
    "                    audioSamplingRate=\"8000\">\n"
    "        <AudioChannelConfiguration\n"
    "            schemeIdUri=\"urn:mpeg:dash:23003:3:"
    "audio_channel_configuration:2011\"\n"
    "            value=\"1\"/>\n"
    "        <SegmentTemplate timescale=\"8000\" initialization=\"init.mp4\"\n"
    "                         media=\"seg$Number$.m4s\" startNumber=\"0\">\n"
    "          <SegmentTimeline>\n"
    "            <S t=\"0\" d=\"4096\"/>\n"
    "            <S d=\"4096\"/>\n"
    "            <S d=\"4096\"/>\n"
    "            <S d=\"1024\"/>\n"
    "          </SegmentTimeline>\n"
    "        </SegmentTemplate>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>\n";

//
//
//

/** @brief Embedded DASH live manifest fixture. */
static const cstr dash_live_manifest[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\"\n"
    "     profiles=\"urn:mpeg:dash:profile:isoff-live:2011\"\n"
    "     type=\"dynamic\" minBufferTime=\"PT1S\">\n"
    "  <Period id=\"0\" start=\"PT0S\">\n"
    "    <AdaptationSet id=\"0\" contentType=\"audio\" startWithSAP=\"1\"\n"
    "                 segmentAlignment=\"true\">\n"
    "      <Representation id=\"0\" mimeType=\"audio/mp4\"\n"
    "                    codecs=\"mp4a.40.2\" bandwidth=\"8000\"\n"
    "                    audioSamplingRate=\"8000\">\n"
    "        <AudioChannelConfiguration\n"
    "            schemeIdUri=\"urn:mpeg:dash:23003:3:"
    "audio_channel_configuration:2011\"\n"
    "            value=\"1\"/>\n"
    "        <SegmentTemplate timescale=\"8000\" initialization=\"init.mp4\"\n"
    "                         media=\"seg$Number$.m4s\" startNumber=\"0\">\n"
    "          <SegmentTimeline>\n"
    "            <S t=\"0\" d=\"4096\"/>\n"
    "            <S d=\"4096\"/>\n"
    "            <S d=\"4096\"/>\n"
    "            <S d=\"1024\"/>\n"
    "          </SegmentTimeline>\n"
    "        </SegmentTemplate>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>\n";

//
//
//

/** @brief Base64-encoded fMP4 initialization segment fixture. */
static const cstr hls_init_b64[] =
    "AAAAHGZ0eXBpc281AAACAGlzbzVpc282bXA0MQAAAuBtb292AAAAbG12aGQAAAAAAAAAAAAA"
    "AAAAAB9AAAAAAAABAAABAAAAAAAAAAAAAAAAAQAAAAAAAAAAAAAAAAAAAAEAAAAAAAAAAAAA"
    "AAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAB43RyYWsAAABcdGtoZAAA"
    "AAMAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAQEAAAAAAQAAAAAAAAAAAAAAAAAA"
    "AAEAAAAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAACRlZHRzAAAAHGVsc3QAAAAAAAAAAQAA"
    "AAAAAAAAAAEAAAAAAVttZGlhAAAAIG1kaGQAAAAAAAAAAAAAAAAAAB9AAAAAAFXEAAAAAAAt"
    "aGRscgAAAAAAAAAAc291bgAAAAAAAAAAAAAAAFNvdW5kSGFuZGxlcgAAAAEGbWluZgAAABBz"
    "bWhkAAAAAAAAAAAAAAAkZGluZgAAABxkcmVmAAAAAAAAAAEAAAAMdXJsIAAAAAEAAADKc3Ri"
    "bAAAAH5zdHNkAAAAAAAAAAEAAABubXA0YQAAAAAAAAABAAAAAAAAAAAAAQAQAAAAAB9AAAAA"
    "AAA2ZXNkcwAAAAADgICAJQABAASAgIAXQBUAAAAAAB9AAAAfQAWAgIAFFYhW5QAGgICAAQIA"
    "AAAUYnRydAAAAAAAAB9AAAAfQAAAABBzdHRzAAAAAAAAAAAAAAAQc3RzYwAAAAAAAAAAAAAA"
    "FHN0c3oAAAAAAAAAAAAAAAAAAAAQc3RjbwAAAAAAAAAAAAAAKG12ZXgAAAAgdHJleAAAAAAA"
    "AAABAAAAAQAAAAAAAAAAAAAAAAAAAGF1ZHRhAAAAWW1ldGEAAAAAAAAAIWhkbHIAAAAAAAAA"
    "AG1kaXJhcHBsAAAAAAAAAAAAAAAALGlsc3QAAAAkqXRvbwAAABxkYXRhAAAAAQAAAABMYXZm"
    "NjMuMS4xMDI=";

//
//
//

/** @brief Base64-encoded fMP4 media segment 0 fixture. */
static const cstr hls_seg0_b64[] =
    "AAAAGHN0eXBtc2RoAAAAAG1zZGhtc2l4AAAANHNpZHgBAAAAAAAAAQAAH0AAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAQAAA0YAABAAgAAAAAAAAHRtb29mAAAAEG1maGQAAAAAAAAAAQAAAFx0cmFm"
    "AAAAHHRmaGQAAgA4AAAAAQAABAAAAADoAgAAAAAAABR0ZmR0AQAAAAAAAAAAAAAAAAAAJHRy"
    "dW4AAAIBAAAABAAAAHwAAADoAAAA4AAAAJAAAAByAAAC0m1kYXTcAExhdmM2My4xLjEwMgAC"
    "TKVRoIm03Gfo3664iXLRJEiRIkgxWJxWJxWJ2radq2natpnp2xTtincVicVlOKynFZTlWU5V"
    "tNixNixOKykQRBEEQSmSmSgtE0q1Li/vo4X/7fGwYGBgYGBjZs3LLLLLKbllllllllllllll"
    "llllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllll"
    "lllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllll4"
    "AQic2TobBL6iXomyXz7fP/8X/n+vnXV6vUr/t+n/4f+f488da1qX4/6fn/0/+frrjrWrtP/w"
    "/P/x/8/XWutau+Fl0UkcANMzYYrmmmXMvY2R2I7LW4OmwzvQb7ix+heE6znRVUYxjGjoojoN"
    "QOoUGoE6qDUBQoooE4ooooMuecULCwAtQOqjo3bm1pMkwFYM84Ky5lnOxHnnOc6lKjUpU888"
    "884nVPPPPPPPPPPPPPPPPPPPPOcTzzzzznAVPPOqeedC6gUUD679inOqHm5p1c0/NP8ub5T8"
    "3NOp/5KnTNwBGvKLwnZjfO/H5/6f/brXHGrly5fPm5JHPtPmYB7wg/wBn9w/8ZgM+gH+AHQn"
    "3BD399EIHwA77gP/Bg77wh/4bCfcgf4bCfcgf4MB7wgfGYJ94QGAJ9+0D4+An30B/4+APf3B"
    "/j4A9/cD4zBOf3A+Mwfw8VnkwrBUPEfx/ifw8Sn6fxP4fwPJ9gTAAJBIABwBADKH5n4/T45r"
    "nv9P/+X//W71bVzPz/Ov+Pj/H9evv+Z66+P247Bffv3qqb98hv0qb1PcUpoU379+/fv3t+/e"
    "377ntN+/e37999+/feUAiFzfv9G+5MKjfbfv33kCAAgFwBYM4WCgIhhAAJgAFoiQADg=";

//
//
//

/** @brief Base64-encoded fMP4 media segment 1 fixture. */
static const cstr hls_seg1_b64[] =
    "AAAAGHN0eXBtc2RoAAAAAG1zZGhtc2l4AAAANHNpZHgBAAAAAAAAAQAAH0AAAAAAAAAQAAAA"
    "AAAAAAAAAAAAAQAAAkcAABAAgAAAAAAAAHRtb29mAAAAEG1maGQAAAAAAAAAAgAAAFx0cmFm"
    "AAAAHHRmaGQAAgA4AAAAAQAABAAAAAB3AgAAAAAAABR0ZmR0AQAAAAAAAAAAABAAAAAAJHRy"
    "dW4AAAIBAAAABAAAAHwAAAB3AAAAbQAAAG8AAAB4AAAB021kYXQA/DKFSJGT9/09vtzx3+n/"
    "+j/+XWtXedT5z75/Hn8er/f+Hj2eqgMkHpUPT/agSZ/7Mf9iTCTgYGBgbAGBsAYGBkSIGBsA"
    "cgGBu8bgYGBsCwMDA5BKYTCYTCoVCwIAf2/t4M/9v7f2TAEwoFAAiEAADGAAUCQADgEEMofm"
    "fv89emc+v/8P/8961d1xPHr/Nf3+/t9vP3+3ff4v88cgtbZsZTZskFotjZsbOiDds2bNkdmy"
    "OzZsjs2bGz+WyJZs2bI22bNkgQNmzJs2GwLBcLBQAIhMIgAFgkCAlENAABUAArASAAcA/jKH"
    "5n1+fjvl3+n//L//jer1LuV8/vX9vP+P0/F+/fftx+UBaG/eqpv37QopvU3lKXU379+++/ff"
    "fvN+/fff7Tfvrffv33379+/vAUub7037y4WCw313796QICQUuGAAVCoUCQARAAKgAEgkAA4A"
    "/jKFRJGT9fz7fN54+f/9f/8961d3L9/X+lf3/H7/pr8fxXfxXz55BODUsrq1VD0NX5q5zqi8"
    "v3FyiiiiiiiiiuiiKIooooiRFFFiiKKKQImqGoPAFgmNXPwatWqwSBBq1fn4dWrUmAKhQKhI"
    "JAgAAVAALREgAHA=";

//
//
//

/** @brief Base64-encoded fMP4 media segment 2 fixture. */
static const cstr hls_seg2_b64[] =
    "AAAAGHN0eXBtc2RoAAAAAG1zZGhtc2l4AAAANHNpZHgBAAAAAAAAAQAAH0AAAAAAAAAgAAAA"
    "AAAAAAAAAAAAAQAAAnoAABAAgAAAAAAAAHRtb29mAAAAEG1maGQAAAAAAAAAAwAAAFx0cmFm"
    "AAAAHHRmaGQAAgA4AAAAAQAABAAAAAB2AgAAAAAAABR0ZmR0AQAAAAAAAAAAACAAAAAAJHRy"
    "dW4AAAIBAAAABAAAAHwAAAB2AAAAbAAAAHAAAACsAAACBm1kYXQA/jKKYyff7e3z1z6+f/9X"
    "/8961eeZPW/xP9fr9f29vx+ee/rX8SABn0+n0CRRRuSBRQ2uj6AUAJBDt+lFFFFFFGuiijXR"
    "QYLAoogXRRRRRRRRIJTDCHqCwVCQUBEINmzZ99mzY0AAFgsCIlALhMAVAAKBIEQHAQIyhUSR"
    "k/X7eft1z3+n//L//jq9alyV+n+M/r7fj1f17+N+b+fPYKt+9U376DfdTebylLjzzzzzzzqn"
    "nnnPPPPOieeef1nnnnPPPPP3BAvS4XCwVCgZwRAKaAgAAVCgUBAIgAFQACsBIABwAQIyh+Z+"
    "/6fHvjn1//h//n1ONVep4z9a/t9fj7a+vzXv8X71AVrq1LK6tWcJGpqq1dUXLVq1atWqDVq1"
    "Q8GrVqVCrVq1atWrVqkFLmrVj1ajUGQLjV11ajKCIGrVDMEwBYNoSACAQAAKgAEgkCADgAE4"
    "MovmFUrO//T/51erlySRJEiQQCjuqvkwTWUd9WEh8Y7t98mEgx6hcOnE10bKlp6cTXb7+zCS"
    "so9tXhJhia6O+rCSvGO7ffJhjXdHtqwkPjHdHfJgmu6PbV4SYYmu339mCayj21eEmGNd0d/Z"
    "hJWUd1V8mGNd0d9WEleMd2+/swxruj21YSHxNdHfJgmso7qlyHSa5V6ME1lHdVfJgk10d/Zg"
    "k5GZVfIdJi4=";

//
//
//

/** @brief Base64-encoded fMP4 media segment 3 fixture. */
static const cstr hls_seg3_b64[] =
    "AAAAGHN0eXBtc2RoAAAAAG1zZGhtc2l4AAAANHNpZHgBAAAAAAAAAQAAH0AAAAAAAAAwAAAA"
    "AAAAAAAAAAAAAQAAARUAAALggAAAAAAAAGRtb29mAAAAEG1maGQAAAAAAAAABAAAAEx0cmFm"
    "AAAAHHRmaGQAAgA4AAAAAQAAAuAAAACpAgAAAAAAABR0ZmR0AQAAAAAAAAAAADAAAAAAFHRy"
    "dW4AAAABAAAAAQAAAGwAAACxbWRhdAFIMovmKVVV69ffq71JJJJEkSIIGn3ZoIW2nHX0kaFj"
    "T7p4Cb0APp9w3CM76ZjQ5mkOvwE3ocafdmNC2046/ARoXGn3ZoIW9Djr6Zm4czWR08ELehx1"
    "9MxoW2n3X4CbhczvuzGhbayOvwE3C5nfdmghb0ZHX4Jm4czT7p4IW9Dmd9MzcOZrI6eAm4XM"
    "76ZjQttIdOkm4XFvpOYm1IdOkm4XGn3TmJtpx3g=";

//
//
//

/**
 * @brief Store a little-endian 16-bit integer.
 *
 * @param dst Destination bytes.
 * @param value Value to store.
 */
static void put_u16(u8 *dst, u16 value) {
  dst[0] = (u8)(value & 0xffu);
  dst[1] = (u8)((value >> 8) & 0xffu);
}

//
//
//

/**
 * @brief Store a little-endian 32-bit integer.
 *
 * @param dst Destination bytes.
 * @param value Value to store.
 */
static void put_u32(u8 *dst, u32 value) {
  dst[0] = (u8)(value & 0xffu);
  dst[1] = (u8)((value >> 8) & 0xffu);
  dst[2] = (u8)((value >> 16) & 0xffu);
  dst[3] = (u8)((value >> 24) & 0xffu);
}

//
//
//

/**
 * @brief Build a deterministic 16-bit stereo WAV fixture.
 *
 * @param arena Arena that owns the returned bytes.
 *
 * @return The WAV bytes, never null.
 */
static u8 *build_wav(arena_t *arena) {
  u32 data_size = TEST_FRAMES * TEST_CHANNELS * 2u;
  u32 total = TEST_WAV_HEADER + data_size;
  u8 *wav = arena_alloc(arena, u8, total);
  assert(wav);

  memcpy(wav, "RIFF", 4);
  put_u32(wav + 4, 36u + data_size);
  memcpy(wav + 8, "WAVE", 4);
  memcpy(wav + 12, "fmt ", 4);
  put_u32(wav + 16, 16u);
  put_u16(wav + 20, 1u);
  put_u16(wav + 22, (u16)TEST_CHANNELS);
  put_u32(wav + 24, TEST_RATE);
  put_u32(wav + 28, TEST_RATE * TEST_CHANNELS * 2u);
  put_u16(wav + 32, (u16)(TEST_CHANNELS * 2u));
  put_u16(wav + 34, 16u);
  memcpy(wav + 36, "data", 4);
  put_u32(wav + 40, data_size);

  for (u32 frame = 0; frame < TEST_FRAMES; frame++) {
    u32 phase = frame % 1000u;
    i16 left = (i16)((i32)phase * 16 - 8000);
    i16 right = (i16)(8000 - (i32)phase * 8);
    size_t offset = TEST_WAV_HEADER + (size_t)frame * 4u;
    put_u16(wav + offset, (u16)left);
    put_u16(wav + offset + 2u, (u16)right);
  }

  return wav;
}

//
//
//

/**
 * @brief Expected float sample from the generated WAV fixture.
 *
 * @param frame Frame index.
 * @param channel Channel index, 0 for left and 1 for right.
 *
 * @return Signed 16-bit sample scaled by 1/32768.
 */
static f32 expected_sample(u32 frame, u32 channel) {
  u32 phase = frame % 1000u;
  i32 value = channel == 0 ? (i32)phase * 16 - 8000 : 8000 - (i32)phase * 8;
  return (f32)value / 32768.0f;
}

//
//
//

/**
 * @brief Compare two float samples within conversion tolerance.
 *
 * @param actual Decoded sample.
 * @param expected Expected sample.
 *
 * @return True when the values differ by less than 1e-4.
 */
static b32 close_enough(f32 actual, f32 expected) {
  f32 delta = actual - expected;
  return delta < 1e-4f && delta > -1e-4f;
}

//
//
//

/**
 * @brief Assert that a decoded range matches the generated fixture.
 *
 * @param pcm Decoded interleaved samples.
 * @param first First fixture frame index.
 * @param frames Number of stereo frames decoded.
 */
static void check_frames(const f32 *pcm, u32 first, u32 frames) {
  for (u32 i = 0; i < frames; i++) {
    assert(close_enough(pcm[i * 2u], expected_sample(first + i, 0)));
    assert(close_enough(pcm[i * 2u + 1u], expected_sample(first + i, 1)));
  }
}

//
//
//

/**
 * @brief Decode one base64 character.
 *
 * @param c ASCII base64 byte.
 *
 * @return Value in [0, 63], or -1 for an invalid byte.
 */
static i32 base64_value(u8 c) {
  if (c >= 'A' && c <= 'Z')
    return (i32)(c - 'A');
  if (c >= 'a' && c <= 'z')
    return (i32)(c - 'a') + 26;
  if (c >= '0' && c <= '9')
    return (i32)(c - '0') + 52;
  if (c == '+')
    return 62;
  if (c == '/')
    return 63;
  return -1;
}

//
//
//

/**
 * @brief Decode a static base64 fixture into caller-arena memory.
 *
 * @param arena Arena that owns the returned bytes.
 * @param text Null-terminated base64 text.
 * @param out_size Receives decoded size in bytes.
 *
 * @return Decoded bytes, never null.
 */
static u8 *base64_decode(arena_t *arena, const cstr *text, size_t *out_size) {
  size_t length = strlen(text);
  u8 *out = arena_alloc(arena, u8, (length / 4u + 1u) * 3u);
  assert(out);

  u32 acc = 0;
  u32 bits = 0;
  size_t used = 0;
  for (size_t i = 0; i < length; i++) {
    u8 c = (u8)text[i];
    if (c == '=')
      break;
    i32 value = base64_value(c);
    assert(value >= 0);
    acc = (acc << 6) | (u32)value;
    bits += 6u;
    if (bits >= 8u) {
      bits -= 8u;
      out[used++] = (u8)(acc >> bits);
    }
  }

  *out_size = used;
  return out;
}

//
//
//

/**
 * @brief Check whether decoded PCM contains non-silent samples.
 *
 * @param pcm Interleaved samples.
 * @param samples Number of samples.
 *
 * @return True when at least one sample exceeds 0.01 magnitude.
 */
static b32 has_signal(const f32 *pcm, size_t samples) {
  for (size_t i = 0; i < samples; i++) {
    if (pcm[i] > 0.01f || pcm[i] < -0.01f)
      return true;
  }
  return false;
}

//
//
//

/**
 * @brief Send all bytes on a socket.
 *
 * @param fd Connected socket.
 * @param data Bytes to send.
 * @param size Number of bytes.
 *
 * @return True when all bytes were sent.
 */
static b32 send_all(i32 fd, const u8 *data, size_t size) {
  size_t sent = 0;
  while (sent < size) {
    ssize_t written = send(fd, data + sent, size - sent, 0);
    if (written < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    if (written == 0)
      return false;
    sent += (size_t)written;
  }
  return true;
}

//
//
//

/**
 * @brief Send a simple HTTP 200 response.
 *
 * @param fd Connected client socket.
 * @param content_type MIME type.
 * @param body Response body bytes.
 * @param size Body size in bytes.
 *
 * @return True when the full response was sent.
 */
static b32 send_response(i32 fd, const cstr *content_type, const u8 *body,
                         size_t size) {
  cstr header[256];
  i32 header_size = snprintf(header, sizeof(header),
                             "HTTP/1.1 200 OK\r\n"
                             "Content-Type: %s\r\n"
                             "Content-Length: %zu\r\n"
                             "Connection: close\r\n\r\n",
                             content_type, size);
  if (header_size < 0 || (size_t)header_size >= sizeof(header))
    return false;
  if (!send_all(fd, (const u8 *)header, (size_t)header_size))
    return false;
  return size == 0 || send_all(fd, body, size);
}

//
//
//

/**
 * @brief Parse a Range request header.
 *
 * @param request Null-terminated HTTP request text.
 * @param wav_size Resource size in bytes.
 * @param start Receives the inclusive byte start.
 * @param end Receives the inclusive byte end.
 *
 * @return True when a valid supported range was found.
 */
static b32 parse_range(const cstr *request, size_t wav_size, u64 *start,
                       u64 *end) {
  const cstr *line = strstr(request, "\r\n");
  if (!line)
    return false;
  line += 2;

  while (*line && !(line[0] == '\r' && line[1] == '\n')) {
    if (strncasecmp(line, "Range: bytes=", 13) == 0) {
      const cstr *value = line + 13;
      const cstr *dash = strchr(value, '-');
      if (!dash)
        return false;

      u64 first = 0;
      u64 last = wav_size - 1;
      if (dash > value) {
        cstr *parsed_end = null;
        unsigned long long parsed = strtoull(value, &parsed_end, 10);
        if (parsed_end != dash)
          return false;
        first = (u64)parsed;
        if (dash[1] >= '0' && dash[1] <= '9') {
          parsed = strtoull(dash + 1, &parsed_end, 10);
          if (*parsed_end != '\r')
            return false;
          last = (u64)parsed;
        }
      } else {
        cstr *parsed_end = null;
        unsigned long long suffix = strtoull(dash + 1, &parsed_end, 10);
        if (parsed_end == dash + 1 || *parsed_end != '\r')
          return false;
        if (suffix < wav_size)
          first = wav_size - (size_t)suffix;
        last = wav_size - 1;
      }

      if (first >= wav_size)
        return false;
      if (last >= wav_size || last < first)
        last = wav_size - 1;
      *start = first;
      *end = last;
      return true;
    }

    line = strstr(line, "\r\n");
    if (!line)
      return false;
    line += 2;
  }

  return false;
}

//
//
//

/**
 * @brief Serve one embedded HLS fixture request.
 *
 * @param server Server fixture.
 * @param fd Accepted client socket.
 * @param request Null-terminated HTTP request text.
 * @param has_header True when X-Test was present.
 */
static void server_handle_hls(test_server_t *server, i32 fd,
                              const cstr *request, b32 has_header) {
  atomic_fetch_add(&server->hls_requests, 1);
  if (has_header)
    atomic_fetch_add(&server->hls_header_requests, 1);

  cstr path[64] = {0};
  if (sscanf(request, "%*s %63s", path) != 1)
    return;

  const hls_fixture_t *hls = server->hls;
  if (!hls)
    return;

  if (strcmp(path, "/playlist.m3u8") == 0) {
    send_response(fd, "application/vnd.apple.mpegurl",
                  (const u8 *)hls->vod_playlist, strlen(hls->vod_playlist));
  } else if (strcmp(path, "/live.m3u8") == 0) {
    send_response(fd, "application/vnd.apple.mpegurl",
                  (const u8 *)hls->live_playlist, strlen(hls->live_playlist));
  } else if (strcmp(path, "/vod.mpd") == 0) {
    send_response(fd, "application/dash+xml", (const u8 *)dash_vod_manifest,
                  strlen(dash_vod_manifest));
  } else if (strcmp(path, "/live.mpd") == 0) {
    send_response(fd, "application/dash+xml", (const u8 *)dash_live_manifest,
                  strlen(dash_live_manifest));
  } else if (strcmp(path, "/init.mp4") == 0) {
    send_response(fd, "audio/mp4", hls->init, hls->init_size);
  } else if (strcmp(path, "/seg0.m4s") == 0) {
    if (server->mode == SERVER_HLS_HANG_SEGMENT) {
      while (!atomic_load(&server->stop)) {
        struct timespec pause = {0, 10000000L};
        nanosleep(&pause, null);
      }
      return;
    }
    atomic_fetch_add(&server->hls_segment_requests, 1);
    send_response(fd, "audio/mp4", hls->seg0, hls->seg0_size);
  } else if (strcmp(path, "/seg1.m4s") == 0) {
    atomic_fetch_add(&server->hls_segment_requests, 1);
    send_response(fd, "audio/mp4", hls->seg1, hls->seg1_size);
  } else if (strcmp(path, "/seg2.m4s") == 0) {
    atomic_fetch_add(&server->hls_segment_requests, 1);
    send_response(fd, "audio/mp4", hls->seg2, hls->seg2_size);
  } else if (strcmp(path, "/seg3.m4s") == 0) {
    atomic_fetch_add(&server->hls_segment_requests, 1);
    send_response(fd, "audio/mp4", hls->seg3, hls->seg3_size);
  }
}

//
//
//

/**
 * @brief Handle one accepted HTTP connection.
 *
 * @param server Server fixture.
 * @param fd Accepted client socket.
 */
static void server_handle(test_server_t *server, i32 fd) {
  atomic_fetch_add(&server->requests, 1);

  if (server->mode == SERVER_HANG) {
    while (!atomic_load(&server->stop)) {
      struct timespec pause = {0, 10000000L};
      nanosleep(&pause, null);
    }
    return;
  }

  cstr request[8192];
  size_t used = 0;
  while (used + 1u < sizeof(request)) {
    ssize_t got = recv(fd, request + used, sizeof(request) - 1u - used, 0);
    if (got < 0) {
      if (errno == EINTR)
        continue;
      return;
    }
    if (got == 0)
      return;
    used += (size_t)got;
    request[used] = '\0';
    if (strstr(request, "\r\n\r\n"))
      break;
  }
  if (!strstr(request, "\r\n\r\n"))
    return;

  b32 has_header = strstr(request, "X-Test: configured\r\n") != null;
  if (server->mode == SERVER_HLS || server->mode == SERVER_HLS_HANG_SEGMENT) {
    server_handle_hls(server, fd, request, has_header);
    return;
  }

  if (has_header)
    atomic_store(&server->header_seen, 1);

  u64 start = 0;
  u64 end = server->wav_size - 1;
  b32 ranged = server->mode == SERVER_RANGE &&
               parse_range(request, server->wav_size, &start, &end);
  if (ranged)
    atomic_fetch_add(&server->range_requests, 1);

  cstr header[512];
  i32 header_size = 0;
  if (ranged) {
    u64 length = end - start + 1u;
    header_size = snprintf(header, sizeof(header),
                           "HTTP/1.1 206 Partial Content\r\n"
                           "Accept-Ranges: bytes\r\n"
                           "Content-Range: bytes %llu-%llu/%llu\r\n"
                           "Content-Length: %llu\r\n"
                           "Content-Type: audio/wav\r\n"
                           "Connection: close\r\n\r\n",
                           (unsigned long long)start, (unsigned long long)end,
                           (unsigned long long)server->wav_size,
                           (unsigned long long)length);
  } else {
    header_size = snprintf(header, sizeof(header),
                           "HTTP/1.1 200 OK\r\n"
                           "Accept-Ranges: %s\r\n"
                           "Content-Length: %zu\r\n"
                           "Content-Type: audio/wav\r\n"
                           "Connection: close\r\n\r\n",
                           server->mode == SERVER_RANGE ? "bytes" : "none",
                           server->wav_size);
  }

  if (header_size < 0 || (size_t)header_size >= sizeof(header))
    return;
  if (!send_all(fd, (const u8 *)header, (size_t)header_size))
    return;

  if (ranged)
    send_all(fd, server->wav + start, (size_t)(end - start + 1u));
  else
    send_all(fd, server->wav, server->wav_size);
}

//
//
//

/**
 * @brief Accept and serve HTTP requests until stopped.
 *
 * @param arg The @ref test_server_t to run.
 */
static void server_thread(void *arg) {
  test_server_t *server = arg;
  while (!atomic_load(&server->stop)) {
    struct pollfd pfd = {.fd = server->listen_fd, .events = POLLIN};
    i32 ready = poll(&pfd, 1, 20);
    if (ready <= 0)
      continue;

    i32 fd = accept(server->listen_fd, null, null);
    if (fd < 0)
      continue;
    if (atomic_load(&server->stop)) {
      close(fd);
      break;
    }
    server_handle(server, fd);
    close(fd);
  }
}

//
//
//

/**
 * @brief Start a loopback test server.
 *
 * @param server Zeroed server state to initialize.
 * @param mode Response behavior.
 * @param wav WAV bytes to serve.
 * @param wav_size Size of @p wav in bytes.
 * @param hls Optional HLS fixture, or null.
 */
static void server_start(test_server_t *server, server_mode_t mode,
                         const u8 *wav, size_t wav_size,
                         const hls_fixture_t *hls) {
  memset(server, 0, sizeof(*server));
  server->mode = mode;
  server->wav = wav;
  server->wav_size = wav_size;
  server->hls = hls;
  atomic_init(&server->stop, 0);
  atomic_init(&server->requests, 0);
  atomic_init(&server->range_requests, 0);
  atomic_init(&server->header_seen, 0);
  atomic_init(&server->hls_requests, 0);
  atomic_init(&server->hls_header_requests, 0);
  atomic_init(&server->hls_segment_requests, 0);

  i32 fd = socket(AF_INET, SOCK_STREAM, 0);
  assert(fd >= 0);
  i32 enable = 1;
  assert(setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable)) ==
         0);

  struct sockaddr_in address = {
      .sin_family = AF_INET,
      .sin_addr.s_addr = htonl(INADDR_LOOPBACK),
      .sin_port = 0,
  };
  assert(bind(fd, (const struct sockaddr *)&address, sizeof(address)) == 0);
  assert(listen(fd, 8) == 0);

  socklen_t address_size = sizeof(address);
  assert(getsockname(fd, (struct sockaddr *)&address, &address_size) == 0);
  server->listen_fd = fd;
  server->port = ntohs(address.sin_port);

  i32 url_size = snprintf(server->url, sizeof(server->url),
                          "http://127.0.0.1:%u/audio.wav", (u32)server->port);
  assert(url_size > 0 && (size_t)url_size < sizeof(server->url));
  url_size = snprintf(server->hls_url, sizeof(server->hls_url),
                      "http://127.0.0.1:%u/playlist.m3u8", (u32)server->port);
  assert(url_size > 0 && (size_t)url_size < sizeof(server->hls_url));
  url_size = snprintf(server->live_url, sizeof(server->live_url),
                      "http://127.0.0.1:%u/live.m3u8", (u32)server->port);
  url_size = snprintf(server->live_url, sizeof(server->live_url),
                      "http://127.0.0.1:%u/live.m3u8", (u32)server->port);
  assert(url_size > 0 && (size_t)url_size < sizeof(server->live_url));
  url_size = snprintf(server->dash_url, sizeof(server->dash_url),
                      "http://127.0.0.1:%u/vod.mpd", (u32)server->port);
  assert(url_size > 0 && (size_t)url_size < sizeof(server->dash_url));
  url_size = snprintf(server->dash_live_url, sizeof(server->dash_live_url),
                      "http://127.0.0.1:%u/live.mpd", (u32)server->port);
  assert(url_size > 0 && (size_t)url_size < sizeof(server->dash_live_url));
  assert(htils_thread_start(&server->thread, server_thread, server));
}

//
//
//

/**
 * @brief Stop and join a loopback test server.
 *
 * @param server Running server.
 */
static void server_stop(test_server_t *server) {
  atomic_store(&server->stop, 1);
  htils_thread_join(&server->thread);
  close(server->listen_fd);
  server->listen_fd = -1;
}

//
//
//

/**
 * @brief Measure elapsed milliseconds between two monotonic timestamps.
 *
 * @param start Earlier timestamp.
 * @param end Later timestamp.
 *
 * @return Elapsed milliseconds.
 */
static i64 elapsed_ms(const struct timespec *start,
                      const struct timespec *end) {
  return (i64)(end->tv_sec - start->tv_sec) * 1000 +
         (i64)(end->tv_nsec - start->tv_nsec) / 1000000;
}

//
//
//

int main(void) {
  signal(SIGPIPE, SIG_IGN);
  alarm(15);
  av_log_set_level(AV_LOG_QUIET);

  arena_t *arena = arena_new(MiB(16), MiB(1));
  u8 *wav = build_wav(arena);
  size_t wav_size = TEST_WAV_HEADER + TEST_FRAMES * TEST_CHANNELS * 2u;

  size_t init_size = 0;
  size_t seg0_size = 0;
  size_t seg1_size = 0;
  size_t seg2_size = 0;
  size_t seg3_size = 0;
  u8 *hls_init = base64_decode(arena, hls_init_b64, &init_size);
  u8 *hls_seg0 = base64_decode(arena, hls_seg0_b64, &seg0_size);
  u8 *hls_seg1 = base64_decode(arena, hls_seg1_b64, &seg1_size);
  u8 *hls_seg2 = base64_decode(arena, hls_seg2_b64, &seg2_size);
  u8 *hls_seg3 = base64_decode(arena, hls_seg3_b64, &seg3_size);
  assert(init_size > 0 && seg0_size > 0 && seg1_size > 0 && seg2_size > 0 &&
         seg3_size > 0);
  hls_fixture_t hls = {
      .vod_playlist = hls_vod_playlist,
      .live_playlist = hls_live_playlist,
      .init = hls_init,
      .init_size = init_size,
      .seg0 = hls_seg0,
      .seg0_size = seg0_size,
      .seg1 = hls_seg1,
      .seg1_size = seg1_size,
      .seg2 = hls_seg2,
      .seg2_size = seg2_size,
      .seg3 = hls_seg3,
      .seg3_size = seg3_size,
  };

  ham_error_t err = {0};
  ham_source_t source = {0};

  assert(ham_source_init_url(&source, null, null, 1000, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "", null, 1000, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "ftp://example/audio.wav", null, 1000,
                             &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://", null, 1000, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://example/a b", null, 1000, &err) ==
         false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://example/audio.wav", null, 0,
                             &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://example/audio.wav", "", 1000,
                             &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://example/audio.wav", "BadHeader",
                             1000, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://example/audio.wav",
                             "Bad Header: ok\r\n", 1000, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://example/audio.wav",
                             "X-Test: ok\n", 1000, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "http://example/audio.wav", "X-Test: ok",
                             1000, &err) == false);
  assert(err.message != null);
  assert(ham_source_init_url(&source, "HTTPS://example/audio.wav", null, 1000,
                             &err));
  assert(err.message == null);
  assert(ham_source_init_url(&source, "http://example/audio.wav",
                             "X-Test: configured\r\n", 1000, &err));
  assert(err.message == null);

  test_server_t range_server = {0};
  server_start(&range_server, SERVER_RANGE, wav, wav_size, null);
  const cstr *headers = "X-Test: configured\r\n";
  assert(ham_source_init_url(&source, range_server.url, headers, 2000, &err));
  assert(err.message == null);

  ham_decoder_t *dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err));
  assert(dec != null);
  assert(err.message == null);
  assert(atomic_load(&range_server.header_seen) != 0);

  ham_stream_info_t info = {0};
  assert(ham_decoder_info(dec, &info));
  assert(strcmp(info.codec, "pcm_s16le") == 0);
  assert(info.sample_rate == TEST_RATE);
  assert(info.channels == TEST_CHANNELS);
  assert(strcmp(info.channel_layout, "stereo") == 0);
  assert(info.duration_frames == TEST_FRAMES);
  assert(info.has_duration);
  assert(info.seekable);

  f32 pcm[16u * TEST_CHANNELS];
  assert(ham_decoder_read(dec, pcm, 4, &err) == 4);
  check_frames(pcm, 0, 4);

  u64 actual = 0;
  assert(ham_decoder_seek(dec, 12000u, &actual, &err));
  assert(actual == 12000u);
  assert(err.message == null);
  assert(ham_decoder_read(dec, pcm, 8, &err) == 8);
  check_frames(pcm, 12000, 8);

  assert(ham_decoder_seek(dec, 4u, &actual, &err));
  assert(actual == 4u);
  assert(ham_decoder_read(dec, pcm, 4, &err) == 4);
  check_frames(pcm, 4, 4);
  assert(atomic_load(&range_server.range_requests) > 0);

  ham_decoder_close(dec);
  server_stop(&range_server);

  test_server_t plain_server = {0};
  server_start(&plain_server, SERVER_NO_RANGE, wav, wav_size, null);
  assert(ham_source_init_url(&source, plain_server.url, null, 2000, &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err));
  assert(dec != null);
  assert(ham_decoder_info(dec, &info));
  assert(!info.seekable);
  assert(ham_decoder_read(dec, pcm, 4, &err) == 4);
  check_frames(pcm, 0, 4);
  assert(ham_decoder_seek(dec, 8u, &actual, &err) == false);
  assert(err.message != null);
  ham_decoder_close(dec);
  server_stop(&plain_server);

  test_server_t hang_server = {0};
  server_start(&hang_server, SERVER_HANG, wav, wav_size, null);
  assert(ham_source_init_url(&source, hang_server.url, null, 250, &err));
  struct timespec start_time = {0};
  struct timespec end_time = {0};
  assert(clock_gettime(CLOCK_MONOTONIC, &start_time) == 0);
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err) == false);
  assert(dec == null);
  assert(err.message != null);
  assert(clock_gettime(CLOCK_MONOTONIC, &end_time) == 0);
  assert(elapsed_ms(&start_time, &end_time) < 3000);
  server_stop(&hang_server);

  test_server_t hls_server = {0};
  server_start(&hls_server, SERVER_HLS, wav, wav_size, &hls);
  assert(ham_source_init_url(&source, hls_server.hls_url, headers, 2000, &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err));
  assert(dec != null);
  assert(ham_decoder_info(dec, &info));
  assert(strcmp(info.codec, "aac") == 0);
  assert(info.sample_rate == TEST_RATE);
  assert(info.channels == 1);
  assert(strcmp(info.channel_layout, "mono") == 0);
  assert(info.has_duration);
  assert(info.duration_frames == HLS_DURATION_FRAMES);
  assert(info.seekable);

  f32 hls_pcm[1024];
  assert(ham_decoder_read(dec, hls_pcm, 1024, &err) == 1024);
  assert(has_signal(hls_pcm, 1024));
  assert(ham_decoder_seek(dec, 5000u, &actual, &err));
  assert(actual >= 5000u && actual <= info.duration_frames);
  assert(err.message == null);
  assert(ham_decoder_read(dec, hls_pcm, 128, &err) == 128);
  assert(atomic_load(&hls_server.hls_requests) > 0);
  assert(atomic_load(&hls_server.hls_segment_requests) > 0);
  assert(atomic_load(&hls_server.hls_header_requests) ==
         atomic_load(&hls_server.hls_requests));
  ham_decoder_close(dec);
  server_stop(&hls_server);

  test_server_t live_server = {0};
  server_start(&live_server, SERVER_HLS, wav, wav_size, &hls);
  assert(
      ham_source_init_url(&source, live_server.live_url, headers, 2000, &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err));
  assert(dec != null);
  assert(ham_decoder_info(dec, &info));
  assert(strcmp(info.codec, "aac") == 0);
  assert(!info.has_duration);
  assert(!info.seekable);
  assert(ham_decoder_read(dec, hls_pcm, 1024, &err) == 1024);
  assert(has_signal(hls_pcm, 1024));
  assert(ham_decoder_seek(dec, 64u, &actual, &err) == false);
  assert(err.message != null);
  assert(atomic_load(&live_server.hls_header_requests) ==
         atomic_load(&live_server.hls_requests));
  ham_decoder_close(dec);
  server_stop(&live_server);

  test_server_t dash_server = {0};
  server_start(&dash_server, SERVER_HLS, wav, wav_size, &hls);
  assert(
      ham_source_init_url(&source, dash_server.dash_url, headers, 2000, &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err));
  assert(dec != null);
  assert(ham_decoder_info(dec, &info));
  assert(strcmp(info.codec, "aac") == 0);
  assert(info.sample_rate == TEST_RATE);
  assert(info.channels == 1);
  assert(strcmp(info.channel_layout, "mono") == 0);
  assert(info.has_duration);
  assert(info.duration_frames > 0);
  assert(info.seekable);
  assert(ham_decoder_read(dec, hls_pcm, 1024, &err) == 1024);
  assert(has_signal(hls_pcm, 1024));
  assert(ham_decoder_seek(dec, 5000u, &actual, &err));
  assert(actual >= 5000u && actual <= info.duration_frames);
  assert(err.message == null);
  assert(ham_decoder_read(dec, hls_pcm, 128, &err) == 128);
  assert(atomic_load(&dash_server.hls_requests) > 0);
  assert(atomic_load(&dash_server.hls_segment_requests) > 0);
  assert(atomic_load(&dash_server.hls_header_requests) ==
         atomic_load(&dash_server.hls_requests));
  ham_decoder_close(dec);
  server_stop(&dash_server);

  test_server_t dash_live_server = {0};
  server_start(&dash_live_server, SERVER_HLS, wav, wav_size, &hls);
  assert(ham_source_init_url(&source, dash_live_server.dash_live_url, headers,
                             2000, &err));
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err));
  assert(dec != null);
  assert(ham_decoder_info(dec, &info));
  assert(strcmp(info.codec, "aac") == 0);
  assert(info.sample_rate == TEST_RATE);
  assert(info.channels == 1);
  assert(!info.has_duration);
  assert(!info.seekable);
  assert(ham_decoder_read(dec, hls_pcm, 1024, &err) == 1024);
  assert(has_signal(hls_pcm, 1024));
  assert(ham_decoder_seek(dec, 64u, &actual, &err) == false);
  assert(err.message != null);
  assert(atomic_load(&dash_live_server.hls_header_requests) ==
         atomic_load(&dash_live_server.hls_requests));
  ham_decoder_close(dec);
  server_stop(&dash_live_server);

  test_server_t hls_hang_server = {0};
  server_start(&hls_hang_server, SERVER_HLS_HANG_SEGMENT, wav, wav_size, &hls);
  assert(ham_source_init_url(&source, hls_hang_server.hls_url, headers, 250,
                             &err));
  assert(clock_gettime(CLOCK_MONOTONIC, &start_time) == 0);
  dec = null;
  assert(ham_decoder_open(&dec, arena, &source, &err) == false);
  assert(dec == null);
  assert(err.message != null);
  assert(clock_gettime(CLOCK_MONOTONIC, &end_time) == 0);
  assert(elapsed_ms(&start_time, &end_time) < 3000);
  server_stop(&hls_hang_server);

  alarm(0);
  arena_free(arena);
  return 0;
}
