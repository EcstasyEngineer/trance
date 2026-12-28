// What the tests of this part share.
#pragma once

#include <algorithm>
#include <map>

#include "json/check.h"
#include "tist/commands.h"
#include "tist/files.h"
#include "wire/wire.h"

inline bool has(std::string_view text, std::string_view part) { return text.find(part) != text.npos; }

// A folder for one test, which goes with everything in it.
struct Folder {
    std::string path;
    Folder() {
        static int count = 0;
        wchar_t temp[400];
        GetTempPathW(400, temp);
        path = wire::narrow(temp) + "trance-tist-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++count);
        CreateDirectoryW(wire::wide(path).c_str(), nullptr);
    }
    ~Folder() { empty(path); }
    Folder(const Folder&) = delete;

    void put(const std::string& name, std::string_view text) const {
        std::string why;
        std::string whole = path + "\\" + name;
        std::replace(whole.begin(), whole.end(), '/', '\\');
        tist::remove_file(whole);
        CHECK(tist::write_new(whole, text, why));
    }
    std::string get(const std::string& name) const {
        std::string why;
        return tist::read_file(path + "\\" + name, why).value_or("(" + why + ")");
    }

private:
    static void empty(const std::string& at) {
        for (const tist::Entry& e : tist::list_folder(at)) {
            if (e.folder) empty(at + "\\" + e.name);
            tist::remove_file(at + "\\" + e.name);
        }
        RemoveDirectoryW(wire::wide(at).c_str());
    }
};

inline constexpr std::string_view SEA = "pattern drift for 8s {\n  input depth 0..0.9 = 0.4\n  input stay 0.1s..2s = 0.5s\n  every stay { image zoom 0 -> depth }\n}\n";

// A small show.
inline void furnish(const Folder& f) {
    f.put("show.json", "{ \"fps\": 100, \"patterns\": { \"drift\": { \"only\": true } } }");
    f.put("drift.pattern", SEA);
    f.put("coast/a.png", "GIF89a");
    f.put("coast/night 2.5/b.png", "GIF89a");
}

// Numbers of real players are multiples of four. These are not.
inline std::uint32_t door(std::uint32_t k) { return GetCurrentProcessId() * 64 + k * 4 + 1; }
