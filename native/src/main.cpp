#include "app_ui.h"
#include "common.h"
#include "http_server.h"

#include <imm.h>
#include <shellapi.h>

#include <string>

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    // FastMD Law #4: skip TSF/IME init on UI thread before the first frame (saves 12-35 ms!)
    ImmDisableIME(0);

    bool argMinimized = false;
    bool argShow = false;
    bool argHeadless = false;
    bool argBench = false;
    int argPort = 0;
    bool installFirewallRule = false;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; i++) {
            std::wstring a(argv[i]);
            if (a == L"--minimized") argMinimized = true;
            else if (a == L"--show") argShow = true;
            else if (a == L"--headless") argHeadless = true;
            else if (a == L"--bench") argBench = true;
            else if ((a == L"--port" || a == L"--install-private-rule") && i + 1 < argc) {
                installFirewallRule = a == L"--install-private-rule";
                try { argPort = std::stoi(argv[++i]); } catch (...) {}
            }
        }
        LocalFree(argv);
    }

    if (installFirewallRule) return dh::InstallPrivateFirewallRule(argPort) ? 0 : 1;
    dh::InitLogging();
    auto settings = dh::Settings::Load();
    bool startMin = !argShow && (argMinimized || (!argBench && settings.start_minimized));

    // Single-instance Windows Mutex (skip only in custom-port test or bench mode)
    HANDLE hMutex = nullptr;
    if (argPort == 0 && !argBench) {
        hMutex = CreateMutexW(nullptr, FALSE, L"Local\\DotaHelper_SingleInstance_v2");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (HWND existing = FindWindowW(L"DotaHelper.Main", nullptr)) {
                PostMessageW(existing, dh::WM_APP_SHOW, 0, 0);
            }
            if (hMutex) CloseHandle(hMutex);
            return 0;
        }
    }

    dh::AppCore core;

    if (argHeadless) {
        // Headless server mode for automated smoke tests & CPU/RAM benchmarks
        if (argBench) return 1;
        core.Start(argPort);
        core.WaitForQuit();
        bool started = core.IsListening();
        core.Stop();
        if (hMutex) CloseHandle(hMutex);
        return started ? 0 : 1;
    }

    dh::DesktopAppWindow win(core);
    if (!win.Create(hInst, startMin, argBench)) {
        core.Stop();
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    if (!argBench) core.Start(argPort);
    int rc = win.RunMessageLoop();
    win.FinishWorkers();
    core.Stop();
    if (hMutex) CloseHandle(hMutex);
    return rc;
}
