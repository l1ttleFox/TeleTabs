#pragma once
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

using std::wstring;

inline bool equalPath(const wstring &a, const wstring &b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

inline wstring join(const wstring &dir, const wstring &leaf) {
    return dir + (dir.back() == L'\\' ? L"" : L"\\") + leaf;
}

inline wstring baseName(const wstring &path) { return path.substr(path.find_last_of(L'\\') + 1); }

inline bool portable(const wstring &dir) {
    const auto exe = GetFileAttributesW(join(dir, L"Telegram.exe").c_str());
    const auto data = GetFileAttributesW(join(dir, L"tdata").c_str());
    return exe != INVALID_FILE_ATTRIBUTES &&
           !(exe & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           data != INVALID_FILE_ATTRIBUTES && (data & FILE_ATTRIBUTE_DIRECTORY);
}

struct Profile {
    wstring dir;
    wstring relative;
    wstring label;
};

struct Scan {
    std::vector<Profile> items;
    unsigned skipped = 0;
    std::atomic<bool> cancel{false}, done{false};

    // Only inspect names in parent directories. Never enumerate a tdata tree.
    void run(const wstring &root) {
        std::vector<wstring> todo{root};
        while (!todo.empty() && !cancel) {
            wstring dir = std::move(todo.back());
            todo.pop_back();
            if (equalPath(baseName(dir), L"tdata")) continue;

            WIN32_FIND_DATAW entry;
            HANDLE h = FindFirstFileW(join(dir, L"*").c_str(), &entry);
            if (h == INVALID_HANDLE_VALUE) {
                if (GetLastError() != ERROR_FILE_NOT_FOUND) ++skipped;
                continue;
            }
            bool exe = false, data = false;
            do {
                wstring name = entry.cFileName;
                if (name == L"." || name == L"..") continue;
                if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    if (equalPath(name, L"tdata"))
                        data = true;
                    else if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                        todo.push_back(join(dir, name));
                } else if (equalPath(name, L"Telegram.exe") &&
                           !(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    exe = true;
                }
            } while (!cancel && FindNextFileW(h, &entry));
            if (!cancel && GetLastError() != ERROR_NO_MORE_FILES) ++skipped;
            FindClose(h);
            if (!exe || !data) continue;
            wstring rel = dir == root ? baseName(dir) : dir.substr(join(root, L"").size());
            wstring label = baseName(dir);
            if ((equalPath(label, L"Telegram") || equalPath(label, L"Telegram Desktop")) &&
                rel.find(L'\\') != wstring::npos)
                label = baseName(rel.substr(0, rel.find_last_of(L'\\')));
            items.push_back({dir, rel, label.empty() ? dir : label});
        }
        std::sort(items.begin(), items.end(), [](const Profile &a, const Profile &b) {
            return CompareStringOrdinal(a.relative.c_str(), -1, b.relative.c_str(), -1, TRUE) ==
                   CSTR_LESS_THAN;
        });
        done = true;
    }
};
