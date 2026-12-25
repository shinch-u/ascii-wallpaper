#include "thumbnail.h"
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/display.h>
#include <libswscale/swscale.h>
}
#include <algorithm>
#include <cstring>

static std::wstring ffError(int code) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buf, sizeof(buf));
    return utf8ToWide(buf);
}

bool makeThumbnail(const std::wstring& path, Thumbnail& out, MediaInfo* info, std::wstring* error) {
    out = Thumbnail{};
    AVFormatContext* fmt = nullptr;
    AVCodecContext* ctx = nullptr;
    AVFrame* frame = nullptr;
    AVPacket* pkt = nullptr;
    SwsContext* sws = nullptr;
    std::string fail;
    std::string utf = wideToUtf8(path);
    int r = avformat_open_input(&fmt, utf.c_str(), nullptr, nullptr);
    if (r < 0) { fail = "Не удалось открыть файл: " + wideToUtf8(ffError(r)); goto done; }
    r = avformat_find_stream_info(fmt, nullptr);
    if (r < 0) { fail = "Не удалось прочитать файл: " + wideToUtf8(ffError(r)); goto done; }
    {
        const AVCodec* dec = nullptr;
        int idx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &dec, 0);
        if (idx < 0 || !dec) { fail = "В файле не найден видеопоток или изображение"; goto done; }
        AVStream* st = fmt->streams[idx];
        ctx = avcodec_alloc_context3(dec);
        if (!ctx) { fail = "Недостаточно памяти для декодера"; goto done; }
        r = avcodec_parameters_to_context(ctx, st->codecpar);
        if (r < 0) { fail = "Не удалось открыть параметры видео"; goto done; }
        ctx->pkt_timebase = st->time_base;
        ctx->thread_count = 1;
        r = avcodec_open2(ctx, dec, nullptr);
        if (r < 0) { fail = "Формат не поддерживается для обложки: " + wideToUtf8(ffError(r)); goto done; }
        frame = av_frame_alloc();
        pkt = av_packet_alloc();
        if (!frame || !pkt) { fail = "Недостаточно памяти"; goto done; }
        bool got = false;
        while (!got && av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index == idx) {
                r = avcodec_send_packet(ctx, pkt);
                if (r >= 0) {
                    r = avcodec_receive_frame(ctx, frame);
                    if (r == 0) got = true;
                }
            }
            av_packet_unref(pkt);
        }
        if (!got) {
            if (avcodec_send_packet(ctx, nullptr) >= 0 && avcodec_receive_frame(ctx, frame) == 0) got = true;
        }
        if (!got) { fail = "Не удалось получить кадр из файла"; goto done; }
        if (info) {
            info->width = frame->width;
            info->height = frame->height;
            AVRational fr = av_guess_frame_rate(fmt, st, nullptr);
            info->fps = fr.num > 0 && fr.den > 0 ? av_q2d(fr) : 0.0;
            double dur = 0.0;
            if (st->duration != AV_NOPTS_VALUE) dur = st->duration * av_q2d(st->time_base);
            else if (fmt->duration != AV_NOPTS_VALUE) dur = fmt->duration / (double)AV_TIME_BASE;
            info->duration = std::max(0.0, dur);
            info->codec = utf8ToWide(dec->name ? dec->name : "");
        }
        const int TW = 320, TH = 180;
        int srcW = frame->width, srcH = frame->height;
        if (srcW <= 0 || srcH <= 0) { fail = "Некорректный размер изображения"; goto done; }
        double scale = std::min((double)TW / srcW, (double)TH / srcH);
        int dstW = std::max(1, (int)std::lround(srcW * scale));
        int dstH = std::max(1, (int)std::lround(srcH * scale));
        sws = sws_getContext(srcW, srcH, (AVPixelFormat)frame->format, dstW, dstH, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) { fail = "Формат пикселей не поддерживается"; goto done; }
        std::vector<uint8_t> tmp((size_t)dstW * dstH * 4, 0);
        uint8_t* dstData[4] = { tmp.data(), nullptr, nullptr, nullptr };
        int dstLines[4] = { dstW * 4, 0, 0, 0 };
        sws_scale(sws, frame->data, frame->linesize, 0, srcH, dstData, dstLines);
        out.width = TW; out.height = TH;
        out.bgra.assign((size_t)TW * TH * 4, 0);
        for (int y = 0; y < TH; ++y) {
            for (int x = 0; x < TW; ++x) {
                uint8_t* p = out.bgra.data() + ((size_t)y * TW + x) * 4;
                p[0] = 11; p[1] = 13; p[2] = 18; p[3] = 255;
            }
        }
        int ox = (TW - dstW) / 2, oy = (TH - dstH) / 2;
        for (int y = 0; y < dstH; ++y) {
            memcpy(out.bgra.data() + ((size_t)(oy + y) * TW + ox) * 4, tmp.data() + (size_t)y * dstW * 4, (size_t)dstW * 4);
        }
    }
done:
    if (sws) sws_freeContext(sws);
    if (pkt) av_packet_free(&pkt);
    if (frame) av_frame_free(&frame);
    if (ctx) avcodec_free_context(&ctx);
    if (fmt) avformat_close_input(&fmt);
    if (!fail.empty()) {
        if (error) *error = utf8ToWide(fail);
        return false;
    }
    return out.valid();
}
