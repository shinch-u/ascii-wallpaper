#include "settings.h"
#include "common.h"
#include <algorithm>
#include <cmath>

bool isImagePath(const std::wstring& path) {
    static const wchar_t* exts[] = { L"jpg", L"jpeg", L"png", L"webp", L"bmp", L"gif", L"tif", L"tiff", L"avif" };
    std::wstring e = fileExtension(path);
    for (auto x : exts) if (e == x) return true;
    return false;
}

bool isVideoPath(const std::wstring& path) {
    static const wchar_t* exts[] = { L"mp4", L"mov", L"mkv", L"webm", L"m4v", L"avi" };
    std::wstring e = fileExtension(path);
    for (auto x : exts) if (e == x) return true;
    return false;
}

int clampGlyphSize(int value) {
    int best = kGlyphSizes[0];
    for (int a : kGlyphSizes) if (std::abs(a - value) < std::abs(best - value)) best = a;
    return best;
}

int normalizeDensity(int value) {
    int best = kDensityValues[0];
    for (int a : kDensityValues) if (std::abs(a - value) < std::abs(best - value)) best = a;
    return best;
}

double clampSpeed(double value) {
    if (!std::isfinite(value)) return 1.0;
    double v = std::round(value * 20.0) / 20.0;
    return std::clamp(v, 0.25, 1.0);
}

int normalizeFpsLimit(int value) {
    static const int allowed[] = { 0, 15, 24, 30, 60 };
    int best = allowed[0];
    for (int a : allowed) if (std::abs(a - value) < std::abs(best - value)) best = a;
    return best;
}

int effectiveDensity(const WallpaperItem& item) {
    return item.density == 0 ? 100 : normalizeDensity(item.density);
}

std::wstring densityLabel(int density) {
    if (density == 0) return L"Авто";
    return format(L"%d%%", density);
}

static std::wstring getStr(const std::wstring& file, const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") {
    wchar_t buf[32768];
    GetPrivateProfileStringW(sec, key, def, buf, 32768, file.c_str());
    return buf;
}
static int getInt(const std::wstring& file, const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, file.c_str());
}
static double getDouble(const std::wstring& file, const wchar_t* sec, const wchar_t* key, double def) {
    std::wstring s = getStr(file, sec, key, L"");
    if (s.empty()) return def;
    wchar_t* end = nullptr;
    double v = wcstod(s.c_str(), &end);
    return end != s.c_str() && std::isfinite(v) ? v : def;
}
static void putStr(const std::wstring& file, const wchar_t* sec, const wchar_t* key, const std::wstring& value) {
    WritePrivateProfileStringW(sec, key, value.c_str(), file.c_str());
}
static void putInt(const std::wstring& file, const wchar_t* sec, const wchar_t* key, int value) {
    putStr(file, sec, key, std::to_wstring(value));
}

bool loadState(const std::wstring& path, AppState& state) {
    state = AppState{};
    if (!fileExists(path)) return false;
    state.autostart = getInt(path, L"app", L"autostart", 1) != 0;
    int count = std::clamp(getInt(path, L"app", L"count", 0), 0, 1000);
    for (int i = 0; i < count; ++i) {
        std::wstring sec = L"item" + std::to_wstring(i);
        WallpaperItem it;
        it.path = getStr(path, sec.c_str(), L"path");
        if (it.path.empty()) continue;
        it.title = getStr(path, sec.c_str(), L"title", fileNameOf(it.path).c_str());
        it.isImage = getInt(path, sec.c_str(), L"image", 0) != 0;
        it.mono = getInt(path, sec.c_str(), L"mono", 0) != 0;
        it.glyphSize = clampGlyphSize(getInt(path, sec.c_str(), L"glyph", 16));
        it.density = normalizeDensity(getInt(path, sec.c_str(), L"density", 0));
        it.speed = clampSpeed(getDouble(path, sec.c_str(), L"speed", 1.0));
        it.fit = std::clamp(getInt(path, sec.c_str(), L"fit", 0), 0, 3);
        it.fpsLimit = normalizeFpsLimit(getInt(path, sec.c_str(), L"fpslimit", 0));
        it.width = std::max(0, getInt(path, sec.c_str(), L"width", 0));
        it.height = std::max(0, getInt(path, sec.c_str(), L"height", 0));
        it.duration = std::max(0.0, getDouble(path, sec.c_str(), L"duration", 0.0));
        it.fps = std::max(0.0, getDouble(path, sec.c_str(), L"fps", 0.0));
        it.codec = getStr(path, sec.c_str(), L"codec");
        state.items.push_back(std::move(it));
    }
    state.selected = getInt(path, L"app", L"selected", state.items.empty() ? -1 : 0);
    state.active = getInt(path, L"app", L"active", -1);
    state.applied = getInt(path, L"app", L"applied", 0) != 0;
    if (state.items.empty()) { state.selected = state.active = -1; state.applied = false; }
    if (state.selected < -1 || state.selected >= (int)state.items.size()) state.selected = state.items.empty() ? -1 : 0;
    if (state.active < -1 || state.active >= (int)state.items.size()) { state.active = -1; state.applied = false; }
    if (state.active < 0) state.applied = false;
    return true;
}

bool saveState(const std::wstring& path, const AppState& state) {
    ensureDirectory(path.substr(0, path.find_last_of(L"\\/")));
    DeleteFileW(path.c_str());
    putInt(path, L"app", L"version", 1);
    putInt(path, L"app", L"autostart", state.autostart ? 1 : 0);
    putInt(path, L"app", L"selected", state.selected);
    putInt(path, L"app", L"active", state.active);
    putInt(path, L"app", L"applied", state.applied ? 1 : 0);
    putInt(path, L"app", L"count", (int)state.items.size());
    for (size_t i = 0; i < state.items.size(); ++i) {
        const auto& it = state.items[i];
        std::wstring sec = L"item" + std::to_wstring(i);
        putStr(path, sec.c_str(), L"path", it.path);
        putStr(path, sec.c_str(), L"title", it.title);
        putInt(path, sec.c_str(), L"image", it.isImage ? 1 : 0);
        putInt(path, sec.c_str(), L"mono", it.mono ? 1 : 0);
        putInt(path, sec.c_str(), L"glyph", it.glyphSize);
        putInt(path, sec.c_str(), L"density", it.density);
        putInt(path, sec.c_str(), L"fit", std::clamp(it.fit, 0, 3));
        putInt(path, sec.c_str(), L"fpslimit", normalizeFpsLimit(it.fpsLimit));
        putStr(path, sec.c_str(), L"speed", format(L"%.2f", it.speed));
        putInt(path, sec.c_str(), L"width", it.width);
        putInt(path, sec.c_str(), L"height", it.height);
        putStr(path, sec.c_str(), L"duration", format(L"%.3f", it.duration));
        putStr(path, sec.c_str(), L"fps", format(L"%.3f", it.fps));
        putStr(path, sec.c_str(), L"codec", it.codec);
    }
    return true;
}

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunValue = L"AsciiWallpaper";

bool getAutostart(const std::wstring& exePath) {
    wchar_t buf[32768]; DWORD bytes = sizeof(buf);
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;
    LONG r = RegQueryValueExW(key, kRunValue, nullptr, nullptr, (LPBYTE)buf, &bytes);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS) return false;
    std::wstring expected = L"\"" + exePath + L"\" --background";
    std::wstring got(buf, bytes / sizeof(wchar_t));
    while (!got.empty() && got.back() == L'\0') got.pop_back();
    return lower(got) == lower(expected);
}

bool setAutostart(const std::wstring& exePath, bool enabled) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    LONG r;
    if (enabled) {
        std::wstring value = L"\"" + exePath + L"\" --background";
        r = RegSetValueExW(key, kRunValue, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(key, kRunValue);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}
