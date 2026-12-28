// A show's folder as the player opens it, for every program that does.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "lang/lang.h"
#include "show/folder.h"

namespace trance {

// What keeps a pattern from playing.
inline std::optional<show::Fault> fault_in(std::string_view source) {
    lang::Error e;
    if (lang::read(source, e)) return {};
    return show::Fault{e.line, e.col, std::move(e.message)};
}

inline std::unique_ptr<show::Folder> open_show(std::string_view path, std::string& why) {
    show::Options o{.check = fault_in, .builtin = {}};
    for (const lang::Builtin& b : lang::BUILTINS) o.builtin.push_back({b.name, b.source});
    return show::Folder::open(path, std::move(o), why);
}

}  // namespace trance
