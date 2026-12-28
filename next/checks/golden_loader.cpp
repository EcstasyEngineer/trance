// The threads, on real files that are made here: blood/themes/loader_tests.blood, and the bank told by a real clock.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <functional>

#include "checks/media_test.h"
#include "core/clock.h"
#include "themes/themes.h"

namespace golden {

namespace {

using namespace themes;
using core::catalog::File;

// A folder of its own, gone at the end.
struct Folder {
    std::wstring wide;
    string path;
    std::vector<std::wstring> files;
    Folder() {
        wchar_t temp[MAX_PATH];
        GetTempPathW(MAX_PATH, temp);
        wide = std::wstring(temp) + L"trance-media-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
        CreateDirectoryW(wide.c_str(), nullptr);
        path.resize(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr)));
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), path.data(), static_cast<int>(path.size()), nullptr, nullptr);
        std::replace(path.begin(), path.end(), '\\', '/');
    }
    ~Folder() {
        for (const auto& f : files) DeleteFileW(f.c_str());
        RemoveDirectoryW(wide.c_str());
    }
    void write(const std::wstring& name, const std::vector<uint8_t>& bytes) {
        files.push_back(wide + L"\\" + name);
        if (FILE* f = _wfopen(files.back().c_str(), L"wb")) {
            std::fwrite(bytes.data(), 1, bytes.size(), f);
            std::fclose(f);
        }
    }
};

core::catalog::Update one_theme(std::vector<File> pictures, std::vector<File> clips = {}) {
    core::catalog::Update u;
    u.themes = {std::make_shared<core::catalog::Theme>(core::catalog::Theme{1, "one", 1, std::move(pictures), std::move(clips), {}, {}})};
    return u;
}
File file(uint32_t id, const string& path) { return {id, 1, 1, path}; }

constexpr Memory SMALL{100 * MB, 16 * MB, 128 * MB};

// Turns until `enough`, for some seconds at most.
bool play(Loader& l, themes::Bank& b, const std::function<bool()>& enough) {
    const uint64_t start = core::now_ns();
    for (uint64_t last = start; last < start + 20'000'000'000;) {
        const uint64_t now = core::now_ns();
        b.update(now - last);
        last = now;
        l.turn(b);
        while (b.piece(1 << 20)) {}
        std::vector<uint64_t> gone;
        b.drops({}, gone);
        if (enough()) return true;
        l.wait(2);
    }
    return false;
}

void check(const string& folder) {
    const auto picture = [](uint32_t w, uint32_t h) { return media::png(w, h, std::vector<uint8_t>(size_t{w} * h * 4, 200)); };
    // Two frames of 2 by 1, a tenth of a second each.
    const auto gif = unhex("47494638396102000100810000000000ffffff00000000000021ff0b4e45545343415045322e30030100000021f904000a0000002c0000000002"
                           "00010000080500010008080021f904010a0001002c000000000200010081ffffff0000000000000000000805000100080800003b");
    const string films = all_of(folder + "/../checks/media/films.txt");
    const auto film = [&](const char* name) {
        const size_t at = films.find(name) + std::strlen(name);
        return unhex(string_view(films).substr(at, films.find('\n', at) - at));
    };
    {
        Folder dir;
        dir.write(L"a.png", picture(1000, 1500));
        const string text = "not a picture at all, whatever its name says";
        dir.write(L"b.png", {text.begin(), text.end()});
        dir.write(L"\u00e9.gif", gif);
        themes::Bank b({dir.path, 800, 600, SMALL, "", 1});
        const auto l = Loader::start(SMALL);
        b.apply(one_theme({file(1, "a.png"), file(2, "b.png"), file(3, "gone.png")}, {file(4, "\xc3\xa9.gif")}));
        const bool there = play(*l, b, [&] { return b.image(false).height > 1 && b.notes().size() == 2; });
        const Picture p = b.image(false);
        // Fitted to 800 by 600, and as much larger as the zoom asks for.
        holds("files are read, decoded and shown", there && p.height > 600 && p.height < 900 && p.width == (p.height * 2 + 1) / 3);
        for (const auto& n : b.notes()) holds("what is wrong is told: " + n.file + " " + n.text, (n.file == "b.png" && n.text.starts_with("is not a JPEG")) || (n.file == "gone.png" && n.text.starts_with("cannot be opened")));
        holds("a GIF plays", play(*l, b, [&] { return b.change_film(false), b.frame({}, false, true).width == 2; }));
        l->close(b);
    }
    {
        Folder dir;
        dir.write(L"1.webm", film("\nVP8|"));
        dir.write(L"2.webm", film("\nVP9|"));
        dir.write(L"3.webm", film("\nALPHA|"));
        dir.write(L"4.webm", {1, 2, 3});
        themes::Bank b({dir.path, 800, 600, SMALL, "", 1});
        const auto l = Loader::start(SMALL);
        b.apply(one_theme({}, {file(1, "1.webm"), file(2, "2.webm"), file(3, "3.webm"), file(4, "4.webm")}));
        uint32_t seen = 0;
        int turns = 0;
        const bool all = play(*l, b, [&] {
            if (++turns % 20 == 0) b.change_film(false);
            const Picture p = b.frame({}, false, true);
            seen |= p.width == 18 ? 1 : p.width == 17 ? 2 : 0;
            b.tick();
            return seen == 3 && b.notes().size() == 1;
        });
        holds("films play, and one that is none is told of", all && b.notes()[0].file == "4.webm" && b.notes()[0].text == "is not a WebM file");
        l->close(b);
    }
    {
        Folder dir;
        const auto bytes = picture(3000, 2000);
        std::vector<File> files;
        for (uint32_t i = 0; i < 8; ++i) dir.write(std::to_wstring(i) + L".png", bytes), files.push_back(file(i + 1, number(i) + ".png"));
        uint64_t longest = 0;
        for (int turn = 0; turn < 20; ++turn) {
            themes::Bank b({dir.path, 800, 600, SMALL, "", 1});
            const auto l = Loader::start(SMALL);
            b.apply(one_theme(files));
            for (int i = 0; i < turn; ++i) b.update(1'000'000), l->turn(b), l->wait(3);
            const uint64_t start = core::now_ns();
            l->close(b, turn % 2 ? 0 : 300);
            longest = std::max(longest, core::now_ns() - start);
        }
        holds("threads that have work close at once, over and over", longest < 2'000'000'000);
    }
    {
        // More messages than a ring holds: they wait, and keep their order.
        themes::Bank b({"Z:/nowhere", 800, 600, SMALL, "", 1});
        const auto l = Loader::start(SMALL);
        std::vector<File> files;
        for (uint32_t i = 0; i < 3000; ++i) files.push_back(file(i + 1, number(i) + ".png"));
        for (int i = 0; i < 2000; ++i) b.apply(one_theme(files));
        holds("more messages than there is room for are not lost", play(*l, b, [&] { return b.note_count() >= 20; }));
        l->close(b);
    }
    hurry();
    // The graphics driver's own thread is in this process too.
    holds("the frame loop and the program with it go before others that keep the processors busy", GetPriorityClass(GetCurrentProcess()) == ABOVE_NORMAL_PRIORITY_CLASS);
    holds("there is a font", !system_font().empty() && ram() > (uint64_t{1} << 30));
}

const Part part("loader", check);

}  // namespace

}  // namespace golden
