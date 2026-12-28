// Messages and settings as JSON. The part `json` implements this; next/golden/settings.txt and wire.txt say what it has to give.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "core/message.h"
#include "core/show.h"

namespace core {

// Why some text was refused: at which byte, and in the words that people read.
struct Misread {
    std::size_t at = 0;
    std::string why;
};

std::optional<Json> read_json(std::string_view text, Misread& why);
std::string write(const Json& value);

// Refuses names it does not know and numbers out of range. What is missing is as `Show` has it.
std::optional<Show> read_show(std::string_view text, Misread& why);
std::string write(const Show& show);

// One line of it, without its end. A remote is allowed less, which is refused as something unknown.
std::optional<Request> read_request(std::string_view line, bool remote, Misread& why);
std::string write(const Request& request);
std::optional<Reply> read_reply(std::string_view line, Misread& why);
std::string write(const Reply& reply);

// Lays `patch` over the changes made so far. A `null` stays, so that it can uncover the file's value again.
Json overlay(Json changes, const Json& patch);
// The text of a settings file with `changes` written into it, and nothing else about it different.
std::string merged(std::string_view file, const Json& changes);

}  // namespace core
