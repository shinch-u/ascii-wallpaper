#pragma once
#include <windows.h>
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>
#include <cmath>

std::wstring utf8ToWide(std::string_view s);
std::string wideToUtf8(std::wstring_view s);
std::wstring trim(std::wstring s);
std::wstring lower(std::wstring s);
std::wstring fileNameOf(const std::wstring& path);
std::wstring fileExtension(const std::wstring& path);
std::wstring formatTime(double seconds);
double nowSeconds();
std::wstring format(const wchar_t* fmt, ...);
std::wstring hresultText(HRESULT hr);
std::wstring lastErrorText(DWORD code = 0);
bool fileExists(const std::wstring& path);
bool directoryExists(const std::wstring& path);
bool ensureDirectory(const std::wstring& path);
std::wstring executablePath();
std::wstring appDataRoot();
void logLine(const std::wstring& text);
std::vector<std::wstring> pickMediaFiles(HWND owner, bool single = false);

struct Thumbnail {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bgra; // top-down BGRA, width * height * 4
    bool valid() const { return width > 0 && height > 0 && bgra.size() == (size_t)width * height * 4; }
};

bool loadThumbnail(const std::wstring& path, Thumbnail& out);
bool saveThumbnail(const std::wstring& path, const Thumbnail& in);
uint64_t fnv1a(const std::wstring& s);
