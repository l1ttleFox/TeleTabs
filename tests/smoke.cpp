// Run from a console. No Telegram installation, existing files or settings are used.
#include "../src/host.hpp"
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;
static void check(bool result, const char *description) {
    if (!result) {
        std::cerr << "FAIL " << description << " (Windows " << GetLastError() << ")\n";
        std::exit(1);
    }
    std::cout << "OK " << description << std::endl;
}

int wmain(int argc, wchar_t **argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 3 && wstring(argv[1]) == L"-workdir") {
        if (!equalPath(fs::current_path().wstring(), argv[2])) return 2;
        auto w = CreateWindowExW(WS_EX_APPWINDOW, L"STATIC", L"TeleTabs test window",
                                 WS_VISIBLE | WS_OVERLAPPEDWINDOW, 50, 50, 640, 480, nullptr, nullptr,
                                 nullptr, nullptr);
        MSG msg;
        while (IsWindow(w) && GetMessageW(&msg, nullptr, 0, 0) > 0)
            DispatchMessageW(&msg);
        return 0;
    }
    const auto temp =
        fs::temp_directory_path() / (L"TeleTabs Test " + std::to_wstring(GetCurrentProcessId()));
    check(fs::create_directory(temp), "create isolated test folder");
    auto fixture = [&](const fs::path &rel) {
        fs::create_directories(temp / rel / L"tdata");
        fs::copy_file(fs::absolute(argv[0]), temp / rel / L"Telegram.exe");
    };
    fixture(L"Группа A/Альфа/Telegram");
    fixture(L"Группа B/Альфа/Telegram");
    fixture(L"Группа B/Альфа/Telegram/tdata/ignore");
    fs::create_directory(temp / L"empty");
    fs::create_directory(temp / L"empty/tdata");
    fs::copy_file(fs::absolute(argv[0]), temp / L"Telegram.exe");
    Scan scan;
    scan.run(temp.wstring());
    check(scan.done && scan.items.size() == 2 && scan.skipped == 0,
          "nested paths, no traversal of tdata, incomplete pairs");
    check(scan.items[0].label == L"Альфа" && scan.items[0].relative != scan.items[1].relative,
          "duplicate labels with different paths");
    Scan single;
    single.run(scan.items[0].dir);
    check(single.items.size() == 1, "root itself is portable");
    {
        Tab tab(scan.items.front());
        check(tab.launch(), "start process in selected working directory");
        HWND child = nullptr;
        for (int i = 0; i < 100 && !child; ++i) {
            Sleep(80);
            child = Candidate{tab.exe, tab.pid}.find();
        }
        check(child && !sameProgram(tab.pid, join(scan.items[1].dir, L"Telegram.exe")),
              "match process by executable path");
        auto pane = CreateWindowExW(0, L"STATIC", L"Test host", WS_VISIBLE | WS_OVERLAPPEDWINDOW, 0, 0, 820,
                                    650, nullptr, nullptr, nullptr, nullptr);
        tab.pane = pane;
        RECT before{}, after{};
        GetWindowRect(child, &before);
        LONG oldStyle = GetWindowLongW(child, GWL_STYLE);
        LONG oldEx = GetWindowLongW(child, GWL_EXSTYLE);
        check(tab.attach(child) && tab.ownsClient(), "attach foreign window");
        ShowWindow(pane, SW_HIDE);
        check(!IsWindowVisible(child), "hide inactive tab");
        ShowWindow(pane, SW_SHOW);
        check(IsWindowVisible(child), "show active tab");
        check(tab.release() && !GetParent(child), "detach");
        check(GetWindowLongW(child, GWL_STYLE) == oldStyle && GetWindowLongW(child, GWL_EXSTYLE) == oldEx,
              "restore window styles");
        GetWindowRect(child, &after);
        check(EqualRect(&before, &after), "restore window position and size");
        PostMessageW(child, WM_CLOSE, 0, 0);
        check(WaitForSingleObject(tab.process.value, 5000) == WAIT_OBJECT_0, "clean exit of test process");
    }
    fs::remove_all(temp);
    return 0;
}
