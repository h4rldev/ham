#ifndef HAM_FFMPEG_TYPES_H
#define HAM_FFMPEG_TYPES_H

/**
 * @file ffmpeg_types.h
 * @brief FFmpeg type aliases for convention cleanliness.
 */

/***********************************/

#include <libavcodec/avcodec.h>
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
#include <libavutil/rational.h>
#include <libavutil/samplefmt.h>
#include <libavutil/tx.h>
#include <libswresample/swresample.h>

/***********************************/

/** @brief Alias for @c AVChannelLayout. */
typedef AVChannelLayout av_channel_layout_t;

/** @brief Alias for @c AVComplexFloat. */
typedef AVComplexFloat av_complex_float_t;

/** @brief Alias for @c AVTXContext. */
typedef AVTXContext av_tx_context_t;

/** @brief Alias for @c AVTXType. */
typedef enum AVTXType av_tx_type_t;

/** @brief Alias for @c av_tx_fn. */
typedef av_tx_fn av_tx_fn_t;

/** @brief Alias for @c AVIOContext. */
typedef AVIOContext av_io_context_t;

/** @brief Alias for @c AVCodecContext. */
typedef AVCodecContext av_codec_context_t;

/** @brief Alias for @c AVDictionary. */
typedef AVDictionary av_dictionary_t;

/** @brief Alias for @c AVDictionaryEntry. */
typedef AVDictionaryEntry av_dictionary_entry_t;

/** @brief Alias for @c AVPacket. */
typedef AVPacket av_packet_t;

/** @brief Alias for @c AVFormatContext. */
typedef AVFormatContext av_format_context_t;

/** @brief Alias for @c AVFrame. */
typedef AVFrame av_frame_t;

/** @brief Alias for @c AVRational. */
typedef AVRational av_rational_t;

/** @brief Alias for @c enum AVSampleFormat. */
typedef enum AVSampleFormat av_sample_format_t;

/** @brief Alias for @c AVStream. */
typedef AVStream av_stream_t;

/** @brief Alias for @c SwrContext. */
typedef SwrContext swr_context_t;

#endif // !HAM_FFMPEG_TYPES_H
