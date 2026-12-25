#pragma once
#include "common.h"
#include "settings.h"
#include "renderer.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <memory>
#include <string>

class MediaDecoder {
public:
    enum class Next { Frame, End, Error };
    MediaDecoder();
    ~MediaDecoder();
    MediaDecoder(const MediaDecoder&) = delete;
    MediaDecoder& operator=(const MediaDecoder&) = delete;

    bool open(const std::wstring& path, bool imageOnly, ID3D11Device* device, ID3D11DeviceContext* context,
              bool hasKnownOrigin, int64_t knownOrigin, std::wstring& error);
    Next nextFrame(double& ptsSeconds, std::wstring& error);
    bool rewind(std::wstring& error);
    bool seekTo(double positionSeconds, std::wstring& error);

    double duration() const;
    double fps() const;
    int width() const;
    int height() const;
    bool hasOrigin() const;
    int64_t originPts() const;
    const std::wstring& codecName() const;
    ID3D11Texture2D* rgbTexture() const;
    ID3D11ShaderResourceView* rgbView() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

enum class PlayerState { Stopped, Playing, Paused, Static };

class Player {
public:
    explicit Player(Renderer* renderer);
    ~Player();

    void stop();
    bool start(const std::wstring& path, bool image, const WallpaperItem& item, double now, std::wstring& error);
    bool pause(double now);
    bool resume(double now, std::wstring& error);
    bool tick(double now, std::wstring& error);
    bool redraw(std::wstring& error);
    bool updateAppearance(const WallpaperItem& item, std::wstring& error);
    void setSpeed(double speed, double now);
    void setFpsLimit(int limit);
    void setRefreshRate(double hz);

    PlayerState state() const { return state_; }
    bool isVideo() const { return !image_ && state_ != PlayerState::Stopped; }
    bool isActive() const { return state_ != PlayerState::Stopped; }
    double position(double now) const;
    double duration() const { return loopSpan_; }
    double fps() const { return mediaFps_; }
    int mediaWidth() const { return mediaW_; }
    int mediaHeight() const { return mediaH_; }
    bool hardwareDecoded() const { return hardware_; }
    const std::wstring& codecName() const { return codecName_; }
    uint64_t updateCount() const { return updates_; }
    uint64_t presentCount() const { return presents_; }
    const Appearance& appearance() const { return look_; }

private:
    bool primeNext(std::wstring& error);

    Renderer* renderer_;
    std::unique_ptr<MediaDecoder> decoder_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> frozenTexture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> frozenView_;
    ID3D11ShaderResourceView* currentView_ = nullptr;
    int sourceW_ = 0, sourceH_ = 0;
    std::wstring path_;
    bool image_ = false;
    Appearance look_;
    PlayerState state_ = PlayerState::Stopped;
    double speed_ = 1.0;
    double refreshHz_ = 100.0;
    int fpsLimit_ = 0;
    double nextRenderClock_ = 0.0;
    double anchorClock_ = 0.0;
    double anchorPosU_ = 0.0;
    double loopOffset_ = 0.0;
    bool hasPending_ = false;
    double pendingMediaU_ = 0.0;
    bool hasOrigin_ = false;
    int64_t originPts_ = 0;
    double loopSpan_ = 0.0;
    double lastFrameT_ = 0.0;
    double frameInterval_ = 1.0 / 30.0;
    double pausedPos_ = 0.0;
    uint64_t updates_ = 0, presents_ = 0;
    bool hardware_ = false;
    int mediaW_ = 0, mediaH_ = 0;
    double mediaFps_ = 0.0;
    std::wstring codecName_;
};
