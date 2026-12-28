// What the menus read from the show's folder themselves: which files a theme has, a picture, a pattern's text.
#include <Windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>

#include "menu/model.h"

namespace menu {

using std::string;
using std::string_view;

namespace {

DiskError error_of(DWORD e) {
    switch (e) {
        case ERROR_SUCCESS: return DiskError::None;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_NAME:
        case ERROR_BAD_NETPATH: return DiskError::NotFound;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
        case ERROR_WRITE_PROTECT: return DiskError::Denied;
        default: return DiskError::Other;
    }
}

struct Handle {
    HANDLE h;
    ~Handle() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
};

struct RealDisk : Disk {
    DiskError list(const string& folder, std::vector<Entry>& out) override {
        out.clear();
        WIN32_FIND_DATAW d;
        const HANDLE all = FindFirstFileExW((wide(folder) + L"\\*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (all == INVALID_HANDLE_VALUE) return error_of(GetLastError());
        do {
            const std::wstring_view name = d.cFileName;
            if (name != L"." && name != L"..")
                out.push_back({narrow(name), (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, std::uint64_t{d.ftLastWriteTime.dwHighDateTime} << 32 | d.ftLastWriteTime.dwLowDateTime});
        } while (FindNextFileW(all, &d));
        FindClose(all);
        return DiskError::None;
    }

    DiskError read(const string& path, std::uint64_t most, string& out) override {
        out.clear();
        const Handle file{CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
        if (!file) return error_of(GetLastError());
        LARGE_INTEGER size;
        if (!GetFileSizeEx(file.h, &size)) return error_of(GetLastError());
        if (static_cast<std::uint64_t>(size.QuadPart) > most) return DiskError::TooLarge;
        out.resize(static_cast<size_t>(size.QuadPart));
        size_t at = 0;
        while (at < out.size()) {
            DWORD n = 0;
            if (!ReadFile(file.h, out.data() + at, static_cast<DWORD>(std::min<size_t>(out.size() - at, 1 << 24)), &n, nullptr)) return error_of(GetLastError());
            if (n == 0) break;
            at += n;
        }
        out.resize(at);
        return DiskError::None;
    }

    DiskError replace(const string& path, string_view bytes) override {
        const std::wstring to = wide(path);
        // The folder of a new name such as `coast/tide`.
        for (size_t at = to.find_first_of(L"/\\", 3); at != std::wstring::npos; at = to.find_first_of(L"/\\", at + 1)) CreateDirectoryW(to.substr(0, at).c_str(), nullptr);
        // A name nobody has yet, so that nothing of anybody else's is written over.
        std::wstring part;
        HANDLE h = INVALID_HANDLE_VALUE;
        for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; ++i) {
            part = to + L"." + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(i) + L".tmp";
            h = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) return error_of(GetLastError());
        }
        if (h == INVALID_HANDLE_VALUE) return DiskError::Other;
        DWORD n = 0;
        bool ok = WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr) && n == bytes.size() && FlushFileBuffers(h);
        DWORD why = ok ? ERROR_SUCCESS : GetLastError();
        CloseHandle(h);
        if (ok && !MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            why = GetLastError();
            ok = false;
        }
        if (!ok) DeleteFileW(part.c_str());
        return ok ? DiskError::None : why == ERROR_SUCCESS ? DiskError::Other : error_of(why);
    }
};

string_view io_words(DiskError e) {
    switch (e) {
        case DiskError::NotFound: return "it is not there any more";
        case DiskError::Denied: return "Windows does not allow it";
        case DiskError::TooLarge: return "it is too large";
        default: return "the disk gave an error";
    }
}

string joined(const string& folder, string_view name) {
    const bool cut = folder.ends_with('/') || folder.ends_with('\\');
    return folder + (cut ? "" : "/") + string(name);
}

string pattern_path(const string& show, string_view name) { return joined(show, name) + ".pattern"; }

// `path` with the file's name as it is on disk, where it may be `Drift.PATTERN`, and when it was last written. 0 is not known.
std::pair<string, std::uint64_t> on_disk(Disk& disk, const string& path) {
    const size_t cut = path.find_last_of("/\\");
    std::pair<string, std::uint64_t> found{path, 0};
    if (cut == string::npos) return found;
    const string_view name = string_view(path).substr(cut + 1);
    std::vector<Disk::Entry> all;
    disk.list(path.substr(0, cut), all);
    for (const Disk::Entry& e : all) {
        if (e.name == name) return {path, e.time};
        if (same_letters(e.name, name)) found = {path.substr(0, cut + 1) + e.name, e.time};
    }
    return found;
}

DiskError files_in(Disk& disk, const string& folder, std::vector<File>& out) {
    out.clear();
    std::vector<Disk::Entry> all;
    const DiskError e = disk.list(folder, all);
    for (Disk::Entry& entry : all) {
        const Kind kind = kind_of(entry.name);
        if (!entry.folder && kind != Kind::Other && kind != Kind::Pattern) out.push_back({std::move(entry.name), kind});
    }
    std::sort(out.begin(), out.end(), [](const File& a, const File& b) { return a.name < b.name; });
    return e;
}

void read_files(Model& m, Disk& disk) {
    // The folder of a player on another computer is not here.
    if (m.far || m.theme.empty()) return;
    m.files_trouble.clear();
    if (const DiskError e = files_in(disk, folder_of(m.now.folder, m.theme), m.files); e != DiskError::None) m.files_trouble = "The folder cannot be read: " + string(io_words(e)) + ".";
    if (m.files_page * PAGE >= m.files.size()) m.files_page = 0;
}

// From its file, or if it has none that can be reached, from the player, which knows them all.
void read_pattern(Model& m, Draft& d, Disk& disk) {
    d.readable = false;
    d.builtin = false;
    d.trouble.clear();
    if (m.far) {
        m.asks.push_back({.kind = Ask::Kind::Read, .text = d.name});
        return;
    }
    const auto [path, stamp] = on_disk(disk, pattern_path(d.home, d.name));
    string bytes;
    const DiskError e = disk.read(path, MAX_PATTERN, bytes);
    if (e == DiskError::NotFound) {
        m.asks.push_back({.kind = Ask::Kind::Read, .text = d.name});
        return;
    }
    if (e != DiskError::None) {
        d.trouble = "The file cannot be read: " + string(io_words(e)) + ".";
        return;
    }
    const string text = text_of(bytes);
    d.readable = true;
    d.crlf = text.find("\r\n") != string::npos;
    d.stamp = stamp;
    const size_t caret = d.sheet.caret.at, top = d.sheet.top;
    d.sheet = sheet_of(text);
    d.saved = d.sheet.text;
    d.fault = fault_in(d.saved);
    // Read again after a change from outside: stay near where the person was.
    if (caret <= d.saved.size() && boundary(d.saved, caret)) {
        d.sheet.place(caret, false);
        d.sheet.top = std::min(top, line_count(d.saved) - 1);
    }
}

void write_pattern(const Model& m, Draft& d, Disk& disk) {
    if (!d.readable) return;
    if (d.fresh) {
        d.name = trim(d.name);
        d.trouble = name_problem(d.name, d.home == m.now.folder ? patterns_of(m) : std::vector<string>{});
        if (!d.trouble.empty()) return;
    }
    const string path = on_disk(disk, pattern_path(d.home, d.name)).first;
    string text;
    if (d.crlf) {
        for (const char c : d.sheet.text) {
            if (c == '\n') text += '\r';
            text += c;
        }
    } else {
        text = d.sheet.text;
    }
    if (text.size() > MAX_PATTERN) {
        d.trouble = "Not saved: it is over 1 MB, which is more than trance reads.";
        return;
    }
    // A file that appeared, or changed behind our back, is replaced only on a second press. One that cannot be read may hold anything.
    string there;
    const DiskError e = disk.read(path, MAX_PATTERN, there);
    if (e != DiskError::NotFound && !d.moved && (d.fresh || d.builtin || e != DiskError::None || plain_lines(text_of(there)) != d.saved)) {
        d.moved = true;
        return;
    }
    if (const DiskError why = disk.replace(path, text); why != DiskError::None) {
        d.trouble = "Not saved: " + string(io_words(why)) + ".";
        return;
    }
    d.saved = d.sheet.text;
    d.stamp = on_disk(disk, path).second;
    d.fresh = d.builtin = d.moved = false;
    d.leaving = Exit::None;
    d.trouble.clear();
}

}  // namespace

std::unique_ptr<Disk> real_disk() { return std::make_unique<RealDisk>(); }

Still Disk::still(std::span<const std::uint8_t> bytes, std::uint32_t side) {
    Still out;
    out.why = "It is damaged, or no picture that trance knows.";
    const HRESULT began = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        ui::Com<IWICImagingFactory> wic;
        ui::Com<IWICStream> stream;
        ui::Com<IWICBitmapDecoder> decoder;
        ui::Com<IWICBitmapFrameDecode> frame;
        ui::Com<IWICFormatConverter> rgba;
        ui::Com<IWICBitmapScaler> small;
        UINT w = 0, h = 0;
        if (!bytes.empty() && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.out()))) && SUCCEEDED(wic->CreateStream(stream.out())) &&
            SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))) &&
            SUCCEEDED(wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.out())) && SUCCEEDED(decoder->GetFrame(0, frame.out())) && SUCCEEDED(frame->GetSize(&w, &h)) &&
            w > 0 && h > 0 && w <= 32768 && h <= 32768 && SUCCEEDED(wic->CreateFormatConverter(rgba.out())) && SUCCEEDED(wic->CreateBitmapScaler(small.out()))) {
            const double scale = std::min(1.0, static_cast<double>(side) / std::max(w, h));
            const UINT tw = std::max(static_cast<UINT>(std::lround(w * scale)), 1u), th = std::max(static_cast<UINT>(std::lround(h * scale)), 1u);
            if (SUCCEEDED(small->Initialize(frame.get(), tw, th, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(rgba->Initialize(small.get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                out.rgba.resize(size_t{4} * tw * th);
                if (SUCCEEDED(rgba->CopyPixels(nullptr, tw * 4, static_cast<UINT>(out.rgba.size()), out.rgba.data()))) {
                    out.w = tw;
                    out.h = th;
                    out.why.clear();
                } else {
                    out.rgba.clear();
                }
            }
        }
    }
    if (SUCCEEDED(began)) CoUninitialize();
    return out;
}

// The show's own folder is a theme too, whose name may be empty, `.` or `/`.
string folder_of(const string& show, string_view theme) {
    if (theme.starts_with('/')) theme.remove_prefix(1);
    return theme.empty() || theme == "." ? show : joined(show, theme);
}

// Never fails: what went wrong is what the box says.
Preview preview_of(Disk& disk, const string& folder, const string& name) {
    Preview p{.name = name};
    const Kind kind = kind_of(name);
    if (kind == Kind::Clip && !same_letters(string_view(name).substr(name.size() - 4), ".gif")) p.note = "A film. It has no preview here; it plays in the show.";
    if (kind == Kind::Font) p.note = "A font.";
    if (!p.note.empty() || kind == Kind::Other || kind == Kind::Pattern) return p;
    string bytes;
    if (const DiskError e = disk.read(joined(folder, name), MAX_FILE, bytes); e != DiskError::None) {
        p.note = "It cannot be read: " + string(io_words(e)) + ".";
        return p;
    }
    if (kind == Kind::Words) {
        const string text = plain_lines(text_of(bytes));
        size_t at = 0;
        for (int n = 0; at < text.size(); ++n) {
            if (n == 8) {
                p.lines += "…";
                break;
            }
            const size_t end = line_end(text, at);
            p.lines += text.substr(at, end - at) + "\n";
            at = end + 1;
        }
        return p;
    }
    p.still = disk.still({reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()}, PREVIEW_PX);
    p.note = p.still.why;
    return p;
}

bool do_chores(Model& m, Disk& disk) {
    if (m.chores.empty()) return false;
    for (const Chore& chore : std::exchange(m.chores, {})) {
        switch (chore.kind) {
            case Chore::Kind::Files: read_files(m, disk); break;
            case Chore::Kind::Peek:
                m.preview = preview_of(disk, folder_of(m.now.folder, m.theme), chore.file);
                m.preview->rev = ++m.revs;
                break;
            case Chore::Kind::ReadPattern:
                if (m.draft) read_pattern(m, *m.draft, disk);
                break;
            case Chore::Kind::WritePattern:
                if (m.far || !m.draft) break;
                write_pattern(m, *m.draft, disk);
                m.fresh = true;
                break;
        }
    }
    return true;
}

bool follow_disk(Model& m, Disk& disk) {
    if (!m.gone.empty() || m.far) return false;
    bool changed = false;
    if (m.section == Section::Themes && !m.theme.empty()) {
        std::vector<File> now;
        files_in(disk, folder_of(m.now.folder, m.theme), now);
        if (now != m.files) {
            m.files = std::move(now);
            changed = true;
        }
    }
    if (m.draft && !m.draft->fresh && !m.draft->builtin && m.draft->readable && !m.draft->moved && !m.draft->dirty()) {
        const std::uint64_t stamp = on_disk(disk, pattern_path(m.draft->home, m.draft->name)).second;
        if (stamp != 0 && stamp != m.draft->stamp) {
            read_pattern(m, *m.draft, disk);
            changed = true;
        }
    }
    return changed;
}

}  // namespace menu
