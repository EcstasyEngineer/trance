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

string text_of(string_view bytes) { return show::text_of(bytes).value_or(string()); }

string joined(const string& folder, string_view name) {
    const bool cut = folder.ends_with('/') || folder.ends_with('\\');
    return folder + (cut ? "" : "/") + string(name);
}

string pattern_path(const string& show, string_view name) { return joined(show, name) + ".pattern"; }

// `path` with the file's name as it is on disk, where it may be `Drift.PATTERN`, and when it was last written. 0 is not known.
std::pair<string, std::uint64_t> on_disk(show::Disk& disk, const string& path) {
    const size_t cut = path.find_last_of("/\\");
    std::pair<string, std::uint64_t> found{path, 0};
    if (cut == string::npos) return found;
    const string_view name = string_view(path).substr(cut + 1);
    std::vector<show::Found> all;
    disk.list(path.substr(0, cut), all);
    for (const show::Found& e : all) {
        if (e.name == name) return {path, e.time};
        if (show::same_name(e.name, name)) found = {path.substr(0, cut + 1) + e.name, e.time};
    }
    return found;
}

show::Error files_in(show::Disk& disk, const string& folder, std::vector<File>& out) {
    out.clear();
    std::vector<show::Found> all;
    const show::Error e = disk.list(folder, all);
    for (show::Found& entry : all) {
        const show::Kind kind = show::kind_of(entry.name);
        if (entry.what == show::What::File && kind < show::Kind::Pattern) out.push_back({std::move(entry.name), kind});
    }
    std::sort(out.begin(), out.end(), [](const File& a, const File& b) { return a.name < b.name; });
    return e;
}

void read_files(Model& m, show::Disk& disk) {
    // The folder of a player on another computer is not here.
    if (m.away || m.theme.empty()) return;
    m.files_trouble.clear();
    if (const show::Error e = files_in(disk, folder_of(m.now.folder, m.theme), m.files); e != 0) m.files_trouble = "The folder cannot be read: " + show::in_words(e) + ".";
}

// From its file, or if it has none that can be reached, from the player, which knows them all.
void read_pattern(Model& m, Draft& d, show::Disk& disk) {
    d.readable = false;
    d.builtin = false;
    d.trouble.clear();
    if (m.away) {
        m.asks.push_back({.kind = Ask::Kind::Read, .text = d.name});
        return;
    }
    const auto [path, stamp] = on_disk(disk, pattern_path(d.home, d.name));
    string bytes;
    const show::Error e = disk.read(path, MAX_PATTERN, bytes);
    if (show::not_there(e)) {
        m.asks.push_back({.kind = Ask::Kind::Read, .text = d.name});
        return;
    }
    if (e != 0) {
        d.trouble = "The file cannot be read: " + show::in_words(e) + ".";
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

void write_pattern(const Model& m, Draft& d, show::Disk& disk) {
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
    const show::Error e = disk.read(path, MAX_PATTERN, there);
    if (!show::not_there(e) && !d.moved && (d.fresh || d.builtin || e != 0 || plain_lines(text_of(there)) != d.saved)) {
        d.moved = true;
        return;
    }
    if (const show::Error why = disk.replace(path, text); why != 0) {
        d.trouble = "Not saved: " + show::in_words(why) + ".";
        return;
    }
    d.saved = d.sheet.text;
    d.stamp = on_disk(disk, path).second;
    d.fresh = d.builtin = d.moved = false;
    d.leaving = Exit::None;
    d.trouble.clear();
}

}  // namespace

Still read_still(std::span<const std::uint8_t> bytes, std::uint32_t side) {
    Still out;
    out.why = "It is damaged, or no picture that trance knows.";
    const HRESULT began = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        ui::Com<IWICImagingFactory> wic;
        ui::Com<IWICStream> stream;
        ui::Com<IWICBitmapDecoder> decoder;
        ui::Com<IWICBitmapFrameDecode> frame;
        ui::Com<IWICFormatConverter> rgba;
        ui::Com<IWICBitmapScaler> shrunk;
        UINT w = 0, h = 0;
        if (!bytes.empty() && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.out()))) && SUCCEEDED(wic->CreateStream(stream.out())) &&
            SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))) &&
            SUCCEEDED(wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.out())) && SUCCEEDED(decoder->GetFrame(0, frame.out())) && SUCCEEDED(frame->GetSize(&w, &h)) &&
            w > 0 && h > 0 && w <= 32768 && h <= 32768 && SUCCEEDED(wic->CreateFormatConverter(rgba.out())) && SUCCEEDED(wic->CreateBitmapScaler(shrunk.out()))) {
            const double scale = std::min(1.0, static_cast<double>(side) / std::max(w, h));
            const UINT tw = std::max(static_cast<UINT>(std::lround(w * scale)), 1u), th = std::max(static_cast<UINT>(std::lround(h * scale)), 1u);
            if (SUCCEEDED(shrunk->Initialize(frame.get(), tw, th, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(rgba->Initialize(shrunk.get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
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
Preview preview_of(show::Disk& disk, Reads read, const string& folder, const string& name) {
    Preview p{.name = name};
    const show::Kind kind = show::kind_of(name);
    // It comes from a `Reel`.
    if (kind == show::Kind::Clip) return p;
    if (kind == show::Kind::Font) p.note = "A font.";
    if (!p.note.empty() || kind >= show::Kind::Pattern) return p;
    string bytes;
    if (const show::Error e = disk.read(joined(folder, name), MAX_FILE, bytes); e != 0) {
        p.note = "It cannot be read: " + show::in_words(e) + ".";
        return p;
    }
    if (kind == show::Kind::Words) {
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
    p.still = read({reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()}, PREVIEW_PX);
    p.note = p.still.why;
    return p;
}

void roll(Model& m, Still still) {
    if (!m.preview || m.clip.empty()) return;
    m.preview->note = still.why;
    m.preview->still = std::move(still);
    m.preview->rev = ++m.revs;
}

bool do_chores(Model& m, show::Disk& disk, Reads read) {
    if (m.chores.empty()) return false;
    for (const Chore& chore : std::exchange(m.chores, {})) {
        switch (chore.kind) {
            case Chore::Kind::Files: read_files(m, disk); break;
            case Chore::Kind::Peek:
                m.preview = preview_of(disk, read, folder_of(m.now.folder, m.theme), chore.file);
                m.preview->rev = ++m.revs;
                if (show::kind_of(chore.file) == show::Kind::Clip) m.clip = joined(folder_of(m.now.folder, m.theme), chore.file);
                break;
            case Chore::Kind::ReadPattern:
                if (m.draft) read_pattern(m, *m.draft, disk);
                break;
            case Chore::Kind::WritePattern:
                if (m.away || !m.draft) break;
                write_pattern(m, *m.draft, disk);
                m.fresh = true;
                break;
        }
    }
    return true;
}

bool follow_disk(Model& m, show::Disk& disk) {
    if (!m.gone.empty() || m.away) return false;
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
