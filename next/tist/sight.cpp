#include "tist/sight.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numeric>

#include "core/codec.h"
#include "json/json.h"
#include "show/schema.h"
#include "tist/text.h"

namespace tist {

namespace {

const Json NOTHING;

const Json& or_nothing(const Json* v) { return v ? *v : NOTHING; }

bool ends_at(string_view s, std::size_t i) { return i >= s.size() || s[i] == '.' || s[i] == ' '; }

std::optional<double> double_of(string_view text) {
    double x = 0;
    const auto [end, bad] = std::from_chars(text.data(), text.data() + text.size(), x);
    if (text.empty() || bad != std::errc() || end != text.data() + text.size() || !std::isfinite(x)) return {};
    return x;
}

struct Name {
    string name;
    std::size_t len;
};

Name name_at(string_view rest, const Strings& known, const Json* properties) {
    if (rest.starts_with('"')) {
        std::size_t at = 0;
        string name;
        if (!json::read_text(rest, at, name)) fail("the quotes in " + string(rest) + " do not close");
        return {name, at};
    }
    string_view best;
    for (const string& k : known) {
        if (k.size() > best.size() && rest.starts_with(k) && ends_at(rest, k.size())) best = k;
    }
    if (!best.empty()) return {string(best), best.size()};
    // Nothing known fits. Take what stands before a setting it could have, for the message or for a new name.
    std::size_t end = rest.size();
    if (properties) {
        for (const string& key : keys_of(*properties)) {
            const std::size_t at = rest.find("." + key);
            if (at < end && ends_at(rest, at + 1 + key.size())) end = at;
        }
    } else {
        end = std::min(end, rest.find(' '));
    }
    if (end == 0) fail("a name is missing");
    return {string(rest.substr(0, end)), end};
}

// A theme or pattern has to exist. An input only has to be read by some pattern, perhaps not the one playing.
string check_name(const Strings& path, const string& name, const Strings& known, const Json& schema) {
    if (contains(known, name)) return "";
    if (kind(schema) == "object") throw unknown(path, name, known);
    if (known.empty()) return "the playing pattern reads no inputs";
    return "the playing pattern does not read " + name + "; it reads " + join(known, ", ");
}

// Edits between two names, counting a swap of neighbours as one.
std::size_t edits(string_view a, string_view b) {
    if (a.size() > 200 || b.size() > 200) return 200;
    std::vector<std::size_t> before(b.size() + 1), last(b.size() + 1), row(b.size() + 1);
    std::iota(last.begin(), last.end(), std::size_t{0});
    for (std::size_t i = 0; i < a.size(); ++i) {
        row[0] = i + 1;
        for (std::size_t j = 0; j < b.size(); ++j) {
            std::size_t d = std::min({last[j + 1] + 1, row[j] + 1, last[j] + (a[i] == b[j] ? 0 : 1)});
            if (i > 0 && j > 0 && a[i] == b[j - 1] && a[i - 1] == b[j]) d = std::min(d, before[j - 1] + 1);
            row[j + 1] = d;
        }
        before.swap(last);
        last.swap(row);
    }
    return last[b.size()];
}

std::optional<std::pair<double, double>> ends(const Json& schema) {
    const auto low = number_in(or_nothing(part(schema, "minimum"))), high = number_in(or_nothing(part(schema, "maximum")));
    if (!low || !high) return {};
    return std::pair{*low, *high};
}
bool within(const Json& schema, double x) {
    const auto e = ends(schema);
    return !e || (x >= e->first && x <= e->second);
}

std::optional<Json> json_of(string_view text) {
    core::Misread why;
    return core::read_json(text, why);
}

Strings choices_in(const Json& schema) {
    Strings all;
    if (const Json* e = part(schema, "enum")) {
        for (const Json& i : e->items) all.push_back(i.text);
    }
    return all;
}

// `hz 200 binaural 4` as an object. Shells take the quotes out of JSON, so there is a way without them.
Json spelt(const string& name, const Json& schema, string_view typed) {
    if (auto v = json_of(typed); v && v->kind == Json::Kind::Object) return *v;
    const Json& properties = or_nothing(part(schema, "properties"));
    Strings words;
    for (std::size_t at = 0; at < typed.size();) {
        const std::size_t end = std::min(typed.find(' ', at), typed.size());
        if (end > at) words.emplace_back(typed.substr(at, end - at));
        at = end + 1;
    }
    if (words.empty() || words.size() % 2 != 0 || !part(properties, words[0])) {
        fail(name + " takes names and values, with \" / \" between one and the next; the names are " + join(keys_of(properties), ", "));
    }
    Json o = json::object();
    for (std::size_t i = 0; i < words.size(); i += 2) {
        const Json* inner = part(properties, words[i]);
        if (!inner) throw unknown({name}, words[i], keys_of(properties));
        o.members.emplace_back(words[i], Place{{name, words[i]}, inner, {}, {}}.value(words[i + 1]));
    }
    return o;
}

// Why a value cannot be, in words for somebody who does not write programs. `why` is how a mistake in a settings file is told.
string refusal(string_view why) {
    if (why.find(" is not a colour") != why.npos) return "a colour must be #RRGGBB or #RRGGBBAA";
    string name = "that";
    if (why.starts_with('"')) {
        const std::size_t end = why.find('"', 1);
        name = why.substr(1, end - 1);
        why.remove_prefix(end + 1);
        if (why.starts_with(" goes from ")) return name + string(why);
        if (why.starts_with(": ")) why.remove_prefix(2);
    }
    constexpr string_view EXPECTED = "expected ", FOUND = ", found ";
    if (!why.starts_with(EXPECTED)) return string(why);
    why = why.substr(EXPECTED.size(), why.rfind(FOUND) - EXPECTED.size());
    if (why == "u32" || why == "u64") why = "a whole number";
    if (why == "f32" || why == "f64") why = "a number";
    if (why == "bool") why = "true or false";
    return name + ": expected " + string(why);
}

}  // namespace

void fail(string why) { throw Trouble{std::move(why)}; }

Json text(string_view s) { return json::text(s); }
Json whole_number(std::uint64_t n) { return {.kind = Json::Kind::Number, .text = std::to_string(n)}; }
Json number(double x) {
    char out[32];
    string s(out, std::to_chars(out, out + sizeof out, x).ptr);
    if (s.find_first_of(".e") == s.npos) s += ".0";
    return {.kind = Json::Kind::Number, .text = s};
}
std::optional<double> number_in(const Json& v) { return v.kind == Json::Kind::Number ? double_of(v.text) : std::nullopt; }
Json list(std::vector<Json> items) { return {.kind = Json::Kind::List, .items = std::move(items)}; }
Json object(std::vector<std::pair<string, Json>> members) { return {.kind = Json::Kind::Object, .members = std::move(members)}; }

Json laid(Json base, const Json& layer) {
    if (layer.kind == Json::Kind::Null) return base;
    if (layer.kind != Json::Kind::Object) return layer;
    if (base.kind != Json::Kind::Object) base = json::object();
    for (const auto& [name, value] : layer.members) {
        if (value.kind == Json::Kind::Null) continue;
        const Json* old = part(base, name);
        json::set(base, name, laid(old ? *old : Json{}, value));
    }
    return base;
}

const Json& schema() {
    static const Json all = *json_of(show::schema());
    return all;
}
const Json* part(const Json& v, string_view key) { return json::find(v, key); }
Strings keys_of(const Json& v) {
    Strings all;
    for (const auto& m : v.members) all.push_back(m.first);
    return all;
}
const Json& inside(const Json& schema, string_view key) {
    if (const Json* p = part(schema, "properties")) {
        if (const Json* inner = part(*p, key)) return *inner;
    }
    return or_nothing(part(schema, "additionalProperties"));
}
string_view kind(const Json& schema) {
    const Json* type = part(schema, "type");
    return type ? string_view(type->text) : string_view();
}
string_view about(const Json& schema) {
    const Json* a = part(schema, "description");
    return a ? string_view(a->text) : string_view();
}
bool is_names(const Json& schema) {
    const Json* inner = part(schema, "additionalProperties");
    return inner && inner->kind == Json::Kind::Object;
}

Json defaults(const Json& schema) {
    if (const Json* value = part(schema, "default")) return *value;
    const string_view k = kind(schema);
    if (k == "array") return list({});
    if (k == "number") return whole_number(0);
    if (k != "object") return {};
    Json all = json::object();
    if (const Json* p = part(schema, "properties")) {
        for (const auto& m : p->members) all.members.emplace_back(m.first, defaults(m.second));
    }
    return all;
}

string from_to(const Json& schema) {
    const auto e = ends(schema);
    if (!e) return "";
    // What only the size of a number in memory limits has no range worth a word.
    if (e->second >= 4294967295.0) return " from 0 up";
    return " from " + brief(static_cast<float>(e->first)) + " to " + brief(static_cast<float>(e->second));
}

string brief(float x) {
    string s;
    json::put(s, static_cast<float>(std::round(static_cast<double>(x) * 10000.0) / 10000.0));
    if (s.ends_with(".0")) s.resize(s.size() - 2);
    return s;
}
string amount(float x, bool time) { return brief(x) + (time ? "s" : ""); }

string join(const Strings& all, string_view between) {
    string out;
    for (const string& s : all) {
        if (&s != all.data()) out += between;
        out += s;
    }
    return out;
}
string dotted(const Strings& path) { return join(path, "."); }

string_view trimmed(string_view s) {
    const std::size_t from = s.find_first_not_of(" \t\r\n\v\f");
    return from == s.npos ? string_view() : s.substr(from, s.find_last_not_of(" \t\r\n\v\f") + 1 - from);
}
string lower(string_view s) {
    string out(s);
    for (char& c : out) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    return out;
}
bool contains(const Strings& all, string_view one) { return std::find(all.begin(), all.end(), one) != all.end(); }

std::size_t stop(string_view s) {
    std::size_t i = 0;
    while (!ends_at(s, i)) ++i;
    return i;
}

string nearest(string_view word, const Strings& names) {
    string best;
    std::size_t least = word.size() / 3 + 2;
    const string low = lower(word);
    for (const string& name : names) {
        const string other = lower(name);
        const std::size_t d = low.size() > 1 && (other.starts_with(low) || other.ends_with(low)) ? 0 : edits(low, other);
        if (d >= least) continue;
        least = d;
        best = name;
    }
    return best;
}

Trouble unknown(const Strings& path, string_view word, const Strings& known, const Strings& deeper) {
    if (word.empty()) return {"a name is missing after the dot"};
    Strings near_ones = known;
    if (path.empty()) {
        for (const auto& c : commands()) near_ones.push_back(c.first.substr(0, stop(c.first)));
        near_ones.insert(near_ones.end(), deeper.begin(), deeper.end());
    }
    string why = (path.empty() ? "no setting or command is called " : "nothing in " + dotted(path) + " is called ") + string(word);
    if (const string best = nearest(word, near_ones); !best.empty()) {
        why += "; did you mean " + best + "?";
    } else if (path.empty()) {
        why += "; help lists them all";
    } else if (known.empty()) {
        why += "; it is empty";
    } else if (known.size() <= 12) {
        why += "; there is " + join(known, ", ");
    }
    return {why};
}

Sight::Sight(const core::Show& s, core::Now n) : show(json_of(core::write(s)).value_or(Json{})), now(std::move(n)) {}

Place Sight::place(string_view line) const {
    Place p;
    p.schema = &schema();
    for (std::size_t at = 0;; ++at) {
        const string_view rest = line.substr(at);
        if (const Json* properties = part(*p.schema, "properties")) {
            const string_view word = rest.substr(0, stop(rest));
            const Json* inner = part(*properties, word);
            if (!inner) {
                // Everything the show named, by its path, for whoever typed `depth` and meant `inputs.depth`.
                Strings deeper;
                for (const char* group : {"inputs", "patterns", "themes"}) {
                    if (p.path.empty()) {
                        for (const string& name : names(group)) deeper.push_back(string(group) + "." + name);
                    }
                }
                throw unknown(p.path, word, keys_of(*properties), deeper);
            }
            p.schema = inner;
            p.path.emplace_back(word);
            at += word.size();
        } else if (is_names(*p.schema)) {
            const Json* inner = part(*p.schema, "additionalProperties");
            const Strings known = names(p.path[0]);
            const Name step = name_at(rest, known, part(*inner, "properties"));
            p.note = check_name(p.path, step.name, known, *inner);
            p.schema = inner;
            p.path.push_back(step.name);
            at += step.len;
        } else {
            fail(dotted(p.path) + " has nothing inside it");
        }
        if (at >= line.size()) return p;
        if (line[at] != '.') {
            p.rest = trimmed(line.substr(at));
            return p;
        }
    }
}

Strings Sight::check(const Json& patch) const {
    Strings notes;
    for (const auto& [group, there] : patch.members) {
        const Json* inner = part(inside(schema(), group), "additionalProperties");
        if (!inner || inner->kind != Json::Kind::Object) continue;
        for (const auto& [name, value] : there.members) {
            if (string note = check_name({group}, name, names(group), *inner); !note.empty()) notes.push_back(std::move(note));
            const core::Dial* d = group == "inputs" ? input(name) : nullptr;
            if (!d) continue;
            const auto said = number_in(value);
            const float x = said ? static_cast<float>(*said) : d->goal;
            if (x >= d->low && x <= d->high) continue;
            notes.push_back(name + " goes from " + amount(d->low, d->time) + " to " + amount(d->high, d->time) + " in this pattern, so it stops at " + amount(x < d->low ? d->low : d->high, d->time));
        }
    }
    const Json& properties = or_nothing(part(schema(), "properties"));
    for (const auto& m : patch.members) {
        if (!part(properties, m.first)) throw unknown({}, m.first, keys_of(show));
    }
    core::Misread why;
    if (!core::read_show(core::write(laid(show, patch)), why)) fail(refusal(why.why));
    return notes;
}

Strings Sight::names(string_view group) const {
    Strings all;
    if (group == "themes") all = now.found_themes;
    if (group == "patterns") all = now.found_patterns;
    if (group == "inputs") {
        for (const core::Dial& d : now.inputs) all.push_back(d.name);
    }
    if (const Json* there = part(show, group)) {
        for (const auto& m : there->members) {
            if (!contains(all, m.first)) all.push_back(m.first);
        }
    }
    return all;
}

const core::Dial* Sight::input(string_view name) const {
    const auto d = std::find_if(now.inputs.begin(), now.inputs.end(), [&](const core::Dial& i) { return i.name == name; });
    return d == now.inputs.end() ? nullptr : &*d;
}

string Sight::bare(const Place& p, string_view text) const {
    const core::Dial* d = p.path.size() == 2 && p.path[0] == "inputs" ? input(p.path[1]) : nullptr;
    const bool time = p.path == Strings{"theme_seconds"} || (d && d->time);
    return string(time && text.ends_with('s') ? trimmed(text.substr(0, text.size() - 1)) : text);
}

Json Sight::whole() const {
    Json inputs = json::object();
    for (const core::Dial& d : now.inputs) inputs.members.emplace_back(d.name, json::number(d.goal));
    return laid(object({{"inputs", inputs}}), show);
}

Json Sight::at(const Place& p) const {
    const Json all = whole();
    const Json* here = &all;
    for (const string& step : p.path) {
        here = part(*here, step);
        // A theme nothing has been said about is at its defaults.
        if (!here) return defaults(*p.schema);
    }
    return *here;
}

string_view Sight::drone() const {
    core::Misread why;
    const auto s = core::read_show(core::write(show), why);
    if (s) {
        for (const core::Drone& d : core::DRONES) {
            if (core::tones_of(d) == s->sound.bed) return d.name;
        }
    }
    return {};
}

bool Sight::hidden() const {
    const Json* screen = part(show, "screen");
    return screen && screen->text == "hidden";
}

Json Place::value(string_view typed) const {
    const string name = dotted(path), said(typed);
    if (typed == "null") return {};
    const string_view k = kind(*schema);
    if (k == "boolean") {
        if (typed == "true" || typed == "on" || typed == "yes") return json::boolean(true);
        if (typed == "false" || typed == "off" || typed == "no") return json::boolean(false);
        fail(name + " is true or false, not " + said);
    }
    if (k == "integer") {
        std::uint64_t n = 0;
        const auto [end, bad] = std::from_chars(typed.data(), typed.data() + typed.size(), n);
        const bool good = !typed.empty() && bad == std::errc() && end == typed.data() + typed.size() && n <= UINT32_MAX && within(*schema, static_cast<double>(n));
        if (!good) fail(name + " takes a whole number" + from_to(*schema) + ", not " + said);
        return whole_number(n);
    }
    if (k == "number") {
        const auto n = double_of(typed);
        if (!n || !within(*schema, *n)) fail(name + " takes a number" + from_to(*schema) + ", not " + said);
        return number(*n);
    }
    if (k == "string") {
        const auto quoted = json_of(typed);
        string s = quoted && quoted->kind == Json::Kind::Text ? quoted->text : said;
        if (part(*schema, "enum")) {
            const Strings choices = choices_in(*schema);
            if (!contains(choices, s)) {
                const string near_one = nearest(s, choices);
                fail(name + " is one of " + join(choices, ", ") + ", not " + s + (near_one.empty() ? "" : "; did you mean " + near_one + "?"));
            }
        }
        // `#` starts a comment in most shells, so it may be left out.
        if (about(*schema).find("#RRGGBB") != string_view::npos && (s.size() == 6 || s.size() == 8) && s[0] != '#') s = "#" + s;
        return tist::text(s);
    }
    if (k == "array") {
        if (auto v = json_of(typed); v && v->kind == Json::Kind::List) return *v;
        if (typed.starts_with('[') && typed.ends_with(']')) {
            fail(name + ": that is not JSON, perhaps because the shell took its quotes; write the list with \" / \" between one and the next");
        }
        const Json& items = or_nothing(part(*schema, "items"));
        Json all = list({});
        for (string_view left = typed;;) {
            const std::size_t end = left.find(" / ");
            const string_view one = trimmed(left.substr(0, end));
            all.items.push_back(kind(items) == "string" ? tist::text(one) : spelt(name, items, one));
            if (end == left.npos) return all;
            left.remove_prefix(end + 3);
        }
    }
    if (auto v = json_of(typed); v && v->kind == Json::Kind::Object) return *v;
    const Json* p = part(*schema, "properties");
    fail(name + " holds several settings; name one, as in " + name + "." + (p && !p->members.empty() ? p->members[0].first : "NAME"));
}

Json patch(const Strings& path, Json value) {
    for (std::size_t i = path.size(); i-- > 0;) {
        Json o = json::object();
        o.members.emplace_back(path[i], std::move(value));
        value = std::move(o);
    }
    return value;
}

std::pair<string, std::optional<float>> glide(string_view text) {
    const std::size_t at = text.find(" over ");
    if (at == text.npos) return {string(text), {}};
    const string_view time = trimmed(text.substr(at + 6));
    string_view digits = time;
    double scale = 1.0;
    if (time.ends_with("ms")) {
        digits.remove_suffix(2);
        scale = 0.001;
    } else if (time.ends_with('s')) {
        digits.remove_suffix(1);
    }
    const auto n = double_of(trimmed(digits));
    const float seconds = n ? static_cast<float>(*n * scale) : -1.0f;
    if (!(seconds >= 0.0f && seconds <= 3600.0f)) fail(string(time) + " is not a time up to an hour, such as 3s or 500ms");
    return {string(trimmed(text.substr(0, at))), seconds};
}

Json blend(const Json& from, const Json& to, const Json& schema, double part_of) {
    if (to.kind == Json::Kind::Object) {
        Json all = json::object();
        for (const auto& [name, value] : to.members) {
            const Json& inner = inside(schema, name);
            const Json* start = part(from, name);
            all.members.emplace_back(name, blend(start ? *start : defaults(inner), value, inner, part_of));
        }
        return all;
    }
    const auto a = number_in(from), b = number_in(to);
    if (!a || !b || part_of >= 1.0) return to;
    const double mid = *a + (*b - *a) * part_of;
    return kind(schema) == "integer" ? whole_number(static_cast<std::uint64_t>(std::max(mid + 0.5, 0.0))) : number(mid);
}

}  // namespace tist
