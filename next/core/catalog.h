// What a show's folder holds, as the thread that watches it tells the others. blood/show/catalog.blood is the reference.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/show.h"

namespace core::catalog {

struct File {
    // Stays the same for as long as the file is there. Never used again for another file.
    std::uint32_t id = 0;
    // Goes up when the contents change. Same `id` and `rev`: what was loaded is still right.
    std::uint32_t rev = 0;
    // The theme whose folder holds it, which differs from the theme listing it when that one inherits.
    std::uint32_t home = 0;
    // From the show's folder, in UTF-8 with forward slashes.
    std::string path;
    bool operator==(const File&) const = default;
};

// The phrases in the text files of one folder.
struct Phrases {
    std::uint32_t home = 0;
    std::vector<std::string> lines;
    bool operator==(const Phrases&) const = default;
};

struct Theme {
    // Stays the same for this name, even if the folder goes away and comes back.
    std::uint32_t id = 0;
    std::string name;
    // How often it comes up, with `on` and `only` worked in. 0 is never.
    std::uint32_t weight = 0;
    std::vector<File> pictures, clips, fonts;
    // One for each folder that has any, the theme's own first.
    std::vector<Phrases> words;
    bool operator==(const Theme&) const = default;
};

struct Pattern {
    std::uint32_t id = 0;
    // Goes up when `source` changes.
    std::uint32_t rev = 0;
    // The file's path from the show's folder, without `.pattern`; or a built-in's name.
    std::string name;
    std::uint32_t weight = 0;
    // The last version that could be read.
    std::string source;
    bool operator==(const Pattern&) const = default;
};

// Everything that changed since the last one, and nothing that did not. Themes and patterns that differ in any way are there whole,
// and are not changed any more: every thread may keep the same ones.
struct Update {
    std::vector<std::shared_ptr<const Theme>> themes;
    std::vector<std::shared_ptr<const Pattern>> patterns;
    std::vector<std::uint32_t> gone, gone_patterns;
    std::shared_ptr<const Show> show;
    // Everything worth telling the owner, when that changed.
    std::optional<std::vector<Note>> notes;
    // More is still being found. The last one of a search says false, even if nothing else is in it.
    bool more = false;
};

}  // namespace core::catalog
