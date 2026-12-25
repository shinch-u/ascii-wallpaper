#pragma once
#include <string>
#include <vector>

struct WallpaperItem {
    std::wstring path;
    std::wstring title;
    bool isImage = false;
    bool mono = false;
    int glyphSize = 16;
    int density = 0;      // 0 = auto, otherwise percent of full grid (55..100)
    double speed = 1.0;   // 0.25 .. 1.0, videos only
    int fit = 0;          // 0 fill/crop, 1 contain, 2 stretch, 3 center at original pixels
    int fpsLimit = 0;     // 0 = display refresh, otherwise 15/24/30/60
    int width = 0;
    int height = 0;
    double duration = 0.0;
    double fps = 0.0;
    std::wstring codec;
};

struct AppState {
    std::vector<WallpaperItem> items;
    int selected = -1;
    int active = -1;
    bool applied = false;
    bool autostart = true;
};

inline constexpr int kGlyphSizes[] = { 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 24, 28, 32 };
inline constexpr int kGlyphSizeCount = (int)(sizeof(kGlyphSizes) / sizeof(kGlyphSizes[0]));
inline constexpr int kDensityValues[] = { 0, 55, 70, 85, 100, 115, 130, 150, 175, 200 };
inline constexpr int kDensityCount = (int)(sizeof(kDensityValues) / sizeof(kDensityValues[0]));

bool isImagePath(const std::wstring& path);
bool isVideoPath(const std::wstring& path);
int clampGlyphSize(int value);
int normalizeDensity(int value);
double clampSpeed(double value);
int normalizeFpsLimit(int value);
int effectiveDensity(const WallpaperItem& item);
std::wstring densityLabel(int density);
bool loadState(const std::wstring& path, AppState& state);
bool saveState(const std::wstring& path, const AppState& state);
bool getAutostart(const std::wstring& exePath);
bool setAutostart(const std::wstring& exePath, bool enabled);
