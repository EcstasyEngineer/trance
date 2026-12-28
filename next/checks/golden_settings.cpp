// Settings files as they are read, with changes laid over them, and after saving.
#include "checks/golden.h"
#include "json/json.h"

namespace golden {

namespace {

const Part part("settings", [](const string& folder) {
    std::size_t n = 0;
    for (const auto& r : records(folder + "/settings.txt")) {
        const string where = "settings " + number(++n);
        core::Misread why;
        const auto show = core::read_show(r[0], why);
        const auto [line, col] = json::line_of(r[0], why.at);
        compare(where, show ? core::write(*show) : number(line) + ":" + number(col) + ": " + why.why, r[2]);
        const auto patch = core::read_json(r[1], why);
        if (!patch) {
            // How the last few words are put is Blood's own.
            compare(where + ", the change", "not JSON: ", r[3].substr(0, 10));
            continue;
        }
        const core::Json changes = core::overlay(json::object(), *patch);
        const auto both = json::resolve(r[0], changes, why);
        compare(where + " with the change", both ? core::write(*both) : why.why, r[3]);
        // Blood's bare function empties the file for a change that is only `null`, though its player never calls it so. Here it keeps it.
        compare(where + " saved", both ? core::merged(r[0], changes) : "", patch->kind == core::Json::Kind::Null ? string_view(r[0]) : r[4]);
    }
});

}  // namespace

}  // namespace golden
