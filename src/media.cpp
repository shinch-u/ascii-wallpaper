#include "media.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libswscale/swscale.h>
}

using Microsoft::WRL::ComPtr;

static std::wstring avErrorText(int code) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buf, sizeof(buf));
    return utf8ToWide(buf);
}

static enum AVPixelFormat selectHwFormat(AVCodecContext*, const enum AVPixelFormat* formats) {
    for (const enum AVPixelFormat* p = formats; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_D3D11) return *p;
    }
    return AV_PIX_FMT_NONE;
}

struct MediaDecoder::Impl {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* codec = nullptr;
    AVStream* stream = nullptr;
    int videoIndex = -1;
    AVFrame* frame = nullptr;
    AVPacket* packet = nullptr;
    AVBufferRef* hwDevice = nullptr;
    bool pendingPacket = false;
    bool demuxEof = false;
    bool flushSent = false;
    bool imageOnly = false;
    bool hasOrigin = false;
    int64_t originPts = 0;
    int64_t frameIndex = 0;
    double timeBase = 0.0;
    double durationSec = 0.0;
    double fpsVal = 30.0;
    double lastPts = 0.0;
    int width = 0, height = 0;
    std::wstring codecName;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VideoDevice> videoDevice;
    ComPtr<ID3D11VideoContext> videoContext;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoProcessorOutputView> outputView;
    ComPtr<ID3D11Texture2D> rgbTexture;
    ComPtr<ID3D11ShaderResourceView> rgbView;
    int outW = 0, outH = 0;

    ~Impl() { close(); }

    void close() {
        outputView.Reset(); processor.Reset(); enumerator.Reset();
        rgbView.Reset(); rgbTexture.Reset();
        videoContext.Reset(); videoDevice.Reset();
        context.Reset(); device.Reset();
        if (packet) av_packet_free(&packet);
        if (frame) av_frame_free(&frame);
        if (codec) avcodec_free_context(&codec);
        if (hwDevice) av_buffer_unref(&hwDevice);
        if (fmt) avformat_close_input(&fmt);
        stream = nullptr; videoIndex = -1;
        pendingPacket = demuxEof = flushSent = false;
    }

    bool createHardwareOutput(std::wstring& error) {
        if (rgbTexture) return true;
        if (!videoDevice || !videoContext || !enumerator || !processor) {
            error = L"Видеопроцессор Direct3D не готов";
            return false;
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = (UINT)outW;
        td.Height = (UINT)outH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr = device->CreateTexture2D(&td, nullptr, &rgbTexture);
        if (FAILED(hr)) { error = L"Не удалось создать кадровую текстуру: " + hresultText(hr); return false; }
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        hr = device->CreateShaderResourceView(rgbTexture.Get(), &sv, &rgbView);
        if (FAILED(hr)) { error = L"Не удалось создать представление кадровой текстуры: " + hresultText(hr); return false; }
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
        ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        ovd.Texture2D.MipSlice = 0;
        hr = videoDevice->CreateVideoProcessorOutputView(rgbTexture.Get(), enumerator.Get(), &ovd, &outputView);
        if (FAILED(hr)) { error = L"Не удалось создать выход видеопроцессора: " + hresultText(hr); return false; }
        return true;
    }

    bool setupVideoProcessor(AVFrame* f, std::wstring& error) {
        auto* tex = reinterpret_cast<ID3D11Texture2D*>(f->data[0]);
        if (!tex) { error = L"Декодер не передал видеотекстуру"; return false; }
        D3D11_TEXTURE2D_DESC texDesc{};
        tex->GetDesc(&texDesc);
        outW = f->width; outH = f->height;
        double scale = std::min(1.0, 1920.0 / std::max(outW, outH));
        outW = std::max(2, (int)std::lround(outW * scale));
        outH = std::max(2, (int)std::lround(outH * scale));
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth = texDesc.Width;
        cd.InputHeight = texDesc.Height;
        cd.OutputWidth = (UINT)outW;
        cd.OutputHeight = (UINT)outH;
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        AVRational fr = stream ? stream->avg_frame_rate : AVRational{ 60, 1 };
        if (fr.num <= 0 || fr.den <= 0) fr = AVRational{ 60, 1 };
        int rateNum = std::clamp(fr.num, 1, 240), rateDen = std::max(1, fr.den);
        cd.InputFrameRate = { (UINT)rateNum, (UINT)rateDen };
        cd.OutputFrameRate = { (UINT)rateNum, (UINT)rateDen };
        HRESULT hr = videoDevice->CreateVideoProcessorEnumerator(&cd, &enumerator);
        if (FAILED(hr)) { error = L"Видеокарта не поддерживает преобразование этого видео: " + hresultText(hr); return false; }
        hr = videoDevice->CreateVideoProcessor(enumerator.Get(), 0, &processor);
        if (FAILED(hr)) { error = L"Не удалось создать видеопроцессор: " + hresultText(hr); return false; }
        if (!createHardwareOutput(error)) return false;
        videoContext->VideoProcessorSetStreamFrameFormat(processor.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        RECT src{ 0, 0, f->width, f->height };
        RECT dst{ 0, 0, outW, outH };
        videoContext->VideoProcessorSetStreamSourceRect(processor.Get(), 0, TRUE, &src);
        videoContext->VideoProcessorSetStreamDestRect(processor.Get(), 0, TRUE, &dst);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE outCs{};
        outCs.Usage = 0;
        outCs.RGB_Range = 1;
        outCs.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        videoContext->VideoProcessorSetOutputColorSpace(processor.Get(), &outCs);
        return true;
    }

    bool uploadHardwareFrame(AVFrame* f, std::wstring& error) {
        if (!processor) {
            if (!setupVideoProcessor(f, error)) return false;
        }
        auto* tex = reinterpret_cast<ID3D11Texture2D*>(f->data[0]);
        UINT slice = (UINT)(uintptr_t)f->data[1];
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
        ivd.FourCC = 0;
        ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        ivd.Texture2D.MipSlice = 0;
        ivd.Texture2D.ArraySlice = slice;
        ComPtr<ID3D11VideoProcessorInputView> inputView;
        HRESULT hr = videoDevice->CreateVideoProcessorInputView(tex, enumerator.Get(), &ivd, &inputView);
        if (FAILED(hr)) { error = L"Не удалось получить кадр декодера: " + hresultText(hr); return false; }
        D3D11_VIDEO_PROCESSOR_STREAM st{};
        st.Enable = TRUE;
        st.OutputIndex = 0;
        st.InputFrameOrField = 0;
        st.pInputSurface = inputView.Get();
        hr = videoContext->VideoProcessorBlt(processor.Get(), outputView.Get(), 0, 1, &st);
        if (FAILED(hr)) { error = L"Ошибка преобразования кадра видеокартой: " + hresultText(hr); return false; }
        return true;
    }

    bool uploadSoftwareFrame(AVFrame* f, std::wstring& error) {
        int sw = f->width, sh = f->height;
        if (sw <= 0 || sh <= 0) { error = L"Некорректный размер кадра"; return false; }
        if (!rgbTexture) {
            outW = sw; outH = sh;
            double scale = std::min(1.0, 1920.0 / std::max(outW, outH));
            outW = std::max(2, (int)std::lround(outW * scale));
            outH = std::max(2, (int)std::lround(outH * scale));
        }
        SwsContext* sws = sws_getContext(sw, sh, (AVPixelFormat)f->format, outW, outH, AV_PIX_FMT_BGRA, SWS_BICUBIC, nullptr, nullptr, nullptr);
        if (!sws) { error = L"Формат изображения не поддерживается"; return false; }
        std::vector<uint8_t> pixels((size_t)outW * outH * 4, 0);
        uint8_t* dst[4] = { pixels.data(), nullptr, nullptr, nullptr };
        int lines[4] = { outW * 4, 0, 0, 0 };
        int rows = sws_scale(sws, f->data, f->linesize, 0, sh, dst, lines);
        sws_freeContext(sws);
        if (rows <= 0) { error = L"Не удалось преобразовать изображение"; return false; }
        if (!rgbTexture) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = (UINT)outW; td.Height = (UINT)outH;
            td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = pixels.data();
            init.SysMemPitch = (UINT)(outW * 4);
            HRESULT hr = device->CreateTexture2D(&td, &init, &rgbTexture);
            if (FAILED(hr)) { error = L"Не удалось загрузить фото в видеопамять: " + hresultText(hr); return false; }
            D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
            sv.Format = td.Format;
            sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            sv.Texture2D.MipLevels = 1;
            hr = device->CreateShaderResourceView(rgbTexture.Get(), &sv, &rgbView);
            if (FAILED(hr)) { error = L"Не удалось создать представление фото"; return false; }
        } else {
            D3D11_BOX box{ 0, 0, 0, (UINT)outW, (UINT)outH, 1 };
            context->UpdateSubresource(rgbTexture.Get(), 0, &box, pixels.data(), (UINT)(outW * 4), 0);
        }
        return true;
    }
};

MediaDecoder::MediaDecoder() : p_(std::make_unique<Impl>()) {}
MediaDecoder::~MediaDecoder() = default;

bool MediaDecoder::open(const std::wstring& path, bool imageOnly, ID3D11Device* device, ID3D11DeviceContext* context,
                        bool hasKnownOrigin, int64_t knownOrigin, std::wstring& error) {
    p_->close();
    p_->imageOnly = imageOnly;
    p_->hasOrigin = hasKnownOrigin;
    p_->originPts = knownOrigin;
    p_->device = device;
    p_->context = context;
    if (!device || !context) { error = L"Графическое устройство недоступно"; return false; }
    std::string utf = wideToUtf8(path);
    int r = avformat_open_input(&p_->fmt, utf.c_str(), nullptr, nullptr);
    if (r < 0) { error = L"Не удалось открыть файл: " + avErrorText(r); p_->close(); return false; }
    r = avformat_find_stream_info(p_->fmt, nullptr);
    if (r < 0) { error = L"Не удалось прочитать параметры файла: " + avErrorText(r); p_->close(); return false; }
    const AVCodec* dec = nullptr;
    p_->videoIndex = av_find_best_stream(p_->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &dec, 0);
    if (p_->videoIndex < 0 || !dec) { error = L"В файле нет видеопотока или изображения"; p_->close(); return false; }
    p_->stream = p_->fmt->streams[p_->videoIndex];
    p_->timeBase = av_q2d(p_->stream->time_base);
    p_->codecName = utf8ToWide(dec->name ? dec->name : "video");
    p_->codec = avcodec_alloc_context3(dec);
    if (!p_->codec) { error = L"Недостаточно памяти для декодера"; p_->close(); return false; }
    r = avcodec_parameters_to_context(p_->codec, p_->stream->codecpar);
    if (r < 0) { error = L"Не удалось скопировать параметры видео: " + avErrorText(r); p_->close(); return false; }
    p_->codec->pkt_timebase = p_->stream->time_base;
    p_->width = p_->codec->width;
    p_->height = p_->codec->height;
    AVRational fr = av_guess_frame_rate(p_->fmt, p_->stream, nullptr);
    p_->fpsVal = fr.num > 0 && fr.den > 0 ? av_q2d(fr) : 30.0;
    if (!std::isfinite(p_->fpsVal) || p_->fpsVal <= 0.0 || p_->fpsVal > 1000.0) p_->fpsVal = 30.0;
    if (p_->stream->duration != AV_NOPTS_VALUE) p_->durationSec = p_->stream->duration * p_->timeBase;
    else if (p_->fmt->duration != AV_NOPTS_VALUE) p_->durationSec = p_->fmt->duration / (double)AV_TIME_BASE;
    if (!(p_->durationSec > 0.0)) p_->durationSec = 0.0;

    if (!imageOnly) {
        AVBufferRef* hw = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
        if (!hw) { error = L"Не удалось создать контекст аппаратного декодера D3D11VA"; p_->close(); return false; }
        AVHWDeviceContext* devCtx = (AVHWDeviceContext*)hw->data;
        AVD3D11VADeviceContext* d3d = (AVD3D11VADeviceContext*)devCtx->hwctx;
        device->AddRef();
        d3d->device = device;
        r = av_hwdevice_ctx_init(hw);
        if (r < 0) { av_buffer_unref(&hw); error = L"Не удалось инициализировать аппаратный декодер: " + avErrorText(r); p_->close(); return false; }
        p_->hwDevice = hw;
        p_->codec->hw_device_ctx = av_buffer_ref(hw);
        p_->codec->get_format = selectHwFormat;
    } else {
        p_->codec->thread_count = 1;
    }
    r = avcodec_open2(p_->codec, dec, nullptr);
    if (r < 0) {
        error = (imageOnly ? L"Не удалось открыть изображение: " : L"Аппаратный декодер не поддерживает этот файл: ") + avErrorText(r);
        p_->close();
        return false;
    }
    if (!imageOnly) {
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&p_->videoDevice))) ||
            FAILED(context->QueryInterface(IID_PPV_ARGS(&p_->videoContext)))) {
            error = L"Видеокарта не поддерживает обработку видео через Direct3D 11";
            p_->close();
            return false;
        }
    }
    p_->frame = av_frame_alloc();
    p_->packet = av_packet_alloc();
    if (!p_->frame || !p_->packet) { error = L"Недостаточно памяти для декодера"; p_->close(); return false; }
    return true;
}

MediaDecoder::Next MediaDecoder::nextFrame(double& ptsSeconds, std::wstring& error) {
    Impl& p = *p_;
    if (!p.codec || !p.frame || !p.packet) { error = L"Декодер закрыт"; return Next::Error; }
    for (;;) {
        av_frame_unref(p.frame);
        int ret = avcodec_receive_frame(p.codec, p.frame);
        if (ret == 0) {
            int64_t pts = p.frame->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE) pts = p.frame->pts;
            if (pts != AV_NOPTS_VALUE) {
                if (!p.hasOrigin) { p.originPts = pts; p.hasOrigin = true; }
                ptsSeconds = (pts - p.originPts) * p.timeBase;
            } else {
                ptsSeconds = (double)p.frameIndex / p.fpsVal;
                if (!p.hasOrigin) { p.originPts = 0; p.hasOrigin = true; }
            }
            ++p.frameIndex;
            p.lastPts = ptsSeconds;
            if (!p.imageOnly) {
                if (p.frame->format != AV_PIX_FMT_D3D11) {
                    error = L"Видеокарта не смогла декодировать этот ролик аппаратно";
                    return Next::Error;
                }
                if (!p.uploadHardwareFrame(p.frame, error)) return Next::Error;
            } else {
                if (!p.uploadSoftwareFrame(p.frame, error)) return Next::Error;
            }
            return Next::Frame;
        }
        if (ret == AVERROR_EOF) {
            if (!(p.durationSec > 0.0)) p.durationSec = std::max(0.0, p.lastPts + 1.0 / p.fpsVal);
            return Next::End;
        }
        if (ret != AVERROR(EAGAIN)) { error = L"Ошибка декодирования: " + avErrorText(ret); return Next::Error; }

        bool accepted = false;
        for (;;) {
            if (!p.pendingPacket) {
                if (p.demuxEof) {
                    if (!p.flushSent) {
                        int fr = avcodec_send_packet(p.codec, nullptr);
                        p.flushSent = true;
                        if (fr < 0 && fr != AVERROR_EOF) { error = L"Ошибка завершения декодирования: " + avErrorText(fr); return Next::Error; }
                    }
                    accepted = true;
                    break;
                }
                int rr = av_read_frame(p.fmt, p.packet);
                if (rr == AVERROR_EOF) { p.demuxEof = true; continue; }
                if (rr < 0) { error = L"Ошибка чтения файла: " + avErrorText(rr); return Next::Error; }
                if (p.packet->stream_index != p.videoIndex) { av_packet_unref(p.packet); continue; }
                p.pendingPacket = true;
            }
            int sr = avcodec_send_packet(p.codec, p.packet);
            if (sr == 0) { av_packet_unref(p.packet); p.pendingPacket = false; accepted = true; break; }
            if (sr == AVERROR(EAGAIN)) { accepted = true; break; }
            if (sr < 0) { error = L"Ошибка передачи кадра декодеру: " + avErrorText(sr); return Next::Error; }
        }
        if (!accepted) return Next::Error;
    }
}

bool MediaDecoder::seekTo(double positionSeconds, std::wstring& error) {
    Impl& p = *p_;
    if (!p.fmt || !p.codec || !p.stream) { error = L"Декодер закрыт"; return false; }
    if (!p.hasOrigin) { error = L"Неизвестна начальная позиция ролика"; return false; }
    int64_t target = p.originPts;
    if (p.timeBase > 0.0) target += (int64_t)std::llround(std::max(0.0, positionSeconds) / p.timeBase);
    int r = av_seek_frame(p.fmt, p.videoIndex, target, AVSEEK_FLAG_BACKWARD);
    if (r < 0) { error = L"Не удалось перемотать ролик: " + avErrorText(r); return false; }
    avcodec_flush_buffers(p.codec);
    if (p.pendingPacket) { av_packet_unref(p.packet); p.pendingPacket = false; }
    p.demuxEof = false;
    p.flushSent = false;
    p.frameIndex = 0;
    return true;
}

bool MediaDecoder::rewind(std::wstring& error) { return seekTo(0.0, error); }
double MediaDecoder::duration() const { return p_->durationSec; }
double MediaDecoder::fps() const { return p_->fpsVal; }
int MediaDecoder::width() const { return p_->width; }
int MediaDecoder::height() const { return p_->height; }
bool MediaDecoder::hasOrigin() const { return p_->hasOrigin; }
int64_t MediaDecoder::originPts() const { return p_->originPts; }
const std::wstring& MediaDecoder::codecName() const { return p_->codecName; }
ID3D11Texture2D* MediaDecoder::rgbTexture() const { return p_->rgbTexture.Get(); }
ID3D11ShaderResourceView* MediaDecoder::rgbView() const { return p_->rgbView.Get(); }

// ---------------------------------------------------------------------------
// Player

Player::Player(Renderer* renderer) : renderer_(renderer) {}
Player::~Player() { stop(); }

void Player::stop() {
    decoder_.reset();
    frozenView_.Reset();
    frozenTexture_.Reset();
    currentView_ = nullptr;
    state_ = PlayerState::Stopped;
    hasPending_ = false;
    hasOrigin_ = false;
    nextRenderClock_ = 0.0;
    loopSpan_ = 0.0;
    updates_ = presents_ = 0;
    hardware_ = false;
    image_ = false;
}

void Player::setRefreshRate(double hz) {
    if (hz > 10.0 && hz < 1000.0) refreshHz_ = hz;
}

bool Player::start(const std::wstring& path, bool image, const WallpaperItem& item, double now, std::wstring& error) {
    stop();
    path_ = path;
    image_ = image;
    look_.mono = item.mono;
    look_.glyphSize = clampGlyphSize(item.glyphSize);
    look_.densityPercent = effectiveDensity(item);
    look_.fitMode = std::clamp(item.fit, 0, 3);
    fpsLimit_ = normalizeFpsLimit(item.fpsLimit);
    nextRenderClock_ = 0.0;
    speed_ = clampSpeed(item.speed);
    auto dec = std::make_unique<MediaDecoder>();
    if (!dec->open(path, image, renderer_->device(), renderer_->context(), false, 0, error)) return false;
    codecName_ = dec->codecName();
    mediaW_ = dec->width(); mediaH_ = dec->height(); mediaFps_ = dec->fps();
    if (image) {
        double pts = 0.0;
        auto n = dec->nextFrame(pts, error);
        if (n != MediaDecoder::Next::Frame) {
            if (n == MediaDecoder::Next::End) error = L"Не удалось получить изображение из файла";
            return false;
        }
        decoder_ = std::move(dec);
        currentView_ = decoder_->rgbView();
        sourceW_ = mediaW_; sourceH_ = mediaH_;
        hardware_ = false;
        if (!renderer_->renderFrame(currentView_, sourceW_, sourceH_, look_, error)) {
            decoder_.reset(); currentView_ = nullptr; return false;
        }
        state_ = PlayerState::Static;
        return true;
    }
    decoder_ = std::move(dec);
    state_ = PlayerState::Playing;
    hardware_ = true;
    anchorClock_ = now;
    anchorPosU_ = 0.0;
    loopOffset_ = 0.0;
    hasPending_ = false;
    hasOrigin_ = false;
    originPts_ = 0;
    lastFrameT_ = 0.0;
    pausedPos_ = 0.0;
    updates_ = presents_ = 0;
    frameInterval_ = mediaFps_ > 0.0 ? 1.0 / mediaFps_ : 1.0 / 30.0;
    loopSpan_ = decoder_->duration();
    if (!primeNext(error)) { decoder_.reset(); state_ = PlayerState::Stopped; return false; }
    if (decoder_->hasOrigin()) { originPts_ = decoder_->originPts(); hasOrigin_ = true; }
    loopSpan_ = std::max(decoder_->duration(), lastFrameT_ + frameInterval_);
    if (!(loopSpan_ > 0.0001) || !std::isfinite(loopSpan_)) loopSpan_ = std::max(0.001, frameInterval_);
    return true;
}

bool Player::primeNext(std::wstring& error) {
    for (int guard = 0; guard < 100000; ++guard) {
        double t = 0.0;
        auto n = decoder_->nextFrame(t, error);
        if (n == MediaDecoder::Next::Frame) {
            if (t < -0.0005) continue; // keyframe before the origin after a backward seek
            lastFrameT_ = t;
            pendingMediaU_ = loopOffset_ + t;
            if (pendingMediaU_ < anchorPosU_ - 0.0005) continue; // resumed inside a GOP: skip older frames
            hasPending_ = true;
            return true;
        }
        if (n == MediaDecoder::Next::End) {
            double span = loopSpan_ > 0.0 ? loopSpan_ : lastFrameT_ + frameInterval_;
            if (!(span > 0.0001)) { error = L"Не удалось определить длительность ролика"; return false; }
            loopSpan_ = span;
            loopOffset_ += span;
            if (!decoder_->rewind(error)) return false;
            continue;
        }
        return false;
    }
    error = L"Слишком много кадров вне диапазона воспроизведения";
    return false;
}

bool Player::tick(double now, std::wstring& error) {
    if (state_ != PlayerState::Playing) return true;
    if (!decoder_) { error = L"Декодер не запущен"; return false; }
    double lead = 0.5 / std::max(30.0, refreshHz_);
    for (int guard = 0; guard < 48; ++guard) {
        if (!hasPending_) {
            if (!primeNext(error)) return false;
        }
        double due = anchorClock_ + (pendingMediaU_ - anchorPosU_) / speed_;
        if (due <= now + lead) {
            currentView_ = decoder_->rgbView();
            sourceW_ = mediaW_; sourceH_ = mediaH_;
            hasPending_ = false;
            ++updates_;
            continue;
        }
        break;
    }
    if (!currentView_) return true;
    bool renderNow = fpsLimit_ == 0 || nextRenderClock_ <= 0.0 || now + 0.0005 >= nextRenderClock_ - 0.5 / refreshHz_;
    if (renderNow) {
        if (!renderer_->renderFrame(currentView_, sourceW_, sourceH_, look_, error)) return false;
        ++presents_;
        if (fpsLimit_ == 0) {
            nextRenderClock_ = now + 1.0 / refreshHz_;
        } else {
            double target = std::max(1.0, std::min((double)fpsLimit_, refreshHz_));
            if (nextRenderClock_ <= 0.0) nextRenderClock_ = now + 1.0 / target;
            else {
                nextRenderClock_ += 1.0 / target;
                if (nextRenderClock_ < now - 0.5 / refreshHz_) nextRenderClock_ = now + 1.0 / target;
            }
        }
    }
    return true;
}

bool Player::pause(double now) {
    if (state_ != PlayerState::Playing) return true;
    double posU = anchorPosU_ + (now - anchorClock_) * speed_;
    double span = loopSpan_ > 0.0 ? loopSpan_ : 1.0;
    pausedPos_ = std::fmod(posU, span);
    if (pausedPos_ < 0.0) pausedPos_ += span;
    if (decoder_) {
        frozenTexture_ = decoder_->rgbTexture();
        frozenView_ = decoder_->rgbView();
        currentView_ = frozenView_.Get();
        sourceW_ = mediaW_; sourceH_ = mediaH_;
    }
    decoder_.reset();
    hasPending_ = false;
    state_ = PlayerState::Paused;
    return true;
}

bool Player::resume(double now, std::wstring& error) {
    if (state_ != PlayerState::Paused) return true;
    if (image_) return true;
    auto dec = std::make_unique<MediaDecoder>();
    if (!dec->open(path_, false, renderer_->device(), renderer_->context(), hasOrigin_, originPts_, error)) return false;
    if (!dec->seekTo(pausedPos_, error)) return false;
    decoder_ = std::move(dec);
    frozenView_.Reset();
    frozenTexture_.Reset();
    currentView_ = nullptr;
    hasPending_ = false;
    loopOffset_ = 0.0;
    anchorClock_ = now;
    anchorPosU_ = pausedPos_;
    nextRenderClock_ = 0.0;
    state_ = PlayerState::Playing;
    hardware_ = true;
    codecName_ = decoder_->codecName();
    return true;
}

bool Player::redraw(std::wstring& error) {
    if (state_ == PlayerState::Stopped || !currentView_) return true;
    if (!renderer_->renderFrame(currentView_, sourceW_, sourceH_, look_, error)) return false;
    return true;
}

bool Player::updateAppearance(const WallpaperItem& item, std::wstring& error) {
    look_.mono = item.mono;
    look_.glyphSize = clampGlyphSize(item.glyphSize);
    look_.densityPercent = effectiveDensity(item);
    look_.fitMode = std::clamp(item.fit, 0, 3);
    if (state_ == PlayerState::Static || state_ == PlayerState::Paused) return redraw(error);
    if (state_ == PlayerState::Playing) nextRenderClock_ = 0.0;
    return true;
}

void Player::setFpsLimit(int limit) {
    fpsLimit_ = normalizeFpsLimit(limit);
    nextRenderClock_ = 0.0;
}

void Player::setSpeed(double speed, double now) {
    double s = clampSpeed(speed);
    if (state_ == PlayerState::Playing) {
        double posU = anchorPosU_ + (now - anchorClock_) * speed_;
        anchorPosU_ = posU;
        anchorClock_ = now;
    }
    speed_ = s;
}

double Player::position(double now) const {
    if (state_ == PlayerState::Paused) return pausedPos_;
    if (state_ != PlayerState::Playing) return 0.0;
    double posU = anchorPosU_ + (now - anchorClock_) * speed_;
    double span = loopSpan_ > 0.0 ? loopSpan_ : 1.0;
    double p = std::fmod(posU, span);
    if (p < 0.0) p += span;
    return p;
}
