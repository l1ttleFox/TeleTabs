#include <windows.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <thread>
#include "host.hpp"
#include "ui.hpp"

using namespace ui;
using std::to_wstring;

namespace {
constexpr wchar_t key[] = L"Software\\TeleTabs";
constexpr wchar_t className[] = L"TeleTabs.Main";
wstring lastFolder() {
    wchar_t path[32768] = {};
    DWORD bytes = sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER, key, L"Folder", RRF_RT_REG_SZ, nullptr, path, &bytes) ==
        ERROR_SUCCESS)
        return path;
    return {};
}

struct App {
    HWND window{}, search{};
    Fonts fonts;
    HBRUSH field = CreateSolidBrush(hover);
    wstring root, filter;
    std::shared_ptr<Scan> scan;
    std::vector<Profile> profiles;
    std::vector<size_t> visible;
    std::vector<std::unique_ptr<Tab>> tabs;
    std::vector<Action> actions;
    int width{}, height{}, sidebar{}, top{}, listTop{}, rows{}, first{}, active = -1;
    int tabStart{}, capacity{};
    unsigned skipped{};
    POINT mouse{-1, -1};
    bool busy = false;

    ~App() {
        if (scan) scan->cancel = true;
        DeleteObject(field);
    }

    void refresh() {
        if (active >= 0 && active < static_cast<int>(tabs.size()) && tabs[active]->client) {
            RECT left = box(0, 0, sidebar, height), header = box(sidebar, 0, width - sidebar, top);
            InvalidateRect(window, &left, FALSE);
            InvalidateRect(window, &header, FALSE);
        } else
            InvalidateRect(window, nullptr, FALSE);
    }

    void message(const wstring &s) {
        bool wasBusy = busy;
        busy = true;
        MessageBoxW(window, s.c_str(), L"TeleTabs", MB_OK | MB_ICONINFORMATION);
        busy = wasBusy;
    }

    void updateFilter() {
        wchar_t query[256]{};
        GetWindowTextW(search, query, ARRAYSIZE(query));
        filter = query;
        visible.clear();
        for (size_t i = 0; i < profiles.size(); ++i) {
            if (filter.empty() || FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | NORM_IGNORECASE,
                                                  profiles[i].relative.c_str(), -1, query, -1, nullptr,
                                                  nullptr, nullptr, 0) >= 0)
                visible.push_back(i);
        }
        first = 0;
        refresh();
    }

    void startScan(const wstring &path) {
        if (path.empty()) return;
        if (scan) scan->cancel = true;
        root = path;
        profiles.clear();
        visible.clear();
        skipped = 0;
        SetWindowTextW(search, L"");
        scan = std::make_shared<Scan>();
        std::thread([job = scan, folder = root] { job->run(folder); }).detach();
        refresh();
    }

    void chooseFolder() {
        IFileOpenDialog *dialog = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dialog)))) {
            message(L"Не удалось открыть окно выбора папки.");
            return;
        }
        busy = true;
        DWORD opts = 0;
        dialog->GetOptions(&opts);
        dialog->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dialog->SetTitle(L"Общая папка с портативными копиями Telegram");
        IShellItem *item = nullptr;
        if (SUCCEEDED(dialog->Show(window)) && SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                RegSetKeyValueW(HKEY_CURRENT_USER, key, L"Folder", REG_SZ, path,
                                static_cast<DWORD>((wcslen(path) + 1) * sizeof(wchar_t)));
                startScan(path);
                CoTaskMemFree(path);
            }
            item->Release();
        }
        dialog->Release();
        busy = false;
    }

    int indexOf(const wstring &dir) const {
        for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
            if (equalPath(dir, tabs[i]->profile.dir)) return i;
        return -1;
    }

    void arrange() {
        RECT client{};
        GetClientRect(window, &client);
        width = client.right;
        height = client.bottom;
        sidebar = px(286);
        top = px(60);
        listTop = px(209);
        rows = std::max(1, (height - listTop - px(46)) / px(62));
        first = std::clamp(first, 0, std::max(0, static_cast<int>(visible.size()) - rows));
        capacity = std::max(1, (width - sidebar - px(237)) / px(145));
        if (active >= tabStart + capacity) tabStart = active - capacity + 1;
        tabStart =
            std::clamp(std::min(active, tabStart), 0, std::max(0, static_cast<int>(tabs.size()) - capacity));
        MoveWindow(search, px(30), px(133), sidebar - px(60), px(23), TRUE);
        for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
            if (i != active || !tabs[i]->ownsClient()) ShowWindow(tabs[i]->pane, SW_HIDE);
        }
        if (active >= 0 && tabs[active]->ownsClient()) {
            auto &t = *tabs[active];
            MoveWindow(t.pane, sidebar, top, std::max(1, width - sidebar), std::max(1, height - top), TRUE);
            t.fit();
            ShowWindow(t.pane, SW_SHOWNOACTIVATE);
            // Give the other process a chance to finish deferred resize messages.
            SetTimer(window, 2, 150, nullptr);
            SetTimer(window, 3, 500, nullptr);
        }
        // Repaint the full hierarchy after the previous pane has been hidden.
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    }

    void select(int i) {
        if (i < 0 || i >= static_cast<int>(tabs.size())) return;
        active = i;
        auto &t = *tabs[i];
        if (t.ownsClient() && (!(GetWindowLongW(t.client, GWL_STYLE) & WS_VISIBLE) || IsIconic(t.client)))
            ShowWindowAsync(t.client, SW_RESTORE);
        SetFocus(window);
        arrange();
        SetWindowTextW(window, (t.profile.relative + L"   —   TeleTabs").c_str());
    }

    bool detach(int i) {
        if (i < 0 || i >= static_cast<int>(tabs.size())) return true;
        if (!tabs[i]->release()) {
            message(L"Не удалось отсоединить окно. Закройте Telegram через его меню и повторите.");
            return false;
        }
        tabs.erase(tabs.begin() + i);
        if (active > i || active >= static_cast<int>(tabs.size())) --active;
        if (active >= 0)
            select(active);
        else {
            SetWindowTextW(window, L"TeleTabs");
            arrange();
        }
        return true;
    }

    void open(Profile p) {
        int i = indexOf(p.dir);
        if (i >= 0) {
            select(i);
            return;
        }
        if (!portable(p.dir)) {
            message(L"Telegram.exe или tdata больше не доступны. Обновите список.");
            return;
        }
        auto t = std::make_unique<Tab>(p);
        t->pane = CreateWindowExW(0, L"TeleTabs.Pane", L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                  sidebar, top, width - sidebar, height - top, window, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
        if (!t->pane) {
            message(L"Не удалось создать вкладку.");
            return;
        }
        Candidate candidate{t->exe, 0};
        if (HWND w = candidate.find()) {
            if (!t->attach(w)) {
                message(
                    L"Не удалось встроить окно. Проверьте, что обе программы запущены без повышения прав.");
                return;
            }
        } else if (candidate.hidden) {
            message(L"Окно скрыто. Откройте Telegram из трея и снова выберите папку в списке.");
            return;
        } else if (!t->launch()) {
            message(L"Не удалось запустить Telegram.exe. Код Windows " + to_wstring(GetLastError()));
            return;
        }
        tabs.push_back(std::move(t));
        select(static_cast<int>(tabs.size()) - 1);
    }

    void tick() {
        if (busy) return;
        busy = true;
        if (scan && scan->done) {
            profiles = std::move(scan->items);
            skipped = scan->skipped;
            scan.reset();
            updateFilter();
        }
        for (int i = static_cast<int>(tabs.size()) - 1; i >= 0; --i) {
            auto &t = *tabs[i];
            if (t.client) {
                if (!t.ownsClient() || !(GetWindowLongW(t.client, GWL_STYLE) & WS_VISIBLE) ||
                    IsIconic(t.client))
                    detach(i);
                continue;
            }
            const auto elapsed = GetTickCount64() - t.started;
            if (elapsed < 500) continue;
            bool ended = WaitForSingleObject(t.process.value, 0) == WAIT_OBJECT_0;
            Candidate candidate{t.exe, ended ? 0u : t.pid};
            HWND found = candidate.find();
            if (found && ended) t.pid = 0;
            if (found && t.attach(found)) {
                arrange();
            } else if (found || elapsed > 25000 || (ended && elapsed > 4000)) {
                wstring label = t.profile.relative;
                detach(i);
                message(label + L"\n\nНе удалось подключить окно. Если Telegram в трее, откройте его и "
                                L"выберите эту копию ещё раз. Можно продолжить в отдельном окне.");
            }
        }
        busy = false;
    }

    void draw(Canvas &c) {
        actions.clear();
        auto hot = [&](RECT r) { return PtInRect(&r, mouse) != FALSE; };
        auto button = [&](RECT r, const wstring &title, std::function<void()> fn, bool primary = false) {
            actions.push_back({r, std::move(fn)});
            c.fill(r, primary ? (hot(r) ? RGB(134, 240, 214) : mint) : (hot(r) ? line : hover), 8);
            c.label(title, r, fonts.bold, primary ? ink : white, DT_CENTER);
        };
        c.fill(box(0, 0, width, height), bg);
        c.fill(box(0, 0, sidebar, height), rail);
        c.fill(box(sidebar - 1, 0, 1, height), line);
        c.logo(px(19), px(18), px(8));
        c.label(L"TeleTabs", box(px(62), px(13), px(170), px(39)), fonts.big, white);
        button(
            box(px(18), px(71), px(155), px(37)), root.empty() ? L"Выбрать папку" : L"Сменить папку",
            [this] { chooseFolder(); }, root.empty());
        if (!root.empty())
            button(box(px(180), px(71), px(88), px(37)), L"Обновить", [this] { startScan(root); });
        c.fill(box(px(18), px(124), sidebar - px(36), px(40)), hover, 8);
        if (filter.empty() && GetFocus() != search) {
            // The empty edit is hidden behind its placeholder until clicked.
            RECT r = box(px(18), px(124), sidebar - px(36), px(40));
            c.label(L"Поиск по пути", box(px(30), px(124), px(200), px(40)), fonts.normal, muted);
            actions.push_back({r, [this] {
                                   ShowWindow(search, SW_SHOW);
                                   SetFocus(search);
                               }});
        }
        wstring caption = scan ? L"Поиск папок…" : L"ПАПКИ    " + to_wstring(visible.size());
        c.label(caption, box(px(21), px(174), sidebar - px(42), px(30)), fonts.small, muted);
        for (int j = 0; j < rows && first + j < static_cast<int>(visible.size()); ++j) {
            const auto &p = profiles[visible[first + j]];
            int tab = indexOf(p.dir);
            bool current = tab >= 0 && tab == active;
            int y = listTop + j * px(62);
            RECT r = box(px(10), y, sidebar - px(22), px(58));
            if (hot(r) || current) c.fill(r, current ? selected : hover, 9);
            auto avatar = box(px(21), y + px(11), px(36), px(36));
            c.fill(avatar, current ? mint : line, 12);
            c.label(to_wstring(visible[first + j] + 1), avatar, fonts.bold, current ? ink : white, DT_CENTER);
            c.label(p.label, box(px(69), y + px(5), sidebar - px(106), px(24)), fonts.bold, white);
            c.label(p.relative == p.label ? L".\\" + p.relative : p.relative,
                    box(px(69), y + px(28), sidebar - px(93), px(23)), fonts.small, muted, DT_PATH_ELLIPSIS);
            if (tab >= 0) c.fill(box(sidebar - px(30), y + px(14), px(8), px(8)), mint, 4);
            actions.push_back({r, [this, p] { open(p); }});
        }
        int count = static_cast<int>(visible.size());
        if (count > rows) {
            const int track = rows * px(62), thumb = std::max(px(20), track * rows / count);
            c.fill(box(sidebar - px(7), listTop + (track - thumb) * first / (count - rows), px(4), thumb),
                   line, 2);
        }
        c.fill(box(0, height - px(46), sidebar, 1), line);
        c.label(skipped ? L"Пропущено папок " + to_wstring(skipped)
                        : (root.empty() ? L"Папка не выбрана" : root),
                box(px(19), height - px(46), sidebar - px(38), px(46)), fonts.small, muted, DT_PATH_ELLIPSIS);

        int n = static_cast<int>(tabs.size());
        c.fill(box(sidebar, 0, width - sidebar, top), rail);
        c.fill(box(sidebar, top - 1, width - sidebar, 1), line);
        if (!n) {
            c.label(L"Нет открытых вкладок", box(sidebar + px(25), 0, width - sidebar - px(50), top),
                    fonts.normal, muted);
        } else {
            int x = sidebar + px(12);
            if (n > capacity) {
                button(box(x, px(12), px(32), px(36)), L"‹", [this, n] { select((active + n - 1) % n); });
                x += px(39);
                button(box(x, px(12), px(32), px(36)), L"›", [this, n] { select((active + 1) % n); });
                x += px(40);
            }
            int tw = std::min(px(198), (width - x - px(144)) / std::min(n, capacity));
            for (int i = tabStart; i < std::min(n, tabStart + capacity); ++i) {
                auto r = box(x, px(10), tw - px(5), px(40));
                if (active == i || hot(r)) c.fill(r, active == i ? selected : hover, 8);
                auto &p = tabs[i]->profile;
                bool duplicate = std::count_if(tabs.begin(), tabs.end(), [&](const auto &t) {
                                     return t->profile.label == p.label;
                                 }) > 1;
                c.label(duplicate ? p.relative : p.label, box(x + px(10), px(10), tw - px(25), px(40)),
                        fonts.bold, active == i ? mint : muted, DT_PATH_ELLIPSIS | DT_CENTER);
                actions.push_back({r, [this, i] { select(i); }});
                x += tw;
            }
            button(box(width - px(139), px(12), px(124), px(36)),
                   tabs[active]->client ? L"Отсоединить" : L"Не ждать", [this] { detach(active); });
        }
        if (active >= 0 && tabs[active]->client) return;
        const int center = (width + sidebar) / 2, y = (height + top) / 2 - px(115);
        c.logo(center - px(28), y, px(14));
        wstring headline, hint, sub;
        if (active >= 0) {
            headline = L"Запуск Telegram…";
            hint = tabs[active]->profile.relative;
            sub = L"Можно переключиться на другую вкладку.";
        } else if (root.empty()) {
            headline = L"Добавьте портативные копии";
            hint = L"Выберите общую папку. TeleTabs найдёт Telegram.exe";
            sub = L"рядом с tdata на любом уровне вложенности.";
        } else if (scan) {
            headline = L"Поиск копий Telegram…";
            hint = root;
        } else if (profiles.empty()) {
            headline = L"Копии не найдены";
            hint = L"Проверьте доступ к папке и наличие Telegram.exe";
            sub = L"рядом с каталогом tdata.";
        } else {
            headline = L"Выберите папку слева";
            hint = L"Telegram откроется во вкладке по клику.";
            sub = L"Кнопка «Отсоединить» вернёт отдельное окно.";
        }
        int space = width - sidebar - px(30);
        auto centerText = [&](const wstring &s, int dy, HFONT f, COLORREF color) {
            c.label(s, box(sidebar + px(15), y + px(dy), space, px(32)), f, color, DT_CENTER);
        };
        centerText(headline, 78, fonts.big, white);
        centerText(hint, 121, fonts.normal, muted);
        centerText(sub, 145, fonts.normal, muted);
        if (!scan && active < 0 && profiles.empty())
            button(
                box(center - px(98), y + px(198), px(196), px(43)), L"Выбрать папку",
                [this] { chooseFolder(); }, true);
    }

    void paint() {
        PAINTSTRUCT ps;
        auto target = BeginPaint(window, &ps);
        if (width > 0 && height > 0) {
            auto dc = CreateCompatibleDC(target);
            auto bitmap = CreateCompatibleBitmap(target, width, height);
            auto old = SelectObject(dc, bitmap);
            Canvas canvas{dc, fonts};
            draw(canvas);
            BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
            SelectObject(dc, old);
            DeleteObject(bitmap);
            DeleteDC(dc);
        }
        EndPaint(window, &ps);
    }

    int actionAt(POINT pt) const {
        for (size_t i = 0; i < actions.size(); ++i)
            if (PtInRect(&actions[i].rect, pt)) return static_cast<int>(i);
        return -1;
    }

    LRESULT handle(UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case WM_CREATE: {
            dpi = GetDpiForWindow(window);
            fonts.reset();
            BOOL dark = TRUE;
            DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
            search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 1, 1, window, nullptr,
                                     GetModuleHandleW(nullptr), nullptr);
            SendMessageW(search, EM_SETLIMITTEXT, 255, 0);
            SendMessageW(search, WM_SETFONT, (WPARAM)fonts.normal, TRUE);
            SetTimer(window, 1, 350, nullptr);
            arrange();
            startScan(lastFolder());
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto info = reinterpret_cast<MINMAXINFO *>(l);
            info->ptMinTrackSize = {px(860), px(590)};
            return 0;
        }
        case WM_SIZE:
            if (w != SIZE_MINIMIZED && search) arrange();
            return 0;
        case WM_DPICHANGED: {
            dpi = HIWORD(w);
            fonts.reset();
            SendMessageW(search, WM_SETFONT, (WPARAM)fonts.normal, TRUE);
            RECT r = *reinterpret_cast<RECT *>(l);
            SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            arrange();
            return 0;
        }
        case WM_COMMAND:
            if ((HWND)l == search) {
                if (HIWORD(w) == EN_CHANGE) {
                    updateFilter();
                    if (filter.empty() && GetFocus() != search) ShowWindow(search, SW_HIDE);
                }
                if (HIWORD(w) == EN_KILLFOCUS && filter.empty()) ShowWindow(search, SW_HIDE);
                refresh();
            }
            return 0;
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)w, white);
            SetBkColor((HDC)w, hover);
            return (LRESULT)field;
        case WM_PAINT:
            paint();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (w == 2 || w == 3) {
                KillTimer(window, w);
                if (active >= 0 && tabs[active]->ownsClient())
                    RedrawWindow(tabs[active]->client, nullptr, nullptr,
                                 RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            } else
                tick();
            return 0;
        case WM_MOUSEMOVE: {
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (actionAt(pt) != actionAt(mouse)) refresh();
            mouse = pt;
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            mouse = {-1, -1};
            refresh();
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(window, &pt);
                SetCursor(LoadCursorW(nullptr, actionAt(pt) >= 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(window, &pt);
            if (pt.x < sidebar) {
                int step = GET_WHEEL_DELTA_WPARAM(w) > 0 ? -3 : 3;
                first = std::clamp(first + step, 0, std::max(0, static_cast<int>(visible.size()) - rows));
                refresh();
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (busy) return 0;
            UpdateWindow(window);
            int i = actionAt({GET_X_LPARAM(l), GET_Y_LPARAM(l)});
            if (i >= 0) {
                auto run = actions[i].run;
                busy = true;
                run();
                busy = false;
            } else
                SetFocus(window);
            return 0;
        }
        case WM_CLOSE:
            if (busy) return 0;
            busy = true;
            while (!tabs.empty()) {
                if (!detach(static_cast<int>(tabs.size() - 1))) {
                    busy = false;
                    return 0;
                }
            }
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, msg, w, l);
    }
};

LRESULT CALLBACK dispatch(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto app = reinterpret_cast<App *>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        app = static_cast<App *>(reinterpret_cast<CREATESTRUCTW *>(lp)->lpCreateParams);
        app->window = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    return app ? app->handle(msg, wp, lp) : DefWindowProcW(w, msg, wp, lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Handle singleton;
    singleton.value = CreateMutexW(nullptr, FALSE, L"Local\\TeleTabs.Main.Instance");
    if (singleton.value && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND previous = FindWindowW(className, nullptr)) {
            if (IsIconic(previous)) ShowWindow(previous, SW_RESTORE);
            SetForegroundWindow(previous);
        }
        return 0;
    }
    if (FAILED(OleInitialize(nullptr))) return 1;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.lpszClassName = className;
    wc.lpfnWndProc = dispatch;
    if (!RegisterClassW(&wc)) return 1;
    wc.lpszClassName = L"TeleTabs.Pane";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpfnWndProc = DefWindowProcW;
    if (!RegisterClassW(&wc)) return 1;
    App app;
    dpi = GetDpiForSystem();
    RECT r{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0);
    int width = std::min<int>(px(1200), r.right - r.left);
    int height = std::min<int>(px(800), r.bottom - r.top);
    auto window = CreateWindowExW(0, className, L"TeleTabs", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  (r.left + r.right - width) / 2, (r.top + r.bottom - height) / 2, width,
                                  height, nullptr, nullptr, instance, &app);
    if (!window) return 1;
    ShowWindow(window, show);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.hwnd == app.search && !app.busy) {
            if (msg.wParam == VK_ESCAPE) {
                SetWindowTextW(app.search, L"");
                SetFocus(window);
                continue;
            }
            if (msg.wParam == VK_RETURN && !app.visible.empty()) {
                app.busy = true;
                app.open(app.profiles[app.visible.front()]);
                app.busy = false;
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    OleUninitialize();
    return 0;
}
