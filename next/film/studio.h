// The real studio: the show's folder, the bank with its threads, and the renderer on a window that is never shown.
#pragma once

#include "film/film.h"

namespace film {

// An `Open` for `make`.
std::unique_ptr<Studio> studio(const Plan& plan, std::string& why);

}  // namespace film
