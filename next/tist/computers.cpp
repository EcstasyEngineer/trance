#include "tist/computers.h"

#include <algorithm>

#include "core/codec.h"

namespace tist {

string book() { return wire::own_file("computers.json"); }
bool same(string_view a, string_view b) { return lower(a) == lower(b); }

Computers computers_in(const string& book) {
    core::Misread bad;
    const auto kept = core::read_json(wire::read_own(book), bad);
    const Json* all = kept ? part(*kept, "computers") : nullptr;
    Computers out;
    if (!all) return out;
    for (const Json& one : all->items) {
        Computer c;
        for (auto [key, to] : {std::pair{"name", &c.name}, {"place", &c.place}, {"code", &c.code}}) {
            const Json* v = part(one, key);
            if (v && v->kind == Json::Kind::Text) *to = v->text;
        }
        if (!c.place.empty()) out.push_back(std::move(c));
    }
    return out;
}

Computers with_one(const Computers& old, const Computer& c) {
    Computers all{c};
    for (const Computer& o : old) {
        if (!same(o.name, c.name) && o.place != c.place && all.size() < 100) all.push_back(o);
    }
    return all;
}

bool keep_in(const string& book, const Computer& c, wire::Error& why) {
    std::vector<Json> all;
    for (const Computer& o : with_one(computers_in(book), c)) all.push_back(object({{"name", text(o.name)}, {"place", text(o.place)}, {"code", text(o.code)}}));
    return wire::write_own(book, core::write(object({{"computers", list(std::move(all))}})), why);
}

const Computer* known(const Computers& all, string_view name) {
    const auto c = std::find_if(all.begin(), all.end(), [&](const Computer& o) { return same(o.name, name) || same(o.place, name); });
    return c == all.end() ? nullptr : &*c;
}

string pair_in(const string& book, const Strings& words) {
    if (words.size() < 2) fail("pair needs a computer and the code that trance shows there, under Remote control: pair living-room K7QD-M2XP-9RTW-4HJC");
    const string& place = words[0];
    const string code = wire::code_in(join(Strings(words.begin() + 1, words.end()), ""));
    if (code.empty()) fail(wire::Error{wire::Error::Kind::NotACode, {}, 0}.text());
    wire::Error why;
    if (!wire::Client::call(place, code, why, 5000)) fail(why.text());
    if (!keep_in(book, {place, place, code}, why)) fail("the code is right, but could not be kept: " + why.text());
    return "paired with " + place + "; now for example: tist at " + place + " look\n";
}

Target target_at(string_view name) {
    const Computers all = computers_in(book());
    const Computer* c = known(all, name);
    if (!c) fail("there is no pairing code for " + string(name) + " yet: tist pair " + string(name) + " CODE");
    return {{}, c->place, c->code};
}

}  // namespace tist
