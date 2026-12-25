#include "app.h"
#include <shellapi.h>
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool background = false, noAutostart = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (!_wcsicmp(argv[i], L"--background")) background = true;
            else if (!_wcsicmp(argv[i], L"--no-autostart")) noAutostart = true;
        }
        LocalFree(argv);
    }
    int result = 1;
    {
        App app;
        result = app.run(instance, background, noAutostart);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return result;
}
