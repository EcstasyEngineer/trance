#include "tist/files.h"

#include <windows.h>

#include <algorithm>

#include "tist/text.h"
#include "wire/wire.h"

namespace tist {

namespace {

using wire::narrow;
using wire::wide;

string words_of(DWORD code) {
    switch (code) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_NAME:
        case ERROR_BAD_PATHNAME:
        case ERROR_BAD_NETPATH:
        case ERROR_BAD_NET_NAME: return "No such file or directory";
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION: return "Permission denied";
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS: return "File exists";
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL: return "No space left on device";
        case ERROR_FILENAME_EXCED_RANGE: return "File name too long";
        default: return "Windows gave error " + std::to_string(code);
    }
}

DWORD attributes(const string& path) { return GetFileAttributesW(wide(path).c_str()); }

struct File {
    HANDLE at;
    ~File() {
        if (at != INVALID_HANDLE_VALUE) CloseHandle(at);
    }
};

bool write_with(const string& path, string_view bytes, DWORD how, string& why) {
    const File file{CreateFileW(wide(path).c_str(), GENERIC_WRITE | DELETE, 0, nullptr, how, 0, nullptr)};
    if (file.at == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError(), is = attributes(path);
        why = is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY) ? "Is a directory" : words_of(code);
        return false;
    }
    while (!bytes.empty()) {
        DWORD sent = 0;
        if (!WriteFile(file.at, bytes.data(), static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 1u << 30)), &sent, nullptr) || sent == 0) {
            why = words_of(GetLastError());
            // Half a file is worse than none.
            FILE_DISPOSITION_INFO gone{TRUE};
            SetFileInformationByHandle(file.at, FileDispositionInfo, &gone, sizeof gone);
            return false;
        }
        bytes.remove_prefix(sent);
    }
    return true;
}

void make_folders(const string& path) {
    if (path.size() < 3 || attributes(path) != INVALID_FILE_ATTRIBUTES) return;
    make_folders(folder_of_path(path));
    CreateDirectoryW(wide(path).c_str(), nullptr);
}

}  // namespace

string whole_path(string_view path) {
    // PowerShell completes a folder as 'C:\my shows\', and then hands over a quote in place of its last backslash.
    string clean(path);
    std::erase(clean, '"');
    std::wstring full(32768, 0);
    const DWORD n = GetFullPathNameW(wide(clean).c_str(), 32768, full.data(), nullptr);
    if (n == 0 || n >= 32768) return clean;
    full.resize(n);
    return narrow(full);
}

string folder_of_path(string_view path) {
    const std::size_t slash = path.find_last_of("\\/");
    if (slash == path.npos) return ".";
    // The root of a drive keeps its slash.
    return string(path.substr(0, slash == 2 && path[1] == ':' ? 3 : slash));
}

bool exists(const string& path) { return attributes(path) != INVALID_FILE_ATTRIBUTES; }

bool may_exist(const string& path) {
    if (exists(path)) return true;
    return words_of(GetLastError()) != "No such file or directory";
}

std::optional<string> read_file(const string& path, string& why, std::size_t most) {
    const File file{CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.at == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError(), is = attributes(path);
        why = is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY) ? "Is a directory" : words_of(code);
        return {};
    }
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file.at, &size) && static_cast<std::uint64_t>(size.QuadPart) > most) {
        why = "File too large";
        return {};
    }
    string all;
    for (;;) {
        const std::size_t at = all.size();
        const auto want = static_cast<DWORD>(std::max<std::uint64_t>(at < static_cast<std::uint64_t>(size.QuadPart) ? static_cast<std::uint64_t>(size.QuadPart) - at : 0, 4096));
        all.resize(at + want);
        DWORD got = 0;
        if (!ReadFile(file.at, all.data() + at, want, &got, nullptr)) {
            why = words_of(GetLastError());
            return {};
        }
        all.resize(at + got);
        if (got == 0) return all;
        if (all.size() > most) {
            why = "File too large";
            return {};
        }
    }
}

bool write_file(const string& path, string_view bytes, string& why) { return write_with(path, bytes, CREATE_ALWAYS, why); }

bool write_new(const string& path, string_view bytes, string& why) {
    make_folders(folder_of_path(path));
    return write_with(path, bytes, CREATE_NEW, why);
}

void remove_file(const string& path) { DeleteFileW(wide(path).c_str()); }

std::vector<Entry> list_folder(const string& path) {
    std::vector<Entry> all;
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileW((wide(path) + L"\\*").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) return all;
    do {
        const string name = narrow(found.cFileName);
        if (name == "." || name == ".." || (found.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) continue;
        all.push_back({name, (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (FindNextFileW(search, &found));
    FindClose(search);
    std::sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    return all;
}

string text_of(string_view bytes) {
    if (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")) {
        const std::size_t low = bytes[0] == '\xFF' ? 0 : 1;
        std::wstring units;
        for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
            const auto unit = static_cast<wchar_t>(static_cast<unsigned char>(bytes[i + low]) | static_cast<unsigned char>(bytes[i + 1 - low]) << 8);
            if (unit != 0) units += unit;
        }
        return narrow(units);
    }
    if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
    const int n = static_cast<int>(bytes.size());
    if (n == 0 || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), n, nullptr, 0) > 0) return string(bytes);
    std::wstring western(bytes.size(), 0);
    western.resize(static_cast<std::size_t>(MultiByteToWideChar(1252, 0, bytes.data(), n, western.data(), n)));
    return narrow(western);
}

string read_text(const string& path) {
    string why;
    const auto bytes = read_file(path, why);
    if (!bytes) fail("cannot read " + path + ": " + why);
    return text_of(*bytes);
}

bool write_out(string_view text) {
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    while (!text.empty()) {
        DWORD sent = 0;
        // A console takes only so much at once.
        if (!WriteFile(out, text.data(), static_cast<DWORD>(std::min<std::size_t>(text.size(), 32768)), &sent, nullptr) || sent == 0) return false;
        text.remove_prefix(sent);
    }
    return true;
}
void say(string_view text) { write_out(text); }
void complain(string_view text) {
    const string line = string(text) + "\n";
    DWORD sent;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), line.data(), static_cast<DWORD>(line.size()), &sent, nullptr);
}

bool read_in(string& to) {
    const std::size_t at = to.size();
    to.resize(at + 65536);
    DWORD got = 0;
    const bool good = ReadFile(GetStdHandle(STD_INPUT_HANDLE), to.data() + at, 65536, &got, nullptr);
    to.resize(at + (good ? got : 0));
    return good && got > 0;
}

Utf8::Utf8() {
    DWORD mode;
    // Names and paths can hold any letter, and a console otherwise shows bytes in an old code page.
    if (GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode)) page_ = GetConsoleOutputCP();
    if (page_) SetConsoleOutputCP(CP_UTF8);
}
Utf8::~Utf8() {
    if (page_) SetConsoleOutputCP(page_);
}

void close_own_console() {
    DWORD ids[4];
    if (GetConsoleProcessList(ids, 4) == 1) FreeConsole();
}

std::optional<string> read_line(string_view prompt, const std::function<Strings(const string&)>& help_with) {
    constexpr DWORD LONGEST = 8191;
    if (!write_out(prompt)) return {};
    std::wstring text(LONGEST + 1, 0);
    ULONG kept = 0;
    for (;;) {
        CONSOLE_READCONSOLE_CONTROL control{sizeof control, kept, 1u << L'\t', 0};
        DWORD read = 0;
        if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), text.data(), LONGEST, &read, &control) || read == 0) return {};
        const std::wstring_view typed(text.data(), read);
        const std::size_t tab = typed.find(L'\t');
        string so_far = narrow(typed.substr(0, tab));
        if (tab == typed.npos) {
            // Control+Z is how a console says it has ended.
            if (so_far.starts_with('\x1A')) return {};
            return string(trimmed(so_far));
        }
        const Strings ways = help_with(so_far);
        const string more = common(ways);
        if (ways.size() > 1 && more.size() <= so_far.size()) {
            string all = "\n";
            for (const string& way : ways) all += "  " + way + "\n";
            say(all + string(prompt) + so_far);
        }
        if (more.size() > so_far.size()) {
            say(string_view(more).substr(so_far.size()));
            so_far += more.substr(so_far.size());
        }
        const std::wstring units = wide(so_far);
        kept = static_cast<ULONG>(std::min<std::size_t>(units.size(), LONGEST));
        std::copy_n(units.begin(), kept, text.begin());
    }
}

}  // namespace tist
