#pragma once
#include "common.h"
#include "settings.h"
#include "renderer.h"
#include <shellapi.h>
#include "media.h"
#include "desktop.h"
#include <memory>
#include <vector>
#include <string>

struct HitRegion {
    RECT rc{};
    int id = 0;
};

class App {
public:
    int run(HINSTANCE instance, bool background, bool noAutostart);
    ~App();

private:
    static constexpr int kClientW = 1180;
    static constexpr int kClientH = 780;
    enum PauseBits { ManualPause = 1, FullscreenPause = 2, DisplayPause = 4, LockPause = 8, SuspendPause = 16 };
    enum HitId {
        HitNone = 0, HitAdd, HitRemove, HitApply, HitPause, HitDetach, HitAutostart,
        HitColor, HitMono, HitFitFill, HitFitContain, HitFitStretch, HitFitCenter, HitGlyph, HitDensity, HitFps, HitSpeed, HitListItem = 100
    };
    enum TrayId {
        TrayShow = 41001, TrayPause = 41002, TrayDetach = 41003, TrayExit = 41004, TraySpeed1 = 41010, TraySpeed075 = 41011, TraySpeed05 = 41012, TraySpeed025 = 41013
    };

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool initialize(bool background, bool noAutostart);
    void cleanup();
    void createFonts();
    void destroyFonts();

    // controller
    bool ensureGraphics(std::wstring& error);
    bool ensureHost(std::wstring& error);
    bool applyIndex(int index, bool startup);
    void applySelected();
    void removeWallpaper(bool userAction);
    void removeSelected();
    void addFiles(const std::vector<std::wstring>& files);
    void relinkSelected();
    void toggleManualPause();
    void toggleAutostart();
    void onAppearanceChanged();
    void onSpeedChanged(double speed);
    void onFpsChanged(int limit);
    void setSelected(int index);
    void updateAutoReasons();
    void syncPlayback(double now);
    void handlePlayerError(const std::wstring& error);
    void doReattach();
    void updateStats(double now);
    void resetStats(double now);
    void persist();
    std::wstring thumbnailPath(const std::wstring& mediaPath) const;
    bool foregroundIsFullscreen() const;
    std::wstring statusText(bool shortText = false) const;
    COLORREF statusColor() const;
    void setNotice(const std::wstring& text, bool isError, bool persistent = false);
    void clearNotice();
    std::wstring metaLine(const WallpaperItem& item) const;

    // tray and window
    void addTrayIcon();
    void updateTrayTip();
    void showTrayMenu();
    void showMainWindow();
    void hideMainWindow();
    void handleTrayCommand(int cmd);

    // ui.cpp
    void paint(HDC dc);
    void drawUiFrame(HDC dc);
    void drawLibrary(HDC dc, const RECT& panel);
    void drawDetails(HDC dc, const RECT& panel);
    void drawPreview(HDC dc, const RECT& area, const WallpaperItem& item, const Thumbnail& thumb);
    void drawThumbnail(HDC dc, const RECT& area, const Thumbnail& thumb, bool image);
    void drawSlider(HDC dc, int id, const RECT& row, const wchar_t* label, const std::wstring& value, double t, bool enabled, const std::vector<std::wstring>* ticks = nullptr);
    void drawButton(HDC dc, const RECT& rc, int id, const std::wstring& text, int style, bool enabled);
    void addHit(const RECT& rc, int id);
    int hitTest(int x, int y) const;
    void onMouseDown(int x, int y);
    void onMouseMove(int x, int y);
    void onMouseUp(int x, int y);
    void onMouseWheel(int delta);
    void onMouseLeave();
    void updateSliderFromX(int id, int x);
    void activateHit(int id);
    int S(int v) const { return (int)std::lround(v * dpiScale_); }
    RECT SR(int l, int t, int r, int b) const { return RECT{ S(l), S(t), S(r), S(b) }; }

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HICON iconLarge_ = nullptr;
    HICON iconSmall_ = nullptr;
    HICON trayIcon_ = nullptr;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    HPOWERNOTIFY powerNotify_ = nullptr;
    UINT taskbarMessage_ = 0;

    std::wstring exePath_;
    std::wstring dataDir_;
    std::wstring cacheDir_;
    std::wstring iniPath_;
    bool testMode_ = false;
    bool exiting_ = false;
    bool windowVisible_ = false;
    bool closeHintShown_ = false;
    bool backgroundLaunch_ = false;

    AppState state_;
    std::vector<Thumbnail> thumbs_;
    std::vector<bool> missing_;

    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<Player> player_;
    WallpaperHost host_;

    int pauseReasons_ = 0;
    bool displayOn_ = true;
    bool locked_ = false;
    bool suspended_ = false;
    bool reattachPending_ = false;
    bool displayChangePending_ = false;
    bool taskbarRecreated_ = false;
    bool inSizeMove_ = false;
    uint64_t modalTicks_ = 0;
    double nextAutoCheck_ = 0.0;
    double nextReattachTime_ = 0.0;

    std::wstring notice_;
    bool noticeIsError_ = false;
    double noticeUntil_ = 0.0;

    // metrics
    double measuredUpdates_ = 0.0;
    double workingSetMb_ = 0.0;
    double cpuPercent_ = 0.0;
    uint64_t lastUpdateCount_ = 0;
    double lastStatsClock_ = 0.0;
    double nextStatsTime_ = 0.0;
    uint64_t lastCpuKernel_ = 0, lastCpuUser_ = 0;
    uint64_t dbgLoops_ = 0, dbgMsgs_ = 0, dbgPaints_ = 0, dbgTicks_ = 0;

    // ui
    double dpiScale_ = 1.0;
    HFONT fontTitle_ = nullptr;
    HFONT fontHeading_ = nullptr;
    HFONT fontCard_ = nullptr;
    HFONT fontBody_ = nullptr;
    HFONT fontSmall_ = nullptr;
    HFONT fontTiny_ = nullptr;
    HFONT fontButton_ = nullptr;
    HFONT fontLogo_ = nullptr;
    HFONT fontPreview_ = nullptr;
    int previewFontSize_ = 0;
    std::vector<HitRegion> hits_;
    int hoverId_ = HitNone;
    int pressedId_ = HitNone;
    int dragId_ = HitNone;
    bool trackingMouse_ = false;
    int scrollOffset_ = 0;
    int maxScroll_ = 0;
    RECT listViewport_{};
    RECT glyphTrack_{}, densityTrack_{}, speedTrack_{}, fpsTrack_{};
    bool autostartHover_ = false;
    int displayHz_ = 100;
};
