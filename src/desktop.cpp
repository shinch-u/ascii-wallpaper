#include "desktop.h"
#include "common.h"

static const wchar_t* kHostClass = L"AsciiWallpaperHostClass";

static LRESULT CALLBACK hostProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: ValidateRect(hwnd, nullptr); return 0;
    default: return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

bool WallpaperHost::registerClass() {
    static bool done = false;
    if (done) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = hostProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kHostClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    done = true;
    return true;
}

struct FindWorkerCtx { HWND worker = nullptr; };
static BOOL CALLBACK findWorkerTopLevel(HWND top, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindWorkerCtx*>(lp);
    if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
        ctx->worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
        return FALSE;
    }
    return TRUE;
}

HWND WallpaperHost::findWorker(HWND progman, bool raised) {
    if (raised) return FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
    FindWorkerCtx ctx;
    EnumWindows(findWorkerTopLevel, (LPARAM)&ctx);
    return ctx.worker;
}

bool WallpaperHost::attach(int x, int y, int width, int height, std::wstring& error) {
    if (hwnd_ && IsWindow(hwnd_)) return true;
    hwnd_ = nullptr; parent_ = nullptr; worker_ = nullptr; belowIcons_ = nullptr;
    if (!registerClass()) { error = L"Не удалось зарегистрировать окно обоев"; return false; }
    if (!originalSaved_) {
        std::wstring buf(32768, L'\0');
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, (UINT)buf.size(), buf.data(), 0)) {
            buf.resize(wcslen(buf.c_str()));
            originalWallpaper_ = buf;
        }
        originalSaved_ = true;
    }
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) { error = L"Проводник Windows не найден. Войдите в рабочий стол и повторите."; return false; }
    raised_ = (GetWindowLongPtrW(progman, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0;
    HWND worker = findWorker(progman, raised_);
    if (!worker) {
        DWORD_PTR result = 0;
        for (int i = 0; i < 20 && !worker; ++i) {
            if (i == 0) SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &result);
            if (i == 10) SendMessageTimeoutW(progman, 0x052C, 0x0, 0x0, SMTO_NORMAL, 1000, &result);
            Sleep(80);
            worker = findWorker(progman, raised_);
        }
    }
    if (!worker) {
        error = L"Windows не создал слой обоев за значками. Приложение не будет перекрывать значки.";
        return false;
    }
    worker_ = worker;
    belowIcons_ = raised_ ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;
    parent_ = raised_ ? progman : worker;
    layered_ = raised_;
    DWORD exStyle = layered_ ? WS_EX_LAYERED : 0;
    hwnd_ = CreateWindowExW(exStyle, kHostClass, L"ASCII Wallpaper", WS_POPUP, x, y, width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_) { error = L"Не удалось создать окно обоев: " + lastErrorText(); return false; }
    if (layered_) SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
    SetWindowLongPtrW(hwnd_, GWL_STYLE, WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
    if (!SetParent(hwnd_, parent_)) {
        error = L"Не удалось встроить обои в рабочий стол: " + lastErrorText();
        DestroyWindow(hwnd_); hwnd_ = nullptr; return false;
    }
    POINT p{ x, y };
    ScreenToClient(parent_, &p);
    SetWindowPos(hwnd_, nullptr, p.x, p.y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    keepOrder();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    width_ = width; height_ = height;
    logLine(format(L"host attached: layout=%s parent=%p worker=%p view=%p size=%dx%d", raised_ ? L"raised-24H2" : L"legacy-worker", parent_, worker_, hwnd_, width, height));
    return true;
}

void WallpaperHost::keepOrder() {
    if (!hwnd_ || !parent_ || !IsWindow(parent_)) return;
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (raised_ && parent_ == progman) {
        SetWindowPos(hwnd_, belowIcons_ ? belowIcons_ : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (worker_ && GetWindow(worker_, GW_HWNDNEXT))
            SetWindowPos(worker_, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

bool WallpaperHost::valid() const {
    if (!hwnd_ || !IsWindow(hwnd_) || !parent_ || !IsWindow(parent_)) return false;
    if (GetParent(hwnd_) != parent_) return false;
    if (worker_ && !IsWindow(worker_)) return false;
    return true;
}

void WallpaperHost::repaintDesktop() {
    if (raised_ || parent_ == nullptr || originalWallpaper_.empty()) return;
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, originalWallpaper_.data(), SPIF_SENDCHANGE);
}

void WallpaperHost::detach(bool restore) {
    HWND oldParent = parent_;
    HWND oldHwnd = hwnd_;
    hwnd_ = nullptr;
    if (oldHwnd && IsWindow(oldHwnd)) DestroyWindow(oldHwnd);
    if (restore) {
        if (raised_) {
            if (oldParent && IsWindow(oldParent))
                RedrawWindow(oldParent, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        } else {
            repaintDesktop();
        }
        logLine(L"host detached, desktop restored");
    }
    parent_ = worker_ = belowIcons_ = nullptr;
    width_ = height_ = 0;
}
