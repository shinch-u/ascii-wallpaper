#include "common.h"
#include <shobjidl.h>
#include <wrl/client.h>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <algorithm>
#include <cwctype>

using Microsoft::WRL::ComPtr;

std::wstring utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string wideToUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr);
    return r;
}

std::wstring trim(std::wstring s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::wstring lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

std::wstring fileNameOf(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? path : path.substr(p + 1);
}

std::wstring fileExtension(const std::wstring& path) {
    std::wstring name = lower(fileNameOf(path));
    size_t p = name.rfind(L'.');
    return p == std::wstring::npos ? L"" : name.substr(p + 1);
}

std::wstring formatTime(double seconds) {
    if (!(seconds > 0) || !std::isfinite(seconds)) return L"";
    int t = (int)std::floor(seconds + 0.5);
    int h = t / 3600, m = (t % 3600) / 60, s = t % 60;
    if (h > 0) return format(L"%d:%02d:%02d", h, m, s);
    return format(L"%d:%02d", m, s);
}

double nowSeconds() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)freq.QuadPart;
}

std::wstring format(const wchar_t* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    va_list ap2; va_copy(ap2, ap);
    int n = _vscwprintf(fmt, ap);
    va_end(ap);
    if (n <= 0) { va_end(ap2); return {}; }
    std::wstring s((size_t)n, L'\0');
    _vsnwprintf_s(s.data(), s.size() + 1, _TRUNCATE, fmt, ap2);
    va_end(ap2);
    return s;
}

std::wstring hresultText(HRESULT hr) {
    wchar_t* buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, (DWORD)hr, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&buf, 0, nullptr);
    std::wstring r = n && buf ? trim(std::wstring(buf, n)) : format(L"0x%08X", (unsigned)hr);
    if (buf) LocalFree(buf);
    return r;
}

std::wstring lastErrorText(DWORD code) {
    if (!code) code = GetLastError();
    wchar_t* buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&buf, 0, nullptr);
    std::wstring r = n && buf ? trim(std::wstring(buf, n)) : format(L"код %lu", code);
    if (buf) LocalFree(buf);
    return r;
}

bool fileExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool directoryExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool ensureDirectory(const std::wstring& path) {
    if (path.empty() || directoryExists(path)) return true;
    size_t p = path.find_last_of(L"\\/");
    if (p != std::wstring::npos && p > 0) {
        std::wstring parent = path.substr(0, p);
        if (!parent.empty() && parent.back() != L':') ensureDirectory(parent);
    }
    return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

std::wstring executablePath() {
    std::wstring buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    buf.resize(n);
    return buf;
}

std::wstring appDataRoot() {
    wchar_t buf[32768];
    DWORD n = GetEnvironmentVariableW(L"ASCIIWALLPAPER_DATA", buf, 32768);
    if (n > 0 && n < 32768) return std::wstring(buf, n);
    wchar_t* p = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&p, &len, L"APPDATA") == 0 && p) {
        std::wstring r = std::wstring(p) + L"\\AsciiWallpaper";
        free(p);
        return r;
    }
    return L".\\data";
}

void logLine(const std::wstring& text) {
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);
    std::wstring dir = appDataRoot();
    ensureDirectory(dir);
    std::ofstream f(dir + L"\\app.log", std::ios::app | std::ios::binary);
    if (!f) return;
    std::string line = "[" + std::to_string((long long)(nowSeconds() * 1000.0)) + "] " + wideToUtf8(text) + "\r\n";
    f.write(line.data(), (std::streamsize)line.size());
}

std::vector<std::wstring> pickMediaFiles(HWND owner, bool single) {
    std::vector<std::wstring> out;
    ComPtr<IFileOpenDialog> dlg;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg));
    if (FAILED(hr)) return out;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST;
    if (!single) opts |= FOS_ALLOWMULTISELECT;
    dlg->SetOptions(opts);
    dlg->SetTitle(single ? L"Укажите файл заново" : L"Добавить видео или фото");
    COMDLG_FILTERSPEC filters[] = {
        { L"Видео и изображения", L"*.mp4;*.mov;*.mkv;*.webm;*.m4v;*.avi;*.jpg;*.jpeg;*.png;*.webp;*.bmp;*.gif;*.tif;*.tiff;*.avif" },
        { L"Видео", L"*.mp4;*.mov;*.mkv;*.webm;*.m4v;*.avi" },
        { L"Изображения", L"*.jpg;*.jpeg;*.png;*.webp;*.bmp;*.gif;*.tif;*.tiff;*.avif" },
        { L"Все файлы", L"*.*" }
    };
    dlg->SetFileTypes(ARRAYSIZE(filters), filters);
    if (FAILED(dlg->Show(owner))) return out;
    ComPtr<IShellItemArray> items;
    if (FAILED(dlg->GetResults(&items))) return out;
    DWORD count = 0; items->GetCount(&count);
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        if (FAILED(items->GetItemAt(i, &item))) continue;
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
            out.emplace_back(path);
            CoTaskMemFree(path);
        }
    }
    return out;
}

uint64_t fnv1a(const std::wstring& s) {
    uint64_t h = 1469598103934665603ull;
    for (wchar_t c : lower(s)) { h ^= (uint16_t)c; h *= 1099511628211ull; }
    return h;
}

bool saveThumbnail(const std::wstring& path, const Thumbnail& in) {
    if (!in.valid()) return false;
    ensureDirectory(path.substr(0, path.find_last_of(L"\\/")));
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih);
    ih.biWidth = in.width;
    ih.biHeight = in.height; // bottom-up BMP
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage = (DWORD)in.bgra.size();
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + ih.biSizeImage;
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write((const char*)&fh, sizeof(fh));
    f.write((const char*)&ih, sizeof(ih));
    size_t row = (size_t)in.width * 4;
    for (int y = in.height - 1; y >= 0; --y) f.write((const char*)in.bgra.data() + (size_t)y * row, row);
    return (bool)f;
}

bool loadThumbnail(const std::wstring& path, Thumbnail& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
    f.read((char*)&fh, sizeof(fh));
    f.read((char*)&ih, sizeof(ih));
    if (fh.bfType != 0x4D42 || ih.biWidth <= 0 || ih.biWidth > 2048 || std::abs(ih.biHeight) <= 0 || std::abs(ih.biHeight) > 2048 ||
        ih.biPlanes != 1 || ih.biBitCount != 32 || ih.biCompression != BI_RGB) return false;
    int w = ih.biWidth, h = std::abs(ih.biHeight);
    out.width = w; out.height = h;
    out.bgra.assign((size_t)w * h * 4, 0);
    size_t row = (size_t)w * 4;
    for (int i = 0; i < h; ++i) {
        int y = ih.biHeight > 0 ? h - 1 - i : i;
        f.read((char*)out.bgra.data() + (size_t)y * row, row);
        if (!f) return false;
    }
    return true;
}
