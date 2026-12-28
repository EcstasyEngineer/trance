// What a show in play owes the bank and the renderer in each frame, after the engine has written it down.
#pragma once

#include <vector>

#include "engine/engine.h"
#include "render/render.h"
#include "themes/themes.h"

namespace trance {

// Frees the textures that nobody can ask for any more. `ids` and `gone` are room to work in.
inline void let_go(themes::Bank& bank, engine::Engine& e, render::Renderer& r, std::vector<std::uint64_t>& ids, std::vector<std::uint64_t>& gone) {
    ids.clear();
    bank.excess(ids);
    if (!ids.empty()) e.forget(ids);
    ids.clear();
    gone.clear();
    e.held(ids);
    bank.drops(ids, gone);
    for (const std::uint64_t id : gone) r.drop(id);
}

}  // namespace trance
