#pragma once
#include <windows.h>
#include <string>

class WallpaperHost {
public:
    WallpaperHost() = default;
    ~WallpaperHost() { detach(false); }

    bool attach(int x, int y, int width, int height, std::wstring& error);
    void detach(bool restore);
    bool valid() const;
    HWND hwnd() const { return hwnd_; }
    bool raisedLayout() const { return raised_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    static bool registerClass();
    static HWND findWorker(HWND progman, bool raised);
    void keepOrder();
    void repaintDesktop();

    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;
    HWND worker_ = nullptr;
    HWND belowIcons_ = nullptr;
    bool raised_ = false;
    bool layered_ = false;
    bool originalSaved_ = false;
    std::wstring originalWallpaper_;
    int width_ = 0, height_ = 0;
};
