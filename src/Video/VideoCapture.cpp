#include "VideoCapture.h"
#include "../Core/log.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <mutex>
#include <thread>

VideoCapture::VideoCapture()
{
}

VideoCapture::~VideoCapture()
{
    close();
}

int VideoCapture::InterruptCB(void *ctx)
{
    if (!ctx)
        return 0;
    return static_cast<std::atomic<int> *>(ctx)->load();
}

void VideoCapture::RequestInterrupt()
{
    m_stopRequested.store(true);
    is_enable_reconnect.store(false);
    m_interruptFlag.store(1);
}

void VideoCapture::init()
{
    static std::once_flag ffmpegInitOnce;
    std::call_once(ffmpegInitOnce, []() {
        avdevice_register_all();
        avformat_network_init();
        av_log_set_level(AV_LOG_FATAL);
    });

    if (av_format_ctx || av_codec_ctx || av_frame || av_packet || sws_scaler_ctx)
        close();

    is_connected = false;
    reconnect_attempts = 0;
    max_reconnect_attempts = 3;
    reconnect_interval = 1000;
    video_stream_index = -1;
    width = 0;
    height = 0;
    fps = 0;
    input_type.clear();
    sws_width = 0;
    sws_height = 0;
    sws_pix_fmt = AV_PIX_FMT_NONE;
    m_interruptFlag.store(0);
    m_stopRequested.store(false);
    is_enable_reconnect.store(false);
    LOG(INFO, "libCapture init success.");
}

bool VideoCapture::open(const char *url)
{
    if (!url || !*url) {
        LOG(ERRO, "Couldn't open empty video url");
        return false;
    }
    if (m_stopRequested.load()) {
        LOG(INFO, "Open cancelled by stop request");
        return false;
    }

    const std::string urlCopy(url);
    re_url = urlCopy;

    if (av_format_ctx || av_codec_ctx || av_frame || av_packet || sws_scaler_ctx)
        close();

    m_interruptFlag.store(0);
    is_connected = false;

    av_format_ctx = avformat_alloc_context();
    if (!av_format_ctx) {
        LOG(ERRO, "Couldn't create AVFormatContext");
        return false;
    }

    av_format_ctx->interrupt_callback.callback = InterruptCB;
    av_format_ctx->interrupt_callback.opaque = &m_interruptFlag;

    /* options rtsp */
    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "rtsp_transport", "tcp", 0);
    av_dict_set(&opts, "buffer_size", "1024000", 0);
    av_dict_set(&opts, "stimeout", "1000000", 0);
    av_dict_set(&opts, "max_delay", "1000000", 0);
    av_dict_set(&opts, "analyzeduration", "2000000", 0);
    av_dict_set(&opts, "probesize", "1000000", 0);

    const int openRet = avformat_open_input(&av_format_ctx, urlCopy.c_str(), nullptr, &opts);
    av_dict_free(&opts);
    if (openRet < 0) {
        LOG(ERRO, "Couldn't open video url %s (err=%d)", urlCopy.c_str(), openRet);
        goto cleanup;
    }

    if (avformat_find_stream_info(av_format_ctx, nullptr) < 0) {
        LOG(ERRO, "Couldn't find stream info from url %s", urlCopy.c_str());
        goto cleanup;
    }

    if (av_format_ctx->duration != AV_NOPTS_VALUE) {
        const int totalMs = static_cast<int>(av_format_ctx->duration / (AV_TIME_BASE / 1000));
        LOG(INFO, "total time : %dms", totalMs);
    }

    input_type = av_format_ctx->iformat && av_format_ctx->iformat->name
                     ? av_format_ctx->iformat->name
                     : "";
    LOG(INFO, "input type : %s", input_type.c_str());
    av_dump_format(av_format_ctx, 0, re_url.c_str(), 0);

    AVCodecParameters *av_codec_params = nullptr;
    const AVCodec *av_codec = nullptr;
    AVStream *av_stream = nullptr;

    for (unsigned int i = 0; i < av_format_ctx->nb_streams; ++i) {
        AVStream *stream = av_format_ctx->streams[i];
        if (!stream || !stream->codecpar)
            continue;
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO)
            continue;

        const AVCodec *decoder = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!decoder) {
            LOG(WARN, "Couldn't find decoder for video stream %u", i);
            continue;
        }

        const int streamWidth = stream->codecpar->width;
        const int streamHeight = stream->codecpar->height;
        if (streamWidth <= 0 || streamHeight <= 0 ||
            streamWidth > 4096 || streamHeight > 2160) {
            LOG(ERRO, "Invalid video stream size from url %s: %dx%d",
                urlCopy.c_str(), streamWidth, streamHeight);
            continue;
        }

        video_stream_index = static_cast<int>(i);
        av_codec_params = stream->codecpar;
        av_codec = decoder;
        av_stream = stream;
        width = streamWidth;
        height = streamHeight;
        fps = 0;
        if (av_stream->avg_frame_rate.den > 0 && av_stream->avg_frame_rate.num > 0) {
            fps = av_stream->avg_frame_rate.num / av_stream->avg_frame_rate.den;
        } else if (av_stream->r_frame_rate.den > 0 && av_stream->r_frame_rate.num > 0) {
            fps = av_stream->r_frame_rate.num / av_stream->r_frame_rate.den;
        }
        time_base = av_stream->time_base;
        break;
    }

    if (video_stream_index == -1 || !av_codec_params || !av_codec) {
        LOG(ERRO, "Couldn't find valid video stream from url %s", urlCopy.c_str());
        goto cleanup;
    }

    av_codec_ctx = avcodec_alloc_context3(av_codec);
    if (!av_codec_ctx) {
        LOG(ERRO, "Couldn't create AVCodecContext");
        goto cleanup;
    }

    if (avcodec_parameters_to_context(av_codec_ctx, av_codec_params) < 0) {
        LOG(ERRO, "Couldn't initialize AVCodecContext");
        goto cleanup;
    }
    if (avcodec_open2(av_codec_ctx, av_codec, nullptr) < 0) {
        LOG(ERRO, "Couldn't open codec");
        goto cleanup;
    }

    av_frame = av_frame_alloc();
    if (!av_frame) {
        LOG(ERRO, "Couldn't allocate AVFrame");
        goto cleanup;
    }
    av_packet = av_packet_alloc();
    if (!av_packet) {
        LOG(ERRO, "Couldn't allocate AVPacket");
        goto cleanup;
    }

    sws_width = 0;
    sws_height = 0;
    sws_pix_fmt = AV_PIX_FMT_NONE;
    is_connected = true;
    reconnect_attempts = 0;
    LOG(INFO, "libCapture open url success.");
    return true;

cleanup:
    if (av_packet)
        av_packet_free(&av_packet);
    if (av_frame)
        av_frame_free(&av_frame);
    if (av_codec_ctx)
        avcodec_free_context(&av_codec_ctx);
    if (av_format_ctx)
        avformat_close_input(&av_format_ctx);
    if (sws_scaler_ctx) {
        sws_freeContext(sws_scaler_ctx);
        sws_scaler_ctx = nullptr;
    }
    av_format_ctx = nullptr;
    av_codec_ctx = nullptr;
    av_frame = nullptr;
    av_packet = nullptr;
    video_stream_index = -1;
    is_connected = false;
    width = 0;
    height = 0;
    fps = 0;
    input_type.clear();
    sws_width = 0;
    sws_height = 0;
    sws_pix_fmt = AV_PIX_FMT_NONE;
    return false;
}

bool VideoCapture::reconnect()
{
    if (m_stopRequested.load() || !is_enable_reconnect.load())
        return false;

    const std::string url = re_url;
    if (url.empty())
        return false;

    close();
    reconnect_attempts = 0;

    while (reconnect_attempts < max_reconnect_attempts &&
           is_enable_reconnect.load() && !m_stopRequested.load()) {
        LOG(INFO, "Attempting to reconnect... (%d/%d)",
            reconnect_attempts + 1, max_reconnect_attempts);
        if (open(url.c_str())) {
            reconnect_attempts = 0;
            LOG(INFO, "Reconnection successful.");
            return true;
        }

        ++reconnect_attempts;
        int slept = 0;
        while (slept < reconnect_interval &&
               is_enable_reconnect.load() && !m_stopRequested.load()) {
            const int step = (std::min)(100, reconnect_interval - slept);
            std::this_thread::sleep_for(std::chrono::milliseconds(step));
            slept += step;
        }
    }

    LOG(ERRO, "Failed to reconnect after %d attempts.", max_reconnect_attempts);
    return false;
}

bool VideoCapture::decode(VideoFrame &frame)
{
    frame.data.clear();
    frame.width = 0;
    frame.height = 0;

    if (m_stopRequested.load())
        return false;

    if (!is_connected) {
        LOG(WARN, "decode: Not connected");
        return false;
    }

    if (!av_format_ctx || !av_codec_ctx || !av_frame || !av_packet) {
        LOG(ERRO, "decode: FFmpeg contexts not properly initialized");
        if (is_enable_reconnect.load() && !m_stopRequested.load() && reconnect()) {
            // Continue with the reconnected contexts.
        } else {
            return false;
        }
    }

    char errStr[256] = {0};

    while (is_connected && !m_stopRequested.load()) {
        if (!av_format_ctx || !av_packet || !av_codec_ctx || !av_frame) {
            LOG(ERRO, "decode: Context became null during loop");
            if (is_enable_reconnect.load() && !m_stopRequested.load() && reconnect())
                continue;
            return false;
        }

        int ret = av_read_frame(av_format_ctx, av_packet);

        if (ret < 0) {
            av_packet_unref(av_packet);
            if (m_stopRequested.load())
                return false;

            if (ret == AVERROR_EOF || ret == AVERROR_EXIT) {
                LOG(INFO, "decode: End of stream or exit signal reached (err=%d)", ret);
                if (is_enable_reconnect.load() && reconnect())
                    continue;
                return false;
            }

            av_strerror(ret, errStr, sizeof(errStr));
            LOG(ERRO, "decode: av_read_frame failed: %s (err=%d)", errStr, ret);
            if (is_enable_reconnect.load() && reconnect())
                continue;
            return false;
        }

        if (av_packet->stream_index != video_stream_index) {
            av_packet_unref(av_packet);
            continue;
        }

        if (av_packet->data == nullptr || av_packet->size <= 0 ||
            av_packet->size > 10 * 1024 * 1024) {
            LOG(WARN, "decode: Invalid packet");
            av_packet_unref(av_packet);
            continue;
        }

        int response = avcodec_send_packet(av_codec_ctx, av_packet);
        av_packet_unref(av_packet);

        if (response < 0) {
            if (response == AVERROR(EAGAIN))
                continue;

            av_strerror(response, errStr, sizeof(errStr));
            LOG(ERRO, "decode: Failed to send packet: %s", errStr);

            if (response == AVERROR(EINVAL) || response == AVERROR(ENOMEM) ||
                response == AVERROR_INVALIDDATA) {
                avcodec_flush_buffers(av_codec_ctx);
            }

            if (m_stopRequested.load())
                return false;
            if (is_enable_reconnect.load() && reconnect())
                continue;
            return false;
        }

        response = avcodec_receive_frame(av_codec_ctx, av_frame);

        if (response == AVERROR(EAGAIN))
            continue;
        if (response == AVERROR_EOF) {
            LOG(INFO, "decode: Decoder EOF");
            if (is_enable_reconnect.load() && reconnect())
                continue;
            return false;
        }
        if (response < 0) {
            av_strerror(response, errStr, sizeof(errStr));
            LOG(ERRO, "decode: Failed to receive frame: %s", errStr);
            if (m_stopRequested.load())
                return false;
            if (is_enable_reconnect.load() && reconnect())
                continue;
            return false;
        }

        const int format = av_frame->format;
        const int frameWidth = av_frame->width;
        const int frameHeight = av_frame->height;
        if (format < 0 || format >= AV_PIX_FMT_NB ||
            frameWidth <= 0 || frameHeight <= 0) {
            LOG(ERRO, "decode: Corrupted frame format(%d) or size(%dx%d)",
                format, frameWidth, frameHeight);
            av_frame_unref(av_frame);
            continue;
        }

        if (!av_frame->data[0] || !av_frame->buf[0]) {
            LOG(ERRO, "decode: Invalid frame data");
            av_frame_unref(av_frame);
            continue;
        }

        if (av_frame->linesize[0] <= 0) {
            LOG(ERRO, "decode: Invalid frame dimensions");
            av_frame_unref(av_frame);
            continue;
        }

        if (frameWidth > 4096 || frameHeight > 2160) {
            LOG(ERRO, "decode: Unreasonable resolution: %dx%d", frameWidth, frameHeight);
            av_frame_unref(av_frame);
            continue;
        }

        const AVPixelFormat frameFormat = static_cast<AVPixelFormat>(format);
        const bool resolutionChanged =
            (frameWidth != sws_width || frameHeight != sws_height);
        const bool pixFmtChanged = (frameFormat != sws_pix_fmt);
        if (resolutionChanged) {
            LOG(INFO, "decode: Resolution changed: %dx%d -> %dx%d",
                sws_width, sws_height, frameWidth, frameHeight);
        }

        if (!sws_scaler_ctx || resolutionChanged || pixFmtChanged) {
            if (sws_scaler_ctx) {
                sws_freeContext(sws_scaler_ctx);
                sws_scaler_ctx = nullptr;
            }

            sws_scaler_ctx = sws_getContext(
                frameWidth, frameHeight, frameFormat,
                frameWidth, frameHeight, AV_PIX_FMT_RGBA,
                SWS_BILINEAR, nullptr, nullptr, nullptr);

            if (!sws_scaler_ctx) {
                LOG(ERRO, "decode: Failed to create SWS context");
                sws_width = 0;
                sws_height = 0;
                sws_pix_fmt = AV_PIX_FMT_NONE;
                av_frame_unref(av_frame);
                continue;
            }

            sws_width = frameWidth;
            sws_height = frameHeight;
            sws_pix_fmt = frameFormat;
            width = frameWidth;
            height = frameHeight;
        }

        const std::size_t pixelCount =
            static_cast<std::size_t>(frameWidth) * static_cast<std::size_t>(frameHeight);
        if (pixelCount == 0 ||
            pixelCount > (std::numeric_limits<std::size_t>::max() / 4)) {
            LOG(ERRO, "decode: Invalid frame buffer size");
            av_frame_unref(av_frame);
            continue;
        }

        frame.data.resize(pixelCount * 4);
        uint8_t *dest[4] = {frame.data.data(), nullptr, nullptr, nullptr};
        int destLinesize[4] = {frameWidth * 4, 0, 0, 0};

        const int scaleRet = sws_scale(
            sws_scaler_ctx,
            av_frame->data, av_frame->linesize,
            0, frameHeight,
            dest, destLinesize);

        if (scaleRet != frameHeight) {
            LOG(ERRO, "decode: sws_scale failed");
            av_frame_unref(av_frame);
            if (sws_scaler_ctx) {
                sws_freeContext(sws_scaler_ctx);
                sws_scaler_ctx = nullptr;
            }
            sws_width = 0;
            sws_height = 0;
            sws_pix_fmt = AV_PIX_FMT_NONE;
            frame.data.clear();
            frame.width = 0;
            frame.height = 0;
            continue;
        }

        frame.width = frameWidth;
        frame.height = frameHeight;
        av_frame_unref(av_frame);
        return true;
    }

    LOG(WARN, "decode: Exited loop without frame");
    return false;
}

bool VideoCapture::close()
{
    m_interruptFlag.store(1);
    is_connected = false;

    if (av_packet)
        av_packet_free(&av_packet);
    if (av_frame)
        av_frame_free(&av_frame);
    if (av_codec_ctx)
        avcodec_free_context(&av_codec_ctx);
    if (av_format_ctx)
        avformat_close_input(&av_format_ctx);
    if (sws_scaler_ctx) {
        sws_freeContext(sws_scaler_ctx);
        sws_scaler_ctx = nullptr;
    }

    av_format_ctx = nullptr;
    av_codec_ctx = nullptr;
    av_packet = nullptr;
    av_frame = nullptr;

    sws_width = 0;
    sws_height = 0;
    sws_pix_fmt = AV_PIX_FMT_NONE;

    video_stream_index = -1;
    reconnect_attempts = 0;
    width = 0;
    height = 0;
    fps = 0;
    input_type.clear();

    LOG(INFO, "VideoCapture closed successfully");
    return true;
}
