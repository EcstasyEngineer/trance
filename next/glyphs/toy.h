// For tests: a TrueType font of 1000 units to the em. A space, a square `A`, a round `B`, a `C` that is `A` moved 100 to the right, and a pair
// that pulls `AB` together by 100.
#pragma once

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

namespace glyphs::toy {

using Data = std::vector<std::uint8_t>;

inline void put(Data& d, std::initializer_list<int> words) {
    for (const int v : words) d.insert(d.end(), {static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v)});
}

inline Data font() {
    Data square, round, moved, glyf, loca, head(54), hhea(36), maxp(6), hmtx, cmap, kern;
    put(square, {1, 100, 0, 600, 700, 3, 0});
    square.insert(square.end(), {1, 1, 1, 1});
    put(square, {100, 0, 500, 0, 0, 700, 0, 0xFD44});
    put(round, {1, 0, 0, 1000, 1000, 3, 0});
    round.insert(round.end(), {0, 0, 0, 0});
    put(round, {0, 1000, 0, 0xFC18, 0, 0, 1000, 0});
    put(moved, {0xFFFF, 200, 0, 700, 700, 3, 2, 100, 0});
    put(loca, {0});
    for (const Data& shape : {square, Data{}, square, round, moved}) {
        glyf.insert(glyf.end(), shape.begin(), shape.end());
        put(loca, {static_cast<int>(glyf.size() / 2)});
    }
    const auto set = [](Data& d, std::size_t at, int v) {
        d[at] = static_cast<std::uint8_t>(v >> 8);
        d[at + 1] = static_cast<std::uint8_t>(v);
    };
    set(head, 18, 1000);
    set(hhea, 4, 800);
    set(hhea, 6, 0xFF38);
    set(hhea, 34, 5);
    set(maxp, 4, 5);
    put(hmtx, {700, 100, 250, 0, 700, 100, 1000, 0, 800, 200});
    put(cmap, {0, 1, 3, 1, 0, 12, 4, 40, 0, 6, 0, 0, 0, 32, 67, 0xFFFF, 0, 32, 65, 0xFFFF, 0xFFE1, 0xFFC1, 1, 0, 0, 0});
    put(kern, {0, 1, 0, 20, 1, 1, 0, 0, 0, 2, 3, 0xFF9C});

    struct Table {
        const char* tag;
        const Data* data;
    };
    const Table tables[] = {{"cmap", &cmap}, {"glyf", &glyf}, {"head", &head}, {"hhea", &hhea}, {"hmtx", &hmtx}, {"kern", &kern}, {"loca", &loca}, {"maxp", &maxp}};
    Data out, body;
    put(out, {1, 0, 8, 0, 0, 0});
    for (const Table& t : tables) {
        out.insert(out.end(), t.tag, t.tag + 4);
        const int at = static_cast<int>(12 + 8 * 16 + body.size());
        put(out, {0, 0, at >> 16, at, 0, static_cast<int>(t.data->size())});
        body.insert(body.end(), t.data->begin(), t.data->end());
    }
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

// Writes a file into a new folder of Windows' own for such things and gives the folder's path, with forward slashes.
inline std::string folder_with(std::initializer_list<const char*> names, const Data& data) {
    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    static int count = 0;
    const std::string folder = std::string(temp) + "trance-toy-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++count);
    CreateDirectoryA(folder.c_str(), nullptr);
    for (const char* name : names) {
        std::FILE* const f = std::fopen((folder + "/" + name).c_str(), "wb");
        if (!f) continue;
        std::fwrite(data.data(), 1, data.size(), f);
        std::fclose(f);
    }
    return folder;
}
inline void remove(const std::string& folder, std::initializer_list<const char*> names) {
    for (const char* name : names) DeleteFileA((folder + "/" + name).c_str());
    RemoveDirectoryA(folder.c_str());
}

}  // namespace glyphs::toy
