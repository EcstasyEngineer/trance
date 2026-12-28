// Compares this version with next/golden, which Blood wrote: golden FOLDER PART. A part that differs shows the first places where.
#include <bit>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "core/random.h"
#include "core/show.h"
#include "lang/lang.h"
#include "show/schema.h"
#include "visual/visual.h"

namespace {

using std::string;
using std::string_view;

int failures = 0;
int checks = 0;

void compare(const string& where, string_view got, string_view want) {
    ++checks;
    if (got == want || ++failures > 5) return;
    std::size_t at = 0;
    while (at < got.size() && at < want.size() && got[at] == want[at]) ++at;
    const auto shown = [&](string_view s) { return string(s.substr(at > 60 ? at - 60 : 0, 300)); };
    std::printf("%s, from byte %zu:\n  here  %s\n  Blood %s\n", where.c_str(), at, shown(got).c_str(), shown(want).c_str());
}

// The records of a file, with their fields.
std::vector<std::vector<string>> records(const string& path) {
    std::ifstream file(path, std::ios::binary);
    const string all{std::istreambuf_iterator<char>(file), {}};
    std::vector<std::vector<string>> out;
    std::vector<string> fields(1);
    for (std::size_t i = 0; i < all.size(); ++i) {
        const char c = all[i];
        if (c == '\t') {
            fields.emplace_back();
        } else if (c == '\n') {
            out.push_back(std::move(fields));
            fields.assign(1, {});
        } else if (c == '\\' && i + 1 < all.size()) {
            const char e = all[++i];
            fields.back() += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;
        } else {
            fields.back() += c;
        }
    }
    if (out.empty()) {
        std::printf("%s cannot be read\n", path.c_str());
        ++failures;
    }
    return out;
}

string hex(std::uint64_t x, int digits) {
    string s(static_cast<std::size_t>(digits), '0');
    for (int i = digits; i-- > 0; x >>= 4) s[static_cast<std::size_t>(i)] = "0123456789abcdef"[x & 15];
    return s;
}
string bits(float x) { return hex(std::bit_cast<std::uint32_t>(x), 8); }
string bits(double x) { return hex(std::bit_cast<std::uint64_t>(x), 16); }
string number(std::uint64_t x) { return std::to_string(x); }

string sum(string_view text) {
    std::uint64_t h = 0xcbf2'9ce4'8422'2325;
    for (char c : text) h = (h ^ static_cast<unsigned char>(c)) * 0x100'0000'01b3;
    return hex(h & 0xffff'ffff, 8);
}

// ---- random.txt ----

void randomness(const string& folder) {
    for (const auto& r : records(folder + "/random.txt")) {
        if (r[0] != "draws") continue;  // The bank's choices belong to the bank.
        core::Rng rng(std::stoull(r[1]));
        string raw, low, part;
        for (int i = 0; i < 8; ++i) raw += hex(rng.next(), 16) + " ";
        for (std::uint64_t n : {1ull, 2ull, 3ull, 4ull, 7ull, 100ull, 1'073'741'824ull, 0x8000'0000'0000'0001ull}) {
            for (int i = 0; i < 4; ++i) low += number(rng.below(n)) + " ";
        }
        for (int i = 0; i < 8; ++i) part += bits(rng.unit()) + " ";
        compare("seed " + r[1], raw + low + part, r[2] + r[3] + r[4]);
    }
}

// ---- lang.txt and lang_fuzz.txt ----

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

// ---- patterns.txt ----

// Writes down all that a pattern asks for, in order.
struct Recorder final : core::Host {
    string said;
    core::Rng rng;
    std::uint64_t pictures = 0;

    explicit Recorder(std::uint64_t seed) : rng(seed) {}
    static string of(std::initializer_list<float> xs) {
        string s;
        for (float x : xs) s += (s.empty() ? "" : ",") + bits(x);
        return s;
    }

    core::Picture get_image(bool second) override {
        ++pictures;
        // Now and then there is none.
        const std::uint64_t id = pictures % 97 == 1 ? 0 : pictures * 2 + second;
        said += " get:" + number(id);
        return {id, 4, 3};
    }
    void change_film(bool second) override { said += second ? " film:2" : " film:1"; }
    void change_title(bool second) override { said += second ? " word:2" : " word:1"; }
    void change_rows(bool second) override { said += second ? " rows:2" : " rows:1"; }
    void change_caption(bool second) override { said += second ? " caption:2" : " caption:1"; }
    std::uint32_t random(std::uint32_t n) override { return static_cast<std::uint32_t>(rng.below(n)); }
    void turn_spiral(float amount) override { said += " turn:" + bits(amount); }
    void draw_picture(core::Anim anim, core::Picture p, float alpha, float origin, float zoom, core::Slot slot) override {
        constexpr const char* films[] = {",still,", ",film1,", ",film2,"};
        said += " picture:" + number(p.id) + films[static_cast<int>(anim)] + of({alpha, origin, zoom}) + "," + number(static_cast<std::uint64_t>(slot));
    }
    void draw_title(const core::draw::Title& t) override { said += " title:" + of({t.origin, t.zoom, t.shadow_origin, t.shadow_zoom}); }
    void draw_rows(const core::draw::Subtext& t) override { said += " subtext:" + of({t.alpha, t.origin}); }
    void draw_caption(float alpha, float origin) override { said += " small:" + of({alpha, origin}); }
    void draw_spiral() override { said += " spiral"; }
};

// See `patterns` in blood/golden/patterns.blood.
void patterns(const string& folder) {
    const auto all = records(folder + "/patterns.txt");
    for (std::size_t at = 0; at < all.size();) {
        const auto& head = all[at++];
        const auto builtin = std::find_if(lang::BUILTINS.begin(), lang::BUILTINS.end(), [&](const auto& b) { return b.name == head[1]; });
        lang::Error why;
        auto p = visual::Playing::open(builtin->source, why);
        if (!p) return compare(head[1], why.text(), "");
        Recorder h(std::stoull(head[2]));
        const std::uint64_t frames = std::stoull(head[3]);
        string sums;
        for (std::uint64_t t = 0; t < frames; ++t) {
            h.said.clear();
            const core::Dial first = p->inputs().front();
            if (t == 700) p->set(first.name, first.high);
            if (t == 1500) p->set(first.name, first.low, 0.0);
            p->tick(h);
            p->render(h, 1.0 / 120.0, static_cast<double>(t % 4) / 4.0);
            const string where = head[1] + " with seed " + head[2] + ", frame " + number(t);
            if (t % 50 == 0) compare(where, h.said, all[at++][1]);
            sums += sum(h.said);
            if (t % 10 == 9) {
                compare("the ten up to " + where, sums, all[at++][0]);
                sums.clear();
            }
        }
    }
}

// ---- schema.json ----

void schema(const string& folder) {
    std::ifstream file(folder + "/schema.json", std::ios::binary);
    compare("the schema", show::schema() + "\n", string{std::istreambuf_iterator<char>(file), {}});
}

}  // namespace

int main(int count, char** words) {
    const std::pair<string_view, std::function<void(const string&)>> parts[] = {
        {"random", randomness}, {"lang", language}, {"lang_fuzz", nonsense}, {"patterns", patterns}, {"schema", schema}};
    for (const auto& [name, check] : parts) {
        if (count != 3 || name != words[2]) continue;
        check(words[1]);
        std::printf("%s: %d of %d differ\n", words[2], failures, checks);
        return failures > 0 || checks == 0;
    }
    std::puts("golden FOLDER PART");
    return 2;
}
