// What the tests of the pipe and of the network share.
#pragma once

#include <string>
#include <vector>

#include "core/codec.h"
#include "wire/inside.h"

using Said = std::vector<std::string>;

// One turn of a player that answers with `reply`. Says what was asked.
template <class F>
Said work(wire::Server& s, F&& reply) {
    Said seen;
    while (auto asked = s.poll()) {
        seen.push_back(core::write(asked->request));
        s.answer(*asked, reply(asked->request));
    }
    return seen;
}
