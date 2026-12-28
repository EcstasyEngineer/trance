// trance.exe [--hidden] [FOLDER]: see `trance::run`.
#include <windows.h>

#include "trance/player.h"
#include "trance/real.h"
#include "wire/wire.h"

int wmain(int count, wchar_t** typed) {
    std::vector<std::string> words;
    for (int i = 1; i < count; ++i) words.push_back(wire::narrow(typed[i]));
    return trance::run(words, *trance::real_parts());
}
