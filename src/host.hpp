#pragma once
#include "catalog.hpp"
#include <memory>

struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    ~Handle() {
        if (value) CloseHandle(value);
    }
};

inline bool sameProgram(DWORD pid, const wstring &exe) {
    Handle h;
    h.value = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    wchar_t file[32768];
    DWORD length = ARRAYSIZE(file);
    return h.value && QueryFullProcessImageNameW(h.value, 0, file, &length) && equalPath(file, exe);
}

struct Candidate {
    const wstring &exe;
    DWORD pid;
    HWND best = nullptr;
    long long area = 0;
    bool hidden = false;

    static BOOL CALLBACK inspect(HWND w, LPARAM data) {
        auto &c = *reinterpret_cast<Candidate *>(data);
        DWORD id = 0;
        GetWindowThreadProcessId(w, &id);
        if (!id || (c.pid && id != c.pid) || GetWindow(w, GW_OWNER) ||
            (GetWindowLongW(w, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)))
            return TRUE;
        wchar_t cls[128] = {};
        GetClassNameW(w, cls, ARRAYSIZE(cls));
        if (wcscmp(cls, L"#32770") == 0) return TRUE;
        RECT r{};
        if (!GetWindowRect(w, &r)) return TRUE;
        const int width = r.right - r.left, height = r.bottom - r.top;
        if (!IsIconic(w) && (width < 240 || height < 200)) return TRUE;
        if (!sameProgram(id, c.exe)) return TRUE;
        if (!IsWindowVisible(w)) {
            c.hidden = true;
            return TRUE;
        }
        long long score = IsIconic(w) ? 1 : 1LL * width * height;
        if (score > c.area) {
            c.best = w;
            c.area = score;
        }
        return TRUE;
    }

    HWND find() {
        EnumWindows(inspect, reinterpret_cast<LPARAM>(this));
        return best;
    }
};

// The manager owns only the container. Restore the foreign HWND before
// destroying its parent, including on partial attachment failures.
struct Tab {
    Profile profile;
    wstring exe;
    HWND pane = nullptr, client = nullptr;
    DWORD pid = 0;
    Handle process;
    ULONGLONG started = 0;
    LONG style = 0, exStyle = 0;
    WINDOWPLACEMENT placement{};
    RECT previousRect{};

    explicit Tab(const Profile &p) : profile(p), exe(join(p.dir, L"Telegram.exe")) {}
    ~Tab() {
        if (pane && !ownsClient()) DestroyWindow(pane);
    }

    bool ownsClient() const {
        DWORD id = 0;
        return client && GetWindowThreadProcessId(client, &id) && id == pid && GetParent(client) == pane;
    }

    bool launch() {
        // Use the ordinary single-instance policy for this working directory.
        wstring work = profile.dir;
        if (work.back() == L'\\') work += L".";
        wstring command = L"\"" + exe + L"\" -workdir \"" + work + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                            profile.dir.c_str(), &si, &pi))
            return false;
        process.value = pi.hProcess;
        CloseHandle(pi.hThread);
        pid = pi.dwProcessId;
        started = GetTickCount64();
        return true;
    }

    void fit() const {
        if (!ownsClient()) return;
        RECT r{};
        GetClientRect(pane, &r);
        SetWindowPos(client, nullptr, 0, 0, r.right, r.bottom,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }

    static bool change(HWND w, int index, LONG value) {
        SetLastError(0);
        return SetWindowLongW(w, index, value) || GetLastError() == 0;
    }

    void original(HWND w) const {
        change(w, GWL_STYLE, style);
        change(w, GWL_EXSTYLE, exStyle);
        SetWindowPos(w, nullptr, 0, 0, 0, 0,
                     SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        SetWindowPlacement(w, &placement);
        if (placement.showCmd == SW_SHOWNORMAL) {
            SetWindowPos(w, nullptr, previousRect.left, previousRect.top,
                         previousRect.right - previousRect.left, previousRect.bottom - previousRect.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
    }

    bool attach(HWND w) {
        DWORD id = 0;
        GetWindowThreadProcessId(w, &id);
        if (!id || (pid && pid != id) || !sameProgram(id, exe) || IsHungAppWindow(w)) return false;
        pid = id;
        placement.length = sizeof(placement);
        if (!GetWindowRect(w, &previousRect) || !GetWindowPlacement(w, &placement)) return false;
        style = GetWindowLongW(w, GWL_STYLE);
        exStyle = GetWindowLongW(w, GWL_EXSTYLE);
        if (style & WS_CHILD) return false;
        if (IsIconic(w) || IsZoomed(w)) ShowWindow(w, SW_RESTORE);
        const LONG border = WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX |
                            WS_MAXIMIZEBOX | WS_MINIMIZE | WS_MAXIMIZE;
        if (!change(w, GWL_STYLE, (style & ~border) | WS_CHILD) ||
            !change(w, GWL_EXSTYLE,
                    exStyle & ~(WS_EX_APPWINDOW | WS_EX_TOPMOST | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE))) {
            original(w);
            return false;
        }
        SetParent(w, pane);
        if (GetParent(w) != pane) {
            original(w);
            return false;
        }
        client = w;
        SetWindowPos(w, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                         SWP_SHOWWINDOW);
        fit();
        RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return true;
    }

    bool release() {
        if (!ownsClient()) return true;
        HWND w = client;
        SetParent(w, nullptr);
        if (GetParent(w) == pane) return false;
        original(w);
        client = nullptr;
        return true;
    }
};
