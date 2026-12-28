// Patterns as they are read, and refusals.
#include "checks/golden.h"
#include "core/random.h"
#include "lang/lang.h"

namespace golden {

namespace {

string dump(const core::Value& v) {
    if (v.kind == core::Value::Kind::Number) return bits(v.number);
    if (v.kind == core::Value::Kind::Input) return "i" + number(v.at.start);
    return "s" + number(v.at.start) + "+" + number(v.at.len);
}
string dump(const core::Chance& c) { return (c.one_in ? "in " : "of ") + dump(c.value); }
string dump(const core::Motion& m) {
    string s = dump(m.points[0]);
    for (int i = 1; i < m.count; ++i) s += ">" + dump(m.points[i]);
    return m.count == 1 ? s : s + "@" + number(m.block);
}

string dump(const core::Pattern& p) {
    string out = "pattern " + p.name;
    for (const auto& i : p.inputs) out += "\ninput " + i.name + " " + bits(i.low) + " " + bits(i.high) + " " + bits(i.start) + (i.time ? " 1" : " 0");
    for (const auto& b : p.blocks) {
        constexpr const char* kinds[] = {"block", "steps", "chance"};
        out += string("\n") + kinds[static_cast<int>(b.kind)] + " '" + b.name + "' end " + number(b.end) + " enters " + (b.enters ? "1" : "0") + " length " +
               number(b.length) + " after " + number(b.after) + " cuts " + number(b.cuts.start) + "+" + number(b.cuts.len) + " pace " +
               (b.pace ? dump(*b.pace) : "-") + " every " + number(b.every) + " apart " + number(b.apart) + " chance " + dump(b.chance);
    }
    for (const auto& l : p.lines) {
        constexpr const char* kinds[] = {"image", "word", "caption", "subtext", "spiral"};
        constexpr const char* sides[] = {"1", "2", "either"};
        out += string("\n") + kinds[static_cast<int>(l.kind)] + " in " + number(l.block) + " from " + sides[static_cast<int>(l.side)] + " moves " +
               (l.moves ? "1" : "0") + " nth " + number(l.nth) + " chance " + dump(l.chance) + " zoom " + dump(l.zoom) + " approach " + dump(l.approach) +
               " opacity " + dump(l.opacity) + " speed " + dump(l.speed) + " fade " +
               (l.fade ? number(l.fade->rise) + "," + (l.fade->hold ? number(*l.fade->hold) : "-") + "," + number(l.fade->fall) : "-") + " show " +
               (l.show ? bits(l.show->first) + ".." + bits(l.show->second) : "-");
    }
    if (!p.ops.empty()) out += "\nops";
    for (const auto& o : p.ops) {
        constexpr const char* signs[] = {"", "", " +", " -", " *", " /", " min", " max"};
        out += o.kind == core::Op::Kind::Number ? " " + bits(o.number) : o.kind == core::Op::Kind::Input ? " i" + number(o.input) : signs[static_cast<int>(o.kind)];
    }
    if (!p.cuts.empty()) out += "\ncuts";
    for (auto c : p.cuts) out += " " + number(c);
    return out;
}

void language(const string& folder) {
    std::size_t n = 0;
    for (const auto& r : records(folder + "/lang.txt")) {
        if (n < lang::BUILTINS.size()) compare("the source of a built-in", lang::BUILTINS[n].source, r[0]);
        lang::Error why;
        const auto p = lang::read(r[0], why);
        compare("source " + number(++n), p ? dump(*p) : why.text(), r[1]);
    }
}

// Without comments, cut into words, numbers and single signs, with blanks as pieces of their own.
std::vector<string> pieces(string_view source) {
    std::vector<string> out;
    const auto inside = [](char b) { return (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || b == '_'; };
    for (std::size_t i = 0; i < source.size();) {
        const std::size_t from = i;
        if (source[i] == '#') {
            while (i < source.size() && source[i] != '\n') ++i;
            continue;
        }
        while (i < source.size() && inside(source[i])) ++i;
        if (i == from) ++i;
        out.emplace_back(source.substr(from, i - from));
    }
    return out;
}

void nonsense(const string& folder) {
    constexpr string_view spare[] = {"image", "word",  "caption", "subtext", "spiral", "every", "pattern", "usually", "sometimes", "then",  "from",   "zoom",
                                     "approach", "opacity", "anim", "fade",  "show",   "chance", "speed",  "for",     "after",     "over",  "ease",   "early",
                                     "theme", "either", "in",      "out",     "hold",   "apart", "min",     "max",     "0",         "1",     "2",      "0.5s",
                                     "3rd",   "10s",    "0.05",    "{",       "}",      "->",    "[",       "]",       "-",         "/",     "depth",  "zom"};
    static_assert(std::size(spare) == 48);
    std::vector<std::vector<string>> sources;
    for (const auto& b : lang::BUILTINS) sources.push_back(pieces(b.source));
    std::uint64_t seed = 0;
    for (const auto& r : records(folder + "/lang_fuzz.txt")) {
        core::Rng rng(seed);
        auto p = sources[rng.below(8)];
        for (std::uint64_t left = 1 + rng.below(3); left > 0; --left) {
            string& piece = p[rng.below(p.size())];
            switch (rng.below(4)) {
            case 0: piece.clear(); break;
            case 1: piece = piece + " " + piece; break;
            case 2: std::swap(piece, p[rng.below(p.size())]); break;
            default: piece = spare[rng.below(48)]; break;
            }
        }
        string text;
        for (const string& x : p) text += x;
        lang::Error why;
        const auto read = lang::read(text, why);
        compare("nonsense " + number(seed++), read ? "= " + sum(dump(*read)) : why.text(), r[0]);
    }
}

const Part part("lang", [](const string& folder) {
    language(folder);
    nonsense(folder);
});

}  // namespace

}  // namespace golden
