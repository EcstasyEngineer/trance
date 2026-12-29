// What `json` makes of wire.txt: requests from here and from a remote, and answers as they are sent to this computer.
#include "checks/golden.h"
#include "json/json.h"

namespace golden {

namespace {

string heard(string_view line, bool remote) {
    core::Misread why;
    const auto r = core::read_request(line, remote, why);
    if (!r) return "bad";
    if (const auto* p = std::get_if<core::ask::Picture>(&*r)) return "picture " + number(p->side < 16 ? 16 : p->side > 1200 ? 1200 : p->side);
    // What was read has to say the same when it is written.
    const string text = core::write(*r);
    const auto again = core::read_request(text, false, why);
    return "do " + (again ? core::write(*again) : why.why);
}

const Part part("messages", [](const string& folder) {
    for (const auto& r : records(folder + "/wire.txt")) {
        if (r[0] == "asked" && r[2] != "nothing" && r[2] != "watch") {
            for (std::size_t i = 2; i < 4; ++i) compare((i == 2 ? "from here: " : "from afar: ") + r[1], heard(r[1], i == 3), r[i].starts_with("bad: ") ? "bad" : r[i]);
        } else if (r[0] == "answered") {
            for (std::size_t i = 1; i < 3; ++i) {
                core::Misread why;
                const auto a = core::read_reply(r[i], why);
                compare("an answer", a ? without(core::write(*a), LINK) : why.why, r[i]);
            }
        }
    }
});

}  // namespace

}  // namespace golden
