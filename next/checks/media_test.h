// What the tests of pictures, films and the bank share.
#pragma once

#include <cstring>

#include "checks/golden.h"
#include "media/media.h"

namespace golden {

// One thing that has to be so.
inline void holds(const string& what, bool so) { compare(what, so ? "yes" : "no", "yes"); }

inline std::vector<std::uint8_t> unhex(string_view text) {
    std::vector<std::uint8_t> out;
    int half = -1;
    for (const char c : text) {
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) continue;
        if (half < 0) half = v;
        else out.push_back(static_cast<std::uint8_t>(half << 4 | v)), half = -1;
    }
    return out;
}

struct Sample {
    string name;
    std::uint32_t width, height;
    string crc;
    std::vector<std::uint8_t> file;
};
std::vector<Sample> samples(const string& folder);

}  // namespace golden
