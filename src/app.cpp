#include "app.h"
#include "thumbnail.h"
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <psapi.h>
#include <powrprof.h>
#include <wtsapi32.h>
#include <timeapi.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

static constexpr UINT WM_TRAY_CALLBACK = WM_APP + 1;
static const wchar_t* kMainClass = L"AsciiWallpaperMainClass";

static void getProcessCpuTime(uint64_t& kernel, uint64_t& user) {
    FILETIME c, e, k, u;
    if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) {
        kernel = ((uint64_t)k.dwHighDateTime << 32) | k.dwLowDateTime;
        user = ((uint64_t)u.dwHighDateTime << 32) | u.dwLowDateTime;
    } else {
        kernel = user = 0;
    }
}

App::~App() = default;

bool App::initialize(bool background, bool noAutostart) {
    backgroundLaunch_ = background;
    exePath_ = executablePath();
    dataDir_ = appDataRoot();
    cacheDir_ = dataDir_ + L"\\cache";
    iniPath_ = dataDir_ + L"\\settings.ini";
    wchar_t envBuf[8]{};
    testMode_ = GetEnvironmentVariableW(L"ASCIIWALLPAPER_DATA", envBuf, 8) > 0;
    ensureDirectory(dataDir_);
    ensureDirectory(cacheDir_);
    logLine(L"=== AsciiWallpaper start === " + exePath_);

    bool hadIni = fileExists(iniPath_);
    bool loaded = loadState(iniPath_, state_);
    if (!testMode_ && !noAutostart) {
        bool desired = loaded ? state_.autostart : true;
        if (!setAutostart(exePath_, desired)) logLine(L"autostart: registry write failed");
        state_.autostart = desired;
    }

    thumbs_.resize(state_.items.size());
    missing_.assign(state_.items.size(), false);
    for (size_t i = 0; i < state_.items.size(); ++i) {
        auto& it = state_.items[i];
        if (!fileExists(it.path)) { missing_[i] = true; continue; }
        std::wstring cache = thumbnailPath(it.path);
        bool cached = loadThumbnail(cache, thumbs_[i]);
        bool needMeta = it.width <= 0 || it.height <= 0 || it.codec.empty();
        if (!cached || needMeta) {
            MediaInfo mi; std::wstring err;
            if (makeThumbnail(it.path, thumbs_[i], &mi, &err)) {
                if (!cached) saveThumbnail(cache, thumbs_[i]);
                if (it.width <= 0 || it.height <= 0) { it.width = mi.width; it.height = mi.height; }
                if (it.codec.empty()) it.codec = mi.codec;
                if (!it.isImage && it.duration <= 0.0) it.duration = mi.duration;
                if (!it.isImage && it.fps <= 0.0) it.fps = mi.fps;
            } else if (!cached) {
                missing_[i] = true;
                logLine(L"thumbnail failed: " + it.path + L": " + err);
            }
        }
    }
    if (!state_.items.empty()) persist();

    dpiScale_ = std::max(1.0, GetDpiForSystem() / 96.0);
    {
        DEVMODEW dm{}; dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) displayHz_ = (int)dm.dmDisplayFrequency;
    }
    createFonts();
    instance_ = GetModuleHandleW(nullptr);
    taskbarMessage_ = RegisterWindowMessageW(L"TaskbarCreated");
    HICON brandLarge = (HICON)LoadImageW(instance_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    HICON brandSmall = (HICON)LoadImageW(instance_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    iconLarge_ = brandLarge ? brandLarge : LoadIconW(nullptr, IDI_APPLICATION);
    iconSmall_ = brandSmall ? brandSmall : iconLarge_;
    trayIcon_ = iconSmall_;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance_;
    wc.hIcon = iconLarge_;
    wc.hIconSm = iconSmall_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMainClass;
    if (!RegisterClassExW(&wc)) { logLine(L"RegisterClass failed"); return false; }
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{ 0, 0, S(kClientW), S(kClientH) };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;
    if (sx < 0) sx = 0; if (sy < 0) sy = 0;
    hwnd_ = CreateWindowExW(0, kMainClass, L"ASCII Обои", style, sx, sy, ww, wh, nullptr, nullptr, instance_, this);
    if (!hwnd_) { logLine(L"CreateWindow failed: " + lastErrorText()); return false; }
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, (LPARAM)iconLarge_);
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, (LPARAM)iconSmall_);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark));
    DragAcceptFiles(hwnd_, TRUE);
    SetTimer(hwnd_, 1, 100, nullptr);
    WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION);
    powerNotify_ = RegisterPowerSettingNotification(hwnd_, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);

    renderer_ = std::make_unique<Renderer>();
    player_ = std::make_unique<Player>(renderer_.get());
    addTrayIcon();
    resetStats(nowSeconds());

    if (state_.applied && state_.active >= 0 && state_.active < (int)state_.items.size()) {
        if (missing_[state_.active]) {
            state_.applied = false;
            setNotice(L"Файл прошлых обоев не найден. Выберите его в библиотеке и укажите заново.", true, true);
            persist();
        } else {
            applyIndex(state_.active, true);
        }
    }
    updateTrayTip();
    if (backgroundLaunch_) {
        windowVisible_ = false;
        ShowWindow(hwnd_, SW_HIDE);
    } else {
        showMainWindow();
    }
    return true;
}

void App::cleanup() {
    if (trayAdded_) { Shell_NotifyIconW(NIM_DELETE, &nid_); trayAdded_ = false; }
    if (powerNotify_) { UnregisterPowerSettingNotification(powerNotify_); powerNotify_ = nullptr; }
    if (hwnd_) WTSUnRegisterSessionNotification(hwnd_);
    if (player_) player_->stop();
    if (renderer_) renderer_->releaseSwapchain();
    host_.detach(true);
    destroyFonts();
    if (hwnd_ && IsWindow(hwnd_)) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
    player_.reset();
    renderer_.reset();
    logLine(L"=== AsciiWallpaper stopped ===");
}

int App::run(HINSTANCE instance, bool background, bool noAutostart) {
    if (!initialize(background, noAutostart)) { cleanup(); return 1; }
    MSG msg{};
    while (!exiting_) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { exiting_ = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (exiting_) break;
        ++dbgLoops_;
        double now = nowSeconds();
        if (taskbarRecreated_) {
            taskbarRecreated_ = false;
            trayAdded_ = false;
            addTrayIcon();
            reattachPending_ = true;
            nextReattachTime_ = now + 0.5;
        }
        if (displayChangePending_) {
            displayChangePending_ = false;
            reattachPending_ = state_.applied;
            nextReattachTime_ = now + 0.3;
        }
        if (state_.applied && (!host_.valid() || reattachPending_) && now >= nextReattachTime_) {
            reattachPending_ = false;
            nextReattachTime_ = now + 1.0;
            doReattach();
        }
        if (now >= nextAutoCheck_) {
            nextAutoCheck_ = now + 0.15;
            updateAutoReasons();
        }
        syncPlayback(now);
        bool playing = state_.applied && host_.valid() && player_ && player_->isVideo() &&
                       player_->state() == PlayerState::Playing && pauseReasons_ == 0;
        if (playing) {
            ++dbgTicks_;
            std::wstring err;
            if (!player_->tick(now, err)) handlePlayerError(err);
            else if (renderer_) renderer_->waitForNextFrame();
        } else {
            WaitMessage();
        }
        double t = nowSeconds();
        if (t >= nextStatsTime_) {
            updateStats(t);
            nextStatsTime_ = t + 0.5;
            if (windowVisible_ && hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
    cleanup();
    return 0;
}

LRESULT CALLBACK App::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    App* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        app = reinterpret_cast<App*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)app);
        app->hwnd_ = hwnd;
    } else {
        app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!app) return DefWindowProcW(hwnd, msg, wParam, lParam);
    return app->handleMessage(msg, wParam, lParam);
}

LRESULT App::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    ++dbgMsgs_;
    if (taskbarMessage_ && msg == taskbarMessage_) { taskbarRecreated_ = true; return 0; }
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        ++dbgPaints_;
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        paint(dc);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wParam == 2 && inSizeMove_) {
            ++modalTicks_;
            double now = nowSeconds();
            updateAutoReasons();
            syncPlayback(now);
            if (state_.applied && host_.valid() && player_ && player_->isVideo() &&
                player_->state() == PlayerState::Playing && pauseReasons_ == 0) {
                std::wstring err;
                if (!player_->tick(now, err)) handlePlayerError(err);
                else if (renderer_) renderer_->waitForNextFrame();
            }
        }
        return 0;
    case WM_ENTERSIZEMOVE:
        if (!inSizeMove_) {
            inSizeMove_ = true;
            modalTicks_ = 0;
            timeBeginPeriod(1);
            SetTimer(hwnd_, 2, 4, nullptr);
            logLine(L"window drag started: modal playback timer enabled");
        }
        return 0;
    case WM_EXITSIZEMOVE:
        if (inSizeMove_) {
            inSizeMove_ = false;
            KillTimer(hwnd_, 2);
            timeEndPeriod(1);
            logLine(format(L"window drag finished: modal ticks=%llu", modalTicks_));
            resetStats(nowSeconds());
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE: onMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)); return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);
        onMouseDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        return 0;
    case WM_LBUTTONUP: onMouseUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)); return 0;
    case WM_MOUSELEAVE: onMouseLeave(); return 0;
    case WM_MOUSEWHEEL: onMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam)); return 0;
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wParam;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> files;
        for (UINT i = 0; i < count; ++i) {
            UINT len = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(len, L'\0');
            DragQueryFileW(drop, i, path.data(), len + 1);
            files.push_back(std::move(path));
        }
        DragFinish(drop);
        addFiles(files);
        return 0;
    }
    case WM_CLOSE:
        if (exiting_) DestroyWindow(hwnd_); else hideMainWindow();
        return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wParam) { exiting_ = true; PostQuitMessage(0); }
        return 0;
    case WM_DESTROY:
        exiting_ = true;
        PostQuitMessage(0);
        return 0;
    case WM_DISPLAYCHANGE:
        displayChangePending_ = true;
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMSUSPEND) suspended_ = true;
        else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND || wParam == PBT_APMRESUMECRITICAL) suspended_ = false;
        else if (wParam == PBT_POWERSETTINGCHANGE && lParam) {
            auto* setting = reinterpret_cast<POWERBROADCAST_SETTING*>(lParam);
            if (IsEqualGUID(setting->PowerSetting, GUID_CONSOLE_DISPLAY_STATE) && setting->DataLength >= sizeof(DWORD)) {
                DWORD value = 0; memcpy(&value, setting->Data, sizeof(value));
                displayOn_ = value != 0;
            }
        }
        updateAutoReasons();
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_LOCK) locked_ = true;
        else if (wParam == WTS_SESSION_UNLOCK) locked_ = false;
        updateAutoReasons();
        return 0;
    default:
        if (msg == WM_TRAY_CALLBACK) {
            UINT ev = (UINT)lParam;
            if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) showMainWindow();
            else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) showTrayMenu();
            return 0;
        }
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool App::ensureGraphics(std::wstring& error) {
    if (!renderer_) renderer_ = std::make_unique<Renderer>();
    if (!player_) player_ = std::make_unique<Player>(renderer_.get());
    return renderer_->createDevice(error);
}

bool App::ensureHost(std::wstring& error) {
    if (host_.valid() && renderer_ && renderer_->width() > 0) return true;
    if (!ensureGraphics(error)) return false;
    if (renderer_->width() > 0) renderer_->releaseSwapchain();
    MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi);
    HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(mon, (MONITORINFO*)&mi)) { error = L"Не удалось определить параметры основного экрана"; return false; }
    int w = mi.rcMonitor.right - mi.rcMonitor.left;
    int h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    if (!host_.attach(mi.rcMonitor.left, mi.rcMonitor.top, w, h, error)) return false;
    if (!renderer_->createSwapchain(host_.hwnd(), w, h, host_.raisedLayout(), error)) { host_.detach(false); return false; }
    DEVMODEW dm{}; dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) {
        displayHz_ = (int)dm.dmDisplayFrequency;
        player_->setRefreshRate((double)dm.dmDisplayFrequency);
    }
    return true;
}

bool App::applyIndex(int index, bool startup) {
    if (index < 0 || index >= (int)state_.items.size()) return false;
    const WallpaperItem& item = state_.items[index];
    if (missing_[index] || !fileExists(item.path)) {
        setNotice(L"Файл не найден. Укажите его заново или выберите другой.", true, true);
        return false;
    }
    std::wstring error;
    if (!ensureHost(error)) {
        setNotice(L"Не удалось включить обои: " + error, true, true);
        logLine(L"ensureHost failed: " + error);
        return false;
    }
    player_->stop();
    double now = nowSeconds();
    if (!player_->start(item.path, item.isImage, item, now, error)) {
        player_->stop();
        renderer_->releaseSwapchain();
        host_.detach(true);
        state_.applied = false;
        setNotice(L"Не удалось открыть «" + item.title + L"»: " + error, true, true);
        persist();
        updateTrayTip();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return false;
    }
    state_.active = index;
    state_.applied = true;
    pauseReasons_ &= ~ManualPause;
    resetStats(now);
    persist();
    logLine(format(L"applied #%d %s (%s) hw=%d %dx%d %.2ffps", index, item.path.c_str(), item.isImage ? L"photo" : L"video",
                   player_->hardwareDecoded() ? 1 : 0, player_->mediaWidth(), player_->mediaHeight(), player_->fps()));
    if (!startup) clearNotice();
    updateAutoReasons();
    syncPlayback(now);
    if (item.isImage) SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    updateTrayTip();
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void App::applySelected() {
    if (state_.selected < 0) return;
    if (missing_[state_.selected]) { relinkSelected(); return; }
    applyIndex(state_.selected, false);
}

void App::removeWallpaper(bool userAction) {
    if (player_) player_->stop();
    if (renderer_) renderer_->releaseSwapchain();
    host_.detach(true);
    pauseReasons_ &= ~ManualPause;
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    if (userAction) {
        state_.applied = false;
        persist();
        setNotice(L"Обои сняты. Рабочий стол вернулся к прежнему фону.", false, false);
    }
    updateTrayTip();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::removeSelected() {
    int idx = state_.selected;
    if (idx < 0 || idx >= (int)state_.items.size()) return;
    bool wasActive = idx == state_.active;
    if (wasActive) {
        if (state_.applied) removeWallpaper(true);
        state_.active = -1;
        state_.applied = false;
    }
    state_.items.erase(state_.items.begin() + idx);
    thumbs_.erase(thumbs_.begin() + idx);
    missing_.erase(missing_.begin() + idx);
    if (state_.active > idx) --state_.active;
    if (state_.items.empty()) { state_.selected = -1; state_.active = -1; state_.applied = false; }
    else if (idx >= (int)state_.items.size()) state_.selected = (int)state_.items.size() - 1;
    else state_.selected = idx;
    scrollOffset_ = std::min(scrollOffset_, std::max(0, (int)state_.items.size() * S(96) - S(504)));
    persist();
    setNotice(L"Ролик убран из библиотеки. Исходный файл не изменён.", false, false);
    updateTrayTip();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

std::wstring App::thumbnailPath(const std::wstring& mediaPath) const {
    return cacheDir_ + L"\\thumb_" + format(L"%016llX", (unsigned long long)fnv1a(mediaPath)) + L".bmp";
}

void App::addFiles(const std::vector<std::wstring>& files) {
    if (files.empty()) return;
    int added = 0, duplicates = 0, failed = 0;
    std::wstring firstError;
    int firstAdded = -1;
    for (const auto& raw : files) {
        if (raw.empty()) continue;
        std::wstring path = raw;
        std::replace(path.begin(), path.end(), L'/', L'\\');
        if (!isImagePath(path) && !isVideoPath(path)) {
            ++failed;
            if (firstError.empty()) firstError = L"«" + fileNameOf(path) + L"»: формат не поддерживается. Нужны видео или фото.";
            continue;
        }
        int duplicate = -1;
        for (int i = 0; i < (int)state_.items.size(); ++i)
            if (lower(state_.items[i].path) == lower(path)) { duplicate = i; break; }
        if (duplicate >= 0) { ++duplicates; if (firstAdded < 0) firstAdded = duplicate; continue; }
        if (!fileExists(path)) {
            ++failed;
            if (firstError.empty()) firstError = L"Файл не найден: " + path;
            continue;
        }
        Thumbnail thumb; MediaInfo info; std::wstring err;
        if (!makeThumbnail(path, thumb, &info, &err)) {
            ++failed;
            if (firstError.empty()) firstError = L"«" + fileNameOf(path) + L"»: " + err;
            continue;
        }
        bool image = isImagePath(path);
        WallpaperItem it;
        it.path = path;
        it.title = fileNameOf(path);
        it.isImage = image;
        it.glyphSize = 16;
        it.density = 0;
        it.speed = 1.0;
        it.width = info.width; it.height = info.height;
        it.duration = image ? 0.0 : info.duration;
        it.fps = image ? 0.0 : info.fps;
        it.codec = info.codec;
        saveThumbnail(thumbnailPath(path), thumb);
        state_.items.push_back(std::move(it));
        thumbs_.push_back(std::move(thumb));
        missing_.push_back(false);
        if (firstAdded < 0) firstAdded = (int)state_.items.size() - 1;
        ++added;
    }
    if (firstAdded >= 0) state_.selected = firstAdded;
    persist();
    if (failed > 0) {
        setNotice(firstError + (failed > 1 ? format(L" (ошибок: %d)", failed) : L""), true, true);
    } else if (added > 0) {
        setNotice(format(added == 1 ? L"Добавлено: %d файл. Нажмите «Применить обои»." : L"Добавлено файлов: %d. Выберите нужный и нажмите «Применить обои»." , added), false, false);
    } else if (duplicates > 0) {
        setNotice(L"Такой файл уже есть в библиотеке.", false, false);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::relinkSelected() {
    int idx = state_.selected;
    if (idx < 0) return;
    auto picked = pickMediaFiles(hwnd_, true);
    if (picked.empty()) return;
    std::wstring path = picked[0];
    if (!isImagePath(path) && !isVideoPath(path)) {
        setNotice(L"Выберите видео или фото поддерживаемого формата.", true, true);
        return;
    }
    Thumbnail thumb; MediaInfo info; std::wstring err;
    if (!makeThumbnail(path, thumb, &info, &err)) { setNotice(L"Не удалось открыть выбранный файл: " + err, true, true); return; }
    auto& it = state_.items[idx];
    std::wstring oldCache = thumbnailPath(it.path);
    it.path = path;
    it.title = fileNameOf(path);
    it.isImage = isImagePath(path);
    it.width = info.width; it.height = info.height;
    it.duration = it.isImage ? 0.0 : info.duration;
    it.fps = it.isImage ? 0.0 : info.fps;
    it.codec = info.codec;
    std::wstring newCache = thumbnailPath(path);
    if (lower(oldCache) != lower(newCache)) DeleteFileW(oldCache.c_str());
    saveThumbnail(newCache, thumb);
    thumbs_[idx] = std::move(thumb);
    missing_[idx] = false;
    persist();
    setNotice(L"Файл обновлён. Нажмите «Применить обои».", false, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::toggleManualPause() {
    if (!state_.applied || state_.active < 0 || state_.active >= (int)state_.items.size()) return;
    if (state_.items[state_.active].isImage || !player_) return;
    double now = nowSeconds();
    if (pauseReasons_ & ManualPause) pauseReasons_ &= ~ManualPause;
    else pauseReasons_ |= ManualPause;
    if (pauseReasons_ == 0) clearNotice();
    syncPlayback(now);
    updateTrayTip();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::toggleAutostart() {
    bool desired = !state_.autostart;
    if (!testMode_) {
        if (!setAutostart(exePath_, desired)) {
            setNotice(L"Не удалось изменить автозапуск в реестре Windows.", true, true);
            return;
        }
    }
    state_.autostart = desired;
    persist();
    setNotice(desired ? L"Автозапуск при входе в Windows включён." : L"Автозапуск при входе в Windows выключен.", false, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::onAppearanceChanged() {
    if (state_.selected < 0 || state_.selected >= (int)state_.items.size()) return;
    const auto& it = state_.items[state_.selected];
    if (state_.applied && state_.active == state_.selected && player_) {
        std::wstring err;
        if (!player_->updateAppearance(it, err)) { handlePlayerError(err); return; }
    }
    persist();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::onSpeedChanged(double speed) {
    if (state_.selected < 0 || state_.selected >= (int)state_.items.size()) return;
    auto& it = state_.items[state_.selected];
    if (it.isImage) return;
    it.speed = clampSpeed(speed);
    if (state_.applied && state_.active == state_.selected && player_) player_->setSpeed(it.speed, nowSeconds());
    persist();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::onFpsChanged(int limit) {
    if (state_.selected < 0 || state_.selected >= (int)state_.items.size()) return;
    auto& it = state_.items[state_.selected];
    if (it.isImage) return;
    it.fpsLimit = normalizeFpsLimit(limit);
    if (state_.applied && state_.active == state_.selected && player_) player_->setFpsLimit(it.fpsLimit);
    persist();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::setSelected(int index) {
    if (index < 0 || index >= (int)state_.items.size()) return;
    state_.selected = index;
    clearNotice();
    persist();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::persist() { saveState(iniPath_, state_); }

void App::setNotice(const std::wstring& text, bool isError, bool persistent) {
    notice_ = text;
    noticeIsError_ = isError;
    noticeUntil_ = persistent ? 0.0 : nowSeconds() + 5.5;
    if (isError) logLine(L"notice/error: " + text);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::clearNotice() { notice_.clear(); noticeIsError_ = false; noticeUntil_ = 0.0; }

bool App::foregroundIsFullscreen() const {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return false;
    wchar_t cls[128]{};
    GetClassNameW(fg, cls, 128);
    static const wchar_t* ignored[] = { L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Windows.UI.Core.CoreWindow", L"MultitaskingViewFrame", L"ForegroundStaging", L"XamlExplorerHostIslandWindow" };
    for (auto c : ignored) if (!_wcsicmp(cls, c)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
        if (!GetWindowRect(fg, &r)) return false;
    }
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{}; mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;
    const RECT& m = mi.rcMonitor;
    const int tol = 2;
    return r.left <= m.left + tol && r.top <= m.top + tol && r.right >= m.right - tol && r.bottom >= m.bottom - tol;
}

void App::updateAutoReasons() {
    int autoBits = 0;
    if (!displayOn_) autoBits |= DisplayPause;
    if (locked_) autoBits |= LockPause;
    if (suspended_) autoBits |= SuspendPause;
    bool fullscreen = foregroundIsFullscreen();
    if (fullscreen && testMode_) {
        wchar_t flag[4]{};
        if (GetEnvironmentVariableW(L"ASCIIWALLPAPER_TEST_RENDER_FULLSCREEN", flag, 4) > 0) fullscreen = false;
    }
    if (fullscreen) autoBits |= FullscreenPause;
    int next = (pauseReasons_ & ManualPause) | autoBits;
    if (next != pauseReasons_) {
        pauseReasons_ = next;
        updateTrayTip();
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::syncPlayback(double now) {
    if (!state_.applied || !player_ || !player_->isActive() || !player_->isVideo()) return;
    bool shouldRun = pauseReasons_ == 0;
    if (shouldRun && player_->state() == PlayerState::Paused) {
        double pos = player_->position(now);
        std::wstring err;
        if (!player_->resume(now, err)) {
            setNotice(L"Не удалось продолжить воспроизведение: " + err, true, true);
            pauseReasons_ |= ManualPause;
        } else {
            logLine(format(L"resumed from %.3fs, hardware=%d", pos, player_->hardwareDecoded() ? 1 : 0));
            if (noticeIsError_ && notice_.find(L"продолжить") != std::wstring::npos) clearNotice();
            updateTrayTip();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    } else if (!shouldRun && player_->state() == PlayerState::Playing) {
        double pos = player_->position(now);
        player_->pause(now);
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        logLine(format(L"paused at %.3fs, reasons=0x%X", pos, pauseReasons_));
        updateTrayTip();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::handlePlayerError(const std::wstring& error) {
    setNotice(L"Ошибка воспроизведения: " + error, true, true);
    if (player_ && player_->state() == PlayerState::Playing) {
        player_->pause(nowSeconds());
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    }
    pauseReasons_ |= ManualPause;
    updateTrayTip();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::doReattach() {
    if (!state_.applied) return;
    if (renderer_) renderer_->releaseSwapchain();
    host_.detach(false);
    std::wstring error;
    if (!ensureHost(error)) {
        setNotice(L"Не удалось вернуть обои на рабочий стол: " + error, true, true);
        return;
    }
    if (player_ && player_->isActive() && player_->state() != PlayerState::Playing) {
        std::wstring err;
        if (!player_->redraw(err)) handlePlayerError(err);
    }
    logLine(L"host reattached after Explorer or display change");
    if (noticeIsError_ && notice_.find(L"вернуть обои") != std::wstring::npos) clearNotice();
    resetStats(nowSeconds());
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::resetStats(double now) {
    lastUpdateCount_ = player_ ? player_->presentCount() : 0;
    lastStatsClock_ = now;
    measuredUpdates_ = 0.0;
    nextStatsTime_ = now + 0.5;
    getProcessCpuTime(lastCpuKernel_, lastCpuUser_);
    PROCESS_MEMORY_COUNTERS_EX pmc{}; pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc)))
        workingSetMb_ = pmc.WorkingSetSize / 1048576.0;
}

void App::updateStats(double now) {
    double dt = now - lastStatsClock_;
    if (dt <= 0.0001) return;
    uint64_t count = player_ ? player_->presentCount() : 0;
    measuredUpdates_ = (double)(count - lastUpdateCount_) / dt;
    lastUpdateCount_ = count;
    PROCESS_MEMORY_COUNTERS_EX pmc{}; pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc)))
        workingSetMb_ = pmc.WorkingSetSize / 1048576.0;
    uint64_t k = 0, u = 0; getProcessCpuTime(k, u);
    uint64_t delta = (k + u) - (lastCpuKernel_ + lastCpuUser_);
    DWORD cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (cpus == 0) cpus = 1;
    cpuPercent_ = (double)delta / (dt * 1.0e7 * cpus) * 100.0;
    lastCpuKernel_ = k; lastCpuUser_ = u;
    lastStatsClock_ = now;
    if (testMode_) logLine(format(L"stats loops=%llu msgs=%llu paints=%llu ticks=%llu upd=%.1f cpu=%.2f ws=%.1f", dbgLoops_, dbgMsgs_, dbgPaints_, dbgTicks_, measuredUpdates_, cpuPercent_, workingSetMb_));
    if (!notice_.empty() && noticeUntil_ > 0.0 && now >= noticeUntil_) clearNotice();
}

std::wstring App::statusText(bool shortText) const {
    if (!state_.applied || state_.active < 0 || state_.active >= (int)state_.items.size()) return L"Обои не выбраны";
    const auto& it = state_.items[state_.active];
    if (it.isImage) return L"Фото на обоях";
    if (pauseReasons_ & ManualPause) return L"Пауза";
    if (pauseReasons_ & FullscreenPause) return L"Пауза: полный экран";
    if (pauseReasons_ & DisplayPause) return L"Пауза: экран выключен";
    if (pauseReasons_ & LockPause) return L"Пауза: экран заблокирован";
    if (pauseReasons_ & SuspendPause) return L"Пауза: компьютер спит";
    if (player_ && player_->state() == PlayerState::Playing) {
        if (shortText) return L"воспроизведение";
        return format(L"Обои работают · %.0f fps", measuredUpdates_);
    }
    if (player_ && player_->state() == PlayerState::Paused) return L"Пауза";
    return L"Остановлено";
}

COLORREF App::statusColor() const {
    if (!state_.applied || state_.active < 0) return RGB(128, 148, 163);
    if (!notice_.empty() && noticeIsError_) return RGB(255, 126, 126);
    if (state_.items[state_.active].isImage) return RGB(116, 227, 154);
    if (pauseReasons_ != 0) return RGB(242, 184, 107);
    if (player_ && player_->state() == PlayerState::Playing) return RGB(116, 227, 154);
    return RGB(128, 148, 163);
}

std::wstring App::metaLine(const WallpaperItem& item) const {
    std::wstring s = item.isImage ? L"Фото" : L"Видео";
    if (item.width > 0 && item.height > 0) s += format(L"  ·  %d × %d", item.width, item.height);
    if (!item.isImage) {
        if (item.duration > 0.0) s += L"  ·  " + formatTime(item.duration);
        if (item.fps > 0.5 && item.fps < 1000.0) s += format(L"  ·  %.0f fps", item.fps);
    }
    if (!item.codec.empty()) {
        std::wstring c = item.codec;
        for (auto& ch : c) ch = (wchar_t)towupper(ch);
        s += L"  ·  " + c;
    }
    return s;
}

void App::addTrayIcon() {
    ZeroMemory(&nid_, sizeof(nid_));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAY_CALLBACK;
    nid_.hIcon = trayIcon_;
    wcscpy_s(nid_.szTip, L"ASCII Обои");
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    if (trayAdded_) updateTrayTip();
}

void App::updateTrayTip() {
    if (!trayAdded_ || !hwnd_) return;
    std::wstring tip = L"ASCII Обои · " + statusText(true);
    wcscpy_s(nid_.szTip, tip.c_str());
    nid_.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void App::showTrayMenu() {
    if (!hwnd_) return;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, TrayShow, L"Открыть настройки");
    SetMenuDefaultItem(menu, TrayShow, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    bool appliedVideo = state_.applied && state_.active >= 0 && state_.active < (int)state_.items.size() && !state_.items[state_.active].isImage;
    bool manual = (pauseReasons_ & ManualPause) != 0;
    AppendMenuW(menu, MF_STRING | (appliedVideo ? 0 : MF_GRAYED), TrayPause, manual ? L"Продолжить" : L"Пауза");
    HMENU speedMenu = CreatePopupMenu();
    struct SpeedChoice { double v; int id; const wchar_t* label; };
    SpeedChoice choices[] = { {1.0, TraySpeed1, L"1.00x"}, {0.75, TraySpeed075, L"0.75x"}, {0.5, TraySpeed05, L"0.50x"}, {0.25, TraySpeed025, L"0.25x"} };
    double current = appliedVideo ? state_.items[state_.active].speed : 0.0;
    for (auto& c : choices) {
        UINT flags = MF_STRING;
        if (!appliedVideo) flags |= MF_GRAYED;
        else if (std::abs(current - c.v) < 0.001) flags |= MF_CHECKED;
        AppendMenuW(speedMenu, flags, c.id, c.label);
    }
    AppendMenuW(menu, MF_POPUP | (appliedVideo ? 0 : MF_GRAYED), (UINT_PTR)speedMenu, L"Скорость");
    AppendMenuW(menu, MF_STRING | (state_.applied ? 0 : MF_GRAYED), TrayDetach, L"Снять обои");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, TrayExit, L"Выход");
    POINT pt{}; GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    int cmd = (int)TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, hwnd_, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    if (cmd) handleTrayCommand(cmd);
}

void App::handleTrayCommand(int cmd) {
    if (cmd == TrayShow) { showMainWindow(); return; }
    if (cmd == TrayPause) { toggleManualPause(); return; }
    if (cmd == TrayDetach) { if (state_.applied) removeWallpaper(true); return; }
    if (cmd == TrayExit) { exiting_ = true; PostQuitMessage(0); return; }
    double speed = 0.0;
    if (cmd == TraySpeed1) speed = 1.0;
    else if (cmd == TraySpeed075) speed = 0.75;
    else if (cmd == TraySpeed05) speed = 0.5;
    else if (cmd == TraySpeed025) speed = 0.25;
    if (speed > 0.0 && state_.applied && state_.active >= 0 && !state_.items[state_.active].isImage) {
        auto& it = state_.items[state_.active];
        it.speed = speed;
        if (player_) player_->setSpeed(speed, nowSeconds());
        persist();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::showMainWindow() {
    if (!hwnd_) return;
    if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOWNORMAL);
    windowVisible_ = true;
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::hideMainWindow() {
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_HIDE);
    windowVisible_ = false;
    hoverId_ = HitNone;
    if (!closeHintShown_ && trayAdded_) {
        closeHintShown_ = true;
        NOTIFYICONDATAW balloon = nid_;
        balloon.uFlags = NIF_INFO;
        wcscpy_s(balloon.szInfoTitle, L"ASCII Обои работают в трее");
        wcscpy_s(balloon.szInfo, L"Обои продолжают работать. Открыть настройки или выйти можно через значок в трее.");
        balloon.dwInfoFlags = NIIF_INFO;
        balloon.uTimeout = 5000;
        Shell_NotifyIconW(NIM_MODIFY, &balloon);
    }
}
