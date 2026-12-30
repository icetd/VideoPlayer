#ifndef VIDEO_CAPTURE_H
#define VIDEO_CAPTURE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stdint.h"
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <libavdevice/avdevice.h>
#include <libavutil/imgutils.h>

#ifdef __cplusplus
}
#endif

#include <atomic>
#include <string>
#include <vector>

struct VideoFrame
{
    std::vector<uint8_t> data;
    int width = 0;
    int height = 0;
};

class VideoCapture
{
public:
    VideoCapture();
    ~VideoCapture();
    void init();
    bool open(const char *url);
    bool decode(VideoFrame &frame);
    bool close();

    bool reconnect();
    void RequestInterrupt();

    int getWidth() { return width; }
    int getHeight() { return height; }
    int getFps() { return fps; }
    std::string &getInputType() { return input_type; }

    void setReconnect(bool status) { is_enable_reconnect.store(status); }
    void setReconnectParams(int maxAttempts, int intervalMs)
    {
        max_reconnect_attempts = maxAttempts;
        reconnect_interval = intervalMs;
    }

private:
    int width = 0;
    int height = 0;
    int fps = 0;
    std::string input_type;

    int video_stream_index = -1;
    AVRational time_base = {0, 1};
    AVFormatContext *av_format_ctx = nullptr;
    AVCodecContext *av_codec_ctx = nullptr;
    AVFrame *av_frame = nullptr;
    AVPacket *av_packet = nullptr;
    SwsContext *sws_scaler_ctx = nullptr;
    int sws_width = 0;
    int sws_height = 0;
    AVPixelFormat sws_pix_fmt = AV_PIX_FMT_NONE;

    int reconnect_attempts = 0;     // 当前重连尝试次数
    int max_reconnect_attempts = 3; // 最大重连次数
    int reconnect_interval = 1000;  // 重连间隔（毫秒）
    std::atomic<bool> is_enable_reconnect{false};
    bool is_connected = false;

    std::string re_url;
    std::atomic<int> m_interruptFlag{0};
    std::atomic<bool> m_stopRequested{false};

    static int InterruptCB(void *ctx);
};

#endif
