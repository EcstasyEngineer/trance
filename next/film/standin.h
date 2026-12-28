// A studio of nothing but this package, until the real folder, bank and renderer are joined: the show's folder is not looked at, the eight
// built-in patterns play, a picture is one colour, words are bars, and a spiral is a stripe down the left side.
#pragma once

#include <array>
#include <vector>

#include "film/film.h"

namespace film {

struct StandInLog {
    // The colour of the middle of each picture that was drawn, red, green and blue from 0 to 1.
    std::vector<std::array<float, 3>> middles;
};

// With `log`, what is drawn is written down there. `settings` is the show.
Open stand_in(core::Show settings = {}, StandInLog* log = nullptr);

}  // namespace film
