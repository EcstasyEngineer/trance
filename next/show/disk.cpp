#include "show/disk.h"

#include <windows.h>

#include <algorithm>

namespace show {

using std::string;
using std::string_view;
using std::wstring;

bool not_there(Error e) { return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND || e == ERROR_DIRECTORY; }

string in_words(Error e) {
    if (not_there(e)) return "it is not there";
    if (e == ERROR_ACCESS_DENIED || e == ERROR_PRIVILEGE_NOT_HELD || e == ERROR_WRITE_PROTECT) return "Windows does not allow it";
    if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION) return "another program is using it";
    if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) return "the disk is full";
    return "error " + std::to_string(e);
}

wstring wide_path(string_view path) {
    const auto to_wide = [&](wchar_t* out, int room) { return MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), out, room); };
    wstring w(static_cast<std::size_t>(to_wide(nullptr, 0)), L'\0');
    to_wide(w.data(), static_cast<int>(w.size()));
    std::replace(w.begin(), w.end(), L'/', L'\\');
    // Windows takes paths up to 260 as they are, less 12 for a file in a folder.
    if (w.size() < 240 || w.starts_with(L"\\\\?\\")) return w;
    const DWORD need = GetFullPathNameW(w.c_str(), 0, nullptr, nullptr);
    wstring whole(need, L'\0');
    whole.resize(GetFullPathNameW(w.c_str(), need, whole.data(), nullptr));
    if (whole.empty()) return w;
    return whole.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + whole.substr(2) : L"\\\\?\\" + whole;
}

bool narrow(std::wstring_view text, string& into) {
    // Most names are plain.
    into.resize(text.size());
    wchar_t any = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        any |= text[i];
        into[i] = static_cast<char>(text[i]);
    }
    if (any < 0x80) return true;
    const int size = static_cast<int>(text.size());
    const int need = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    into.resize(static_cast<std::size_t>(need));
    return need > 0 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, into.data(), need, nullptr, nullptr) == need;
}

namespace {

// Closes itself.
struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (good()) CloseHandle(h);
    }
    bool good() const { return h && h != INVALID_HANDLE_VALUE; }
};

wstring final_path(HANDLE folder) {
    wstring path(GetFinalPathNameByHandleW(folder, nullptr, 0, 0), L'\0');
    if (!path.empty()) path.resize(GetFinalPathNameByHandleW(folder, path.data(), static_cast<DWORD>(path.size()), 0));
    return path;
}

class WindowsWatch final : public Watch {
public:
    explicit WindowsWatch(const string& folder)
        : folder_(CreateFileW(wide_path(folder).c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr)),
          done_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          place_(folder_.good() ? final_path(folder_.h) : L"") {
        if (folder_.good() && done_.good()) ask();
    }
    ~WindowsWatch() override {
        // Windows writes into the buffer until the request ends, so it is seen to end first.
        if (!waiting_) return;
        CancelIoEx(folder_.h, &over_);
        DWORD bytes = 0;
        GetOverlappedResult(folder_.h, &over_, &bytes, TRUE);
    }

    bool good() const { return waiting_; }

    Heard hear(std::vector<Touched>& into) override {
        Heard heard = Heard::Quiet;
        // Asking again can be answered at once. The limit keeps a storm of changes from holding the caller here.
        for (int round = 0; round < 64; ++round) {
            DWORD bytes = 0;
            if (!waiting_) return Heard::Lost;
            if (!GetOverlappedResult(folder_.h, &over_, &bytes, FALSE)) {
                const DWORD why = GetLastError();
                if (why == ERROR_IO_INCOMPLETE) return heard;
                waiting_ = false;
                if (why != ERROR_NOTIFY_ENUM_DIR) return Heard::Lost;
                bytes = 0;
            }
            waiting_ = false;
            if (bytes) {
                read(bytes, into);
                if (heard == Heard::Quiet) heard = Heard::Named;
            } else {
                heard = Heard::TooMuch;
            }
            if (!ask()) return Heard::Lost;
        }
        return heard;
    }

    bool moved_away() const override {
        const wstring now = final_path(folder_.h);
        return now.empty() || now != place_;
    }
    void* event() const override { return done_.h; }

private:
    bool ask() {
        over_ = {};
        over_.hEvent = done_.h;
        constexpr DWORD all = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
                              FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
        return waiting_ = ReadDirectoryChangesW(folder_.h, buffer_, sizeof buffer_, TRUE, all, nullptr, &over_, nullptr) != 0;
    }

    void read(DWORD bytes, std::vector<Touched>& into) {
        std::size_t at = 0;
        constexpr std::size_t head = offsetof(FILE_NOTIFY_INFORMATION, FileName);
        while (at + head <= bytes) {
            const auto* one = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(reinterpret_cast<const char*>(buffer_) + at);
            if (one->FileNameLength > bytes - at - head) return;
            Touched t;
            if (narrow({one->FileName, one->FileNameLength / sizeof(wchar_t)}, t.path)) {
                std::replace(t.path.begin(), t.path.end(), '\\', '/');
                t.edited = one->Action == FILE_ACTION_MODIFIED;
                into.push_back(std::move(t));
            }
            if (!one->NextEntryOffset) return;
            at += one->NextEntryOffset;
        }
    }

    Handle folder_, done_;
    wstring place_;
    OVERLAPPED over_{};
    bool waiting_ = false;
    // The most that a network drive allows.
    std::uint64_t buffer_[8192];
};

class WindowsDisk final : public Disk {
public:
    Error list(const string& folder, std::vector<Found>& into) override {
        // By handle rather than with FindFirstFile, which hands on each name in 600 bytes.
        const Handle dir(CreateFileW(wide_path(folder).c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        if (!dir.good()) return last();
        std::vector<std::uint64_t> buffer(65536 / 8);
        while (GetFileInformationByHandleEx(dir.h, FileFullDirectoryInfo, buffer.data(), 65536)) {
            const char* at = reinterpret_cast<const char*>(buffer.data());
            for (;;) {
                const auto& data = *reinterpret_cast<const FILE_FULL_DIR_INFO*>(at);
                take(data, into);
                if (!data.NextEntryOffset) break;
                at += data.NextEntryOffset;
            }
        }
        const DWORD why = GetLastError();
        // An empty root of a drive has not even `.`.
        return why == ERROR_NO_MORE_FILES || why == ERROR_FILE_NOT_FOUND ? 0 : why;
    }

    bool there(const string& path) override { return GetFileAttributesW(wide_path(path).c_str()) != INVALID_FILE_ATTRIBUTES; }

    bool finished(const string& path) override {
        // To read, sharing everything but writing: refused exactly while a writer has the file.
        const Handle file(CreateFileW(wide_path(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
        return file.good() || GetLastError() != ERROR_SHARING_VIOLATION;
    }

    Error read(const string& path, std::size_t most, string& into) override {
        const Handle file(CreateFileW(wide_path(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (!file.good()) return last();
        LARGE_INTEGER size;
        if (!GetFileSizeEx(file.h, &size)) return last();
        if (static_cast<std::uint64_t>(size.QuadPart) > most) return TOO_LONG;
        into.resize(static_cast<std::size_t>(size.QuadPart));
        DWORD done = 0;
        if (!into.empty() && !ReadFile(file.h, into.data(), static_cast<DWORD>(into.size()), &done, nullptr)) return last();
        into.resize(done);
        return 0;
    }

    Error replace(const string& path, string_view bytes) override {
        // Beside the real one, because only a move within a folder is one step. Never over a file that somebody has there.
        wstring other;
        HANDLE h = INVALID_HANDLE_VALUE;
        for (int n = 0; n < 100 && h == INVALID_HANDLE_VALUE; ++n) {
            other = wide_path(path + (n ? "." + std::to_string(n) : "") + ".tmp");
            h = CreateFileW(other.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) break;
        }
        if (h == INVALID_HANDLE_VALUE) return last();
        DWORD done = 0;
        // On the disk before it gets its name, so that a power cut leaves no empty file either.
        const bool written = WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &done, nullptr) && done == bytes.size() && FlushFileBuffers(h);
        Error why = written ? 0 : last();
        CloseHandle(h);
        if (written && !MoveFileExW(other.c_str(), wide_path(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) why = last();
        if (why) DeleteFileW(other.c_str());
        return why;
    }

    std::unique_ptr<Watch> watch(const string& folder) override {
        auto w = std::make_unique<WindowsWatch>(folder);
        if (!w->good()) return nullptr;
        return w;
    }

private:
    static void take(const FILE_FULL_DIR_INFO& data, std::vector<Found>& into) {
        // A leading dot is `.`, `..`, or how tools hide files on any system.
        if (data.FileAttributes & FILE_ATTRIBUTE_HIDDEN || data.FileName[0] == L'.') return;
        string name;
        // A name that is no valid Unicode could not be opened by the name kept here.
        if (!narrow({data.FileName, data.FileNameLength / sizeof(wchar_t)}, name)) return;
        const bool folder = (data.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        // The tags of links say so, and those of cloud files, which are ordinary files here, do not. The tag is where the size of
        // extended attributes is otherwise.
        const bool link = data.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT && IsReparseTagNameSurrogate(data.EaSize);
        into.push_back({std::move(name), !folder ? What::File : link ? What::Link : What::Folder, static_cast<std::uint64_t>(data.EndOfFile.QuadPart),
                        static_cast<std::uint64_t>(data.LastWriteTime.QuadPart)});
    }
    static Error last() {
        const DWORD e = GetLastError();
        return e ? e : ERROR_GEN_FAILURE;
    }
};

}  // namespace

Disk& windows() {
    static WindowsDisk disk;
    return disk;
}

}  // namespace show
