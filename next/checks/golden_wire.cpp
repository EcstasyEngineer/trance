// The rest of wire.txt: what the player makes of a line, what a remote gets to see of an answer, and codes.
#include "checks/golden.h"
#include "core/codec.h"
#include "wire/inside.h"

namespace golden {

namespace {

string heard(string_view line, bool remote) {
    core::Request r;
    string why;
    switch (wire::read_line(line, remote, r, why)) {
        case wire::Line::Blank: return "nothing";
        case wire::Line::Watch: return "watch";
        case wire::Line::Bad: return why.empty() ? "no reason" : "bad";
        case wire::Line::Ask: break;
    }
    if (const auto* p = std::get_if<core::ask::Picture>(&r)) return "picture " + number(p->side);
    return "do " + core::write(r);
}

const Part part("wire", [](const string& folder) {
    for (const auto& r : records(folder + "/wire.txt")) {
        if (r[0] == "asked") {
            for (std::size_t i = 2; i < 4; ++i) compare((i == 2 ? "from here: " : "from afar: ") + r[1], heard(r[1], i == 3), r[i].starts_with("bad: ") ? "bad" : r[i]);
        } else if (r[0] == "answered") {
            core::Misread why;
            const auto reply = core::read_reply(r[1], why);
            // The folder is what `look` last said; where it did not, blood/golden uses this one.
            const auto* look = reply ? std::get_if<core::reply::Look>(&*reply) : nullptr;
            compare("a remote's answer", reply ? without(core::write(wire::from_afar(*reply, look ? look->now.folder : "D:\\shows\\coast")), LINK) : why.why, r[2]);
        } else if (r[0] == "code") {
            const string code = wire::code_in(r[1]);
            compare("a code", code.empty() ? "none" : code, r[2]);
        }
    }
});

}  // namespace

}  // namespace golden
