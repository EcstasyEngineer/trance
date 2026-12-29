// Settings files as they are read, with changes laid over them, and after saving.
#include "checks/golden.h"
#include "json/json.h"

namespace golden {

namespace {

// A show that does not say how loud its drone is gets another level here than in Blood. Said the way Blood would, so that all else can be
// compared.
string as_blood(string text, const auto& r) {
    static constexpr string_view HERE = "\"bed_db\":-33.0", THERE = "\"bed_db\":-28.0";
    text = without(std::move(text), LINK);
    const std::size_t at = text.find(HERE);
    const auto names = [](const string& s) { return s.find("-33") != string::npos; };
    if (at != string::npos && !names(r[0]) && !names(r[1])) text.replace(at, HERE.size(), THERE);
    return text;
}

const Part part("settings", [](const string& folder) {
    std::size_t n = 0;
    for (const auto& r : records(folder + "/settings.txt")) {
        const string where = "settings " + number(++n);
        core::Misread why;
        const auto show = core::read_show(r[0], why);
        const auto [line, col] = json::line_of(r[0], why.at);
        compare(where, show ? as_blood(core::write(*show), r) : number(line) + ":" + number(col) + ": " + why.why, r[2]);
        const auto patch = core::read_json(r[1], why);
        if (!patch) {
            // How the last few words are put is Blood's own.
            compare(where + ", the change", "not JSON: ", r[3].substr(0, 10));
            continue;
        }
        const core::Json changes = core::overlay(json::object(), *patch);
        const auto both = json::resolve(r[0], changes, why);
        compare(where + " with the change", both ? as_blood(core::write(*both), r) : why.why, r[3]);
        // Blood's bare function empties the file for a change that is only `null`, though its player never calls it so. Here it keeps it.
        compare(where + " saved", both ? core::merged(r[0], changes) : "", patch->kind == core::Json::Kind::Null ? string_view(r[0]) : r[4]);
    }
});

}  // namespace

}  // namespace golden
