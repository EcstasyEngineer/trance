// The reader. It refuses whatever could not mean what it says: every refusal is a `Fault` with what was found and what to type
// instead.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <limits>

#include "core/clock.h"
#include "lang/lang.h"

namespace lang {

double sum(std::span<const core::Op> ops, std::span<const double> inputs, double split);

namespace {

using core::Block;
using core::BlockKind;
using core::Chance;
using core::Fade;
using core::Line;
using core::LineKind;
using core::Motion;
using core::Op;
using core::Side;
using core::Span;
using core::u32;
using core::Value;
using std::string;
using std::string_view;
using Names = std::vector<string_view>;
using Texts = std::vector<string>;
using Seconds = std::pair<double, u32>;

struct Fault {
    string message;
    std::size_t at;
};

// Joins its parts.
string say(std::initializer_list<string_view> parts) {
    std::size_t size = 0;
    for (string_view p : parts) size += p.size();
    string out;
    out.reserve(size);
    for (string_view p : parts) out += p;
    return out;
}

[[noreturn]] __declspec(noinline) void fail(std::initializer_list<string_view> parts, std::size_t at) { throw Fault{say(parts), at}; }

enum class Token : std::uint8_t { Word, Number, Sign, End };

// A block that is open.
struct Scope {
    u32 block = 0;
    // Empty but for a `pattern`.
    string name;
    // The fewest ticks it can last, and the most.
    u32 low = 0;
    u32 high = 0;
    // How long it was said to last, or 0 if that varies.
    double seconds = 0.0;
    // `usually`: nobody knows when it ends.
    bool open = false;
};

// An amount as read, for a while with what it can be.
struct Amount {
    Value value;
    bool time;
    std::size_t at;
};

// What a statement leaves on screen.
struct Seen {
    bool draws = false;
    // The picture that always covers the whole screen.
    std::optional<std::size_t> solid;
    // The most lines that can be on screen at once.
    u32 lines = 0;
};

// The least and the most something can be, and what the inputs are then.
struct Reach {
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    std::vector<double> at_low;
    std::vector<double> at_high;
};

constexpr double RATE = core::TICKS_A_SECOND;
constexpr std::size_t MAX_SOURCE = 65'536;
constexpr std::size_t MAX_DEPTH = 32;
constexpr std::size_t MAX_STACK = 16;
// Of all the speed-ups in a pattern together.
constexpr std::size_t MAX_CUTS = 65'536;
// Lines on screen at once. Each can cover the whole screen, so without a limit a page of text could hold up the drawing.
constexpr u32 MAX_LINES = 64;
// A day.
constexpr double MAX_SECONDS = 86'400.0;

constexpr string_view ORDINALS[] = {"st", "nd", "rd", "th"};
constexpr string_view THINGS[] = {"image", "word", "caption", "subtext", "spiral"};
constexpr string_view BLOCKS[] = {"every", "pattern", "usually", "sometimes"};
constexpr string_view OF_IMAGE[] = {"from", "zoom", "approach", "opacity", "anim", "fade", "show"};
constexpr string_view OF_WORD[] = {"from", "chance", "every", "show"};
constexpr string_view OF_SPIRAL[] = {"speed"};
constexpr string_view OTHERS[] = {"input", "then", "for", "after", "over", "ease", "early", "theme", "either", "in", "hold", "out", "apart", "min", "max"};

bool among(string_view w, std::span<const string_view> words) { return std::find(words.begin(), words.end(), w) != words.end(); }

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_word(char c) { return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_blank(char c) { return c == ' ' || (c >= 9 && c <= 13); }
// A byte inside a letter that takes several.
bool is_rest(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// Letters to add, drop, change or swap with the next, up to about 20.
std::size_t distance(string_view a, string_view b) {
    if (a.size() > 20) return 99;
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    std::vector<std::size_t> above = row;
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::vector<std::size_t> next{i + 1};
        for (std::size_t j = 0; j < b.size(); ++j) {
            std::size_t d = std::min(std::min(row[j + 1], next[j]) + 1, row[j] + (a[i] == b[j] ? 0 : 1));
            if (i > 0 && j > 0 && a[i] == b[j - 1] && a[i - 1] == b[j]) d = std::min(d, above[j - 1] + 1);
            next.push_back(d);
        }
        above = std::move(row);
        row = std::move(next);
    }
    return row[b.size()];
}

// `; did you mean ...?`, or nothing if no word is near.
string hint(string_view w, std::span<const string_view> words) {
    std::size_t best = 1 + w.size() / 3;
    string_view near;
    for (string_view x : words) {
        const std::size_t d = distance(w, x);
        if (d <= best && (near.empty() || d < best)) {
            best = d;
            near = x;
        }
    }
    return near.empty() ? "" : say({"; did you mean `", near, "`?"});
}

template <class T>
string listed(const T& words) {
    string out;
    for (std::size_t i = 0; i < std::size(words); ++i) {
        if (i > 0) out += i + 1 == std::size(words) ? " and " : ", ";
        out += words[i];
    }
    return out;
}

// Up to four decimals.
string brief(double x) {
    const double scaled = std::round(std::abs(x) * 10'000.0);
    const std::uint64_t n = scaled >= 18446744073709551615.0 ? UINT64_MAX : static_cast<std::uint64_t>(scaled);
    string out = x < 0.0 && n > 0 ? "-" : "";
    out += std::to_string(n / 10'000);
    if (const std::uint64_t rest = n % 10'000) {
        string digits = std::to_string(rest + 10'000);
        while (digits.back() == '0') digits.pop_back();
        digits[0] = '.';
        out += digits;
    }
    return out;
}

string brief(double x, bool time) { return time ? brief(x) + "s" : brief(x); }
string brief_ticks(u32 ticks) { return brief(ticks / RATE); }

// As `value`, but dividing by 0 gives something that is no number.
double strict(const Value& x, std::span<const Op> ops, std::span<const double> inputs) {
    if (x.kind != Value::Kind::Sum) return value(x, ops, inputs);
    return sum(ops.subspan(x.at.start, x.at.len), inputs, std::numeric_limits<double>::quiet_NaN());
}

// The ticks of `part`, `n` by itself, so that as many go into its owner as the seconds say. Rounding could otherwise leave a few
// ticks over at the end, enough to flash one more picture.
u32 fitted(double part, u32 n, double owner, u32 length) {
    const double times = std::round(owner / part);
    if (times < 1.0 || std::abs(times * part - owner) > 0.000001) return n;
    const auto k = static_cast<std::uint64_t>(times);
    const std::uint64_t whole = (length + k - 1) / k;
    return whole * (k - 1) < length ? static_cast<u32>(whole) : n;
}

// The lengths of the cuts that go from the first of `ends` to the last and fill `length` ticks: as many as there is room for,
// each stretched by the same little to come out even.
std::vector<u32> speed_up(const std::vector<double>& ends, bool early, u32 length) {
    const std::size_t legs = ends.size() - 1;
    double mean = 0.0;
    for (std::size_t i = 0; i < legs; ++i) mean += ends[i] + (ends[i + 1] - ends[i]) * (early ? 0.75 : 0.5);
    const auto n = static_cast<std::uint64_t>(std::round(length / (mean / static_cast<double>(legs) * RATE)));
    if (n < 2 || n > length) return {};
    std::vector<double> raw;
    raw.reserve(n);
    double total = 0.0;
    for (std::uint64_t i = 0; i < n; ++i) {
        double p = (static_cast<double>(i) + 0.5) / static_cast<double>(n) * static_cast<double>(legs);
        const std::size_t leg = std::min(static_cast<std::size_t>(p), legs - 1);
        p -= static_cast<double>(leg);
        if (early) p = 1.0 - (1.0 - p) * (1.0 - p) * (1.0 - p);
        const double x = ends[leg] + (ends[leg + 1] - ends[leg]) * p;
        raw.push_back(x);
        total += x;
    }
    std::uint64_t all = 0;
    std::vector<u32> out;
    out.reserve(n);
    for (double x : raw) {
        const u32 c = std::max(static_cast<u32>(std::round(x * length / total)), 1u);
        all += c;
        out.push_back(c);
    }
    // What rounding left over goes to the last ones, a tick each.
    for (std::uint64_t i = n; all != length;) {
        i = i == 0 ? n - 1 : i - 1;
        if (all < length) {
            ++out[i];
            ++all;
        } else if (out[i] > 1) {
            --out[i];
            --all;
        }
    }
    return out;
}

class Parser {
public:
    explicit Parser(string_view source) : src_(source) {}

    core::Pattern parse() {
        if (src_.size() > MAX_SOURCE) fail({"a pattern can be at most 64 KB long"}, 0);
        braces();
        next();
        if (word() != "pattern") fail({"a pattern starts with `pattern NAME for 10s {`, not ", found()}, at_);
        const std::size_t start = at_;
        next();
        const string called = name("pattern");
        const auto [seconds, ticks] = length();
        const Seen seen = pattern(called, seconds, ticks);
        if (!seen.draws) fail({"this pattern shows nothing: put an `image`, `word` or `spiral` in it"}, start);
        if (kind_ != Token::End) {
            fail({"the pattern ended above, but here is ", found(), "; a file holds one pattern, with everything inside its { }"}, at_);
        }
        for (std::size_t i = 0; i < used_.size(); ++i) {
            const string& input = out_.inputs[i].name;
            if (!used_[i]) fail({"turning `", input, "` would change nothing: use it somewhere, or remove it"}, declared(input));
        }
        out_.name = called;
        return std::move(out_);
    }

private:
    // ---- tokens ----

    // The byte at `i`, or 0 past the end.
    char look(std::size_t i) const { return i < src_.size() ? src_[i] : '\0'; }

    void next() {
        std::size_t i = end_;
        while (true) {
            if (look(i) == '#') {
                while (i < src_.size() && look(i) != '\n') ++i;
            } else if (is_blank(look(i))) {
                ++i;
            } else {
                break;
            }
        }
        at_ = i;
        const char b = look(i);
        if (i >= src_.size()) {
            kind_ = Token::End;
        } else if (is_digit(b)) {
            kind_ = Token::Number;
            while (is_digit(look(i))) ++i;
            if (look(i) == '.' && is_digit(look(i + 1))) {
                ++i;
                while (is_digit(look(i))) ++i;
            }
            digits_ = i;
            while (is_word(look(i))) ++i;
        } else if (is_word(b)) {
            kind_ = Token::Word;
            while (is_word(look(i))) ++i;
        } else {
            kind_ = Token::Sign;
            i += (b == '-' && look(i + 1) == '>') || (b == '.' && look(i + 1) == '.') ? 2 : 1;
            while (is_rest(look(i))) ++i;
        }
        end_ = i;
    }

    string_view text() const { return src_.substr(at_, end_ - at_); }
    // The next word, or nothing if it is something else.
    string_view word() const { return kind_ == Token::Word ? text() : string_view(); }
    bool is(string_view sign) const { return kind_ == Token::Sign && text() == sign; }
    // What follows the digits of the number that is next.
    string_view unit() const { return src_.substr(digits_, end_ - digits_); }

    // Takes `what` if it is next.
    bool take(string_view what) {
        const bool hit = (kind_ == Token::Word || kind_ == Token::Sign) && text() == what;
        if (hit) next();
        return hit;
    }

    // The next token, to be put in a message.
    string found() const {
        if (kind_ == Token::End) return "the end of the file";
        std::size_t end = std::min(end_, at_ + 40);
        while (end < end_ && is_rest(src_[end])) --end;
        return say({"`", src_.substr(at_, end - at_), "`"});
    }

    // Refuses braces that do not pair up, before a missing one makes something else look wrong. The one to blame is the first
    // whose partner is not in line with it.
    void braces() const {
        Parser q(src_);
        std::vector<std::size_t> open;
        std::optional<std::size_t> crooked;
        for (q.next(); q.kind_ != Token::End; q.next()) {
            if (q.is("{")) open.push_back(q.at_);
            if (!q.is("}")) continue;
            if (open.empty()) fail({"this } closes nothing"}, q.at_);
            const std::size_t from = open.back();
            open.pop_back();
            if (!crooked && starts_line(q.at_) && indent(q.at_) != indent(from)) crooked = from;
        }
        if (!open.empty()) fail({"this { is never closed: a } is missing"}, crooked.value_or(open.back()));
    }

    // The blanks at the start of the line that `at` is on.
    std::size_t indent(std::size_t at) const {
        while (at > 0 && look(at - 1) != '\n') --at;
        std::size_t n = 0;
        while (look(at + n) == ' ' || look(at + n) == '\t') ++n;
        return n;
    }

    bool starts_line(std::size_t at) const {
        while (at > 0 && (look(at - 1) == ' ' || look(at - 1) == '\t')) --at;
        return at == 0 || look(at - 1) == '\n';
    }

    // Where the input `called` was declared.
    std::size_t declared(string_view called) const {
        Parser q(src_);
        q.next();
        while (q.kind_ != Token::End) {
            if (q.take("input") && q.word() == called) return q.at_;
            if (q.kind_ != Token::End && q.word() != "input") q.next();
        }
        return 0;
    }

    // A name that the author gives.
    string name(string_view what) {
        const string w(word());
        if (w.empty()) fail({"`", what, "` needs a name of letters, digits and _, not ", found()}, at_);
        if (reserved(w)) fail({"`", w, "` is a word of the language; choose another name"}, at_);
        next();
        return w;
    }

    // ---- amounts ----

    // The digits of the number that is next.
    double number() const {
        double x = 0.0;
        const char* const from = src_.data() + at_;
        const char* const to = src_.data() + digits_;
        const auto [stop, error] = std::from_chars(from, to, x, std::chars_format::fixed);
        // So many digits that it is out of range is too large as well.
        if ((error != std::errc() && error != std::errc::result_out_of_range) || stop != to) fail({found(), " is not a number"}, at_);
        if (error != std::errc()) x = std::numeric_limits<double>::infinity();
        if (x > 1'000'000.0) fail({found(), " is too large; the most is 1000000"}, at_);
        return x;
    }

    // A number, with whether it is in seconds. `time` is what is wanted, for the message.
    std::pair<double, bool> literal(string_view what, bool time) {
        const double x = number();
        const string_view u = unit();
        if (!u.empty() && u != "s") {
            const string why = u == "ms"  ? say({"write seconds: ", brief(x / 1000.0), "s"})
                               : u == "f" ? say({"write seconds: ", brief(x / RATE), "s"})
                                          : "the only unit is s, for seconds";
            fail({found(), ": ", why}, at_);
        }
        if (u.empty() && time) fail({brief(x), " needs a unit: ", what, " is a time, so write ", brief(x), "s for seconds"}, at_);
        const bool seconds = !u.empty();
        next();
        return {x, seconds};
    }

    // A number, an input or a `[sum]`. `what` it is for, and whether that is a time.
    Amount amount(string_view what, bool time) {
        const std::size_t at = at_;
        Amount a{.value = {}, .time = false, .at = at};
        if (take("[")) {
            const std::size_t start = out_.ops.size();
            a.time = sum_of(what, time, 0);
            if (!is("]")) fail({"the sum needs a `]` here, not ", found()}, at_);
            next();
            a.value = packed(start, at);
        } else if (kind_ == Token::Word) {
            const u32 i = input(what);
            a.value = Value::input(i);
            a.time = out_.inputs[i].time;
        } else {
            const bool minus = take("-");
            if (kind_ != Token::Number) fail({what, " needs a ", time ? "time such as 0.5s" : "number", ", not ", found()}, at_);
            const auto [x, seconds] = literal(what, time);
            a.value = Value::of(minus ? -x : x);
            a.time = seconds;
        }
        if (is("%") && a.value.kind == Value::Kind::Number) {
            fail({"write `", brief(a.value.number / 100.0), "` for ", brief(a.value.number), "%"}, at);
        }
        constexpr string_view signs[] = {"+", "-", "*", "/", "(", "%"};
        if (kind_ == Token::Sign && among(text(), signs)) fail({"a sum goes in brackets, as in `[depth / 2]`, so ", found(), " cannot stand here"}, at_);
        if (a.time != time) {
            const string_view given = src_.substr(at, before() - at);
            if (time) fail({what, " is a time, but `", given, "` is a number without a unit"}, at);
            fail({what, " is a number, but `", given, "` is a time"}, at);
        }
        return a;
    }

    // Where the token before the next one ended, near enough for a message: blanks are left out, comments are not.
    std::size_t before() const {
        std::size_t i = at_;
        while (i > 0 && is_blank(look(i - 1))) --i;
        return i;
    }

    u32 input(string_view what) {
        const string_view w = word();
        for (std::size_t i = 0; i < out_.inputs.size(); ++i) {
            if (out_.inputs[i].name != w) continue;
            used_[i] = true;
            next();
            return static_cast<u32>(i);
        }
        Names names;
        for (const core::Input& i : out_.inputs) names.push_back(i.name);
        fail({what, " needs a number or an input, and `", w, "` is neither", hint(w, names)}, at_);
    }

    // Makes a value of the steps from `start` on.
    Value packed(std::size_t start, std::size_t at) {
        std::size_t deep = 0;
        for (std::size_t i = start; i < out_.ops.size(); ++i) {
            deep += out_.ops[i].kind <= Op::Kind::Input ? 1 : static_cast<std::size_t>(-1);
            if (deep > MAX_STACK) fail({"this sum is nested too deeply"}, at);
        }
        if (out_.ops.size() == start + 1) {
            const Op only = out_.ops[start];
            out_.ops.resize(start);
            return only.kind == Op::Kind::Input ? Value::input(only.input) : Value::of(only.number);
        }
        return Value::sum({static_cast<u32>(start), static_cast<u32>(out_.ops.size() - start)});
    }

    // Adds the steps of a sum, and answers whether it is a time. `time` says so for a number that lacks its unit.
    bool sum_of(string_view what, bool time, std::size_t depth) {
        const std::size_t start = out_.ops.size();
        const bool kind = product(what, time, depth);
        while (is("+") || is("-")) {
            const bool add = is("+");
            const std::size_t at = at_;
            next();
            const std::size_t mid = out_.ops.size();
            if (product(what, kind, depth) != kind) fail({"a time and a number cannot be ", add ? "added" : "subtracted"}, at);
            join(start, mid, add ? Op::Kind::Add : Op::Kind::Subtract);
        }
        return kind;
    }

    bool product(string_view what, bool time, std::size_t depth) {
        const std::size_t start = out_.ops.size();
        bool kind = term(what, time, depth);
        while (is("*") || is("/")) {
            const bool times = is("*");
            const std::size_t at = at_;
            next();
            const std::size_t mid = out_.ops.size();
            const bool other = term(what, false, depth);
            if (times && kind && other) fail({"two times cannot be multiplied"}, at);
            if (!times && other && !kind) fail({"a number cannot be divided by a time"}, at);
            kind = times ? kind || other : kind && !other;
            join(start, mid, times ? Op::Kind::Multiply : Op::Kind::Divide);
        }
        return kind;
    }

    bool term(string_view what, bool time, std::size_t depth) {
        if (depth > MAX_DEPTH) fail({"this sum is nested too deeply"}, at_);
        const std::size_t start = out_.ops.size();
        if (take("-")) {
            out_.ops.push_back({.kind = Op::Kind::Number, .number = 0.0});
            const bool kind = term(what, time, depth + 1);
            join(start, start + 1, Op::Kind::Subtract);
            return kind;
        }
        if (take("(")) {
            const bool kind = sum_of(what, time, depth + 1);
            if (!take(")")) fail({"a `)` is missing here, before ", found()}, at_);
            return kind;
        }
        if (kind_ == Token::Number) {
            // Whether it needs a unit shows only when it meets something that has one.
            const auto [x, seconds] = literal(what, false);
            out_.ops.push_back({.kind = Op::Kind::Number, .number = x});
            return seconds;
        }
        if (word() == "min" || word() == "max") {
            const bool least = word() == "min";
            const std::size_t at = at_;
            next();
            if (!take("(")) fail({"write `", least ? "min" : "max", "(A, B)`"}, at_);
            const bool kind = sum_of(what, time, depth + 1);
            if (!take(",")) fail({"a `,` is missing here, before ", found(), ": min and max take two numbers"}, at_);
            const std::size_t mid = out_.ops.size();
            if (sum_of(what, kind, depth + 1) != kind) fail({"a time and a number cannot be compared"}, at);
            if (!take(")")) fail({"a `)` is missing here, before ", found(), ": min and max take two numbers"}, at_);
            join(start, mid, least ? Op::Kind::Min : Op::Kind::Max);
            return kind;
        }
        if (kind_ != Token::Word) fail({"the sum needs a number or an input here, not ", found()}, at_);
        const u32 i = input("the sum");
        out_.ops.push_back({.kind = Op::Kind::Input, .input = i});
        return out_.inputs[i].time;
    }

    // Applies `op` to what starts at `start` and at `mid`, at once if both are plain numbers.
    void join(std::size_t start, std::size_t mid, Op::Kind op) {
        std::vector<Op>& ops = out_.ops;
        const bool plain = mid == start + 1 && ops.size() == mid + 1 && ops[start].kind == Op::Kind::Number && ops[mid].kind == Op::Kind::Number;
        ops.push_back({.kind = op});
        // Dividing by 0 is left for `reach` to find.
        if (plain && !(op == Op::Kind::Divide && ops[mid].number == 0.0)) {
            const double x = sum(std::span(ops).subspan(start), {}, 0.0);
            ops.resize(start);
            ops.push_back({.kind = Op::Kind::Number, .number = x});
        }
    }

    // Calls `f` with each input that `x` reads.
    template <class F>
    void each_input(const Value& x, F&& f) const {
        if (x.kind == Value::Kind::Input) f(x.at.start);
        if (x.kind != Value::Kind::Sum) return;
        for (u32 k = x.at.start; k < x.at.start + x.at.len; ++k) {
            if (out_.ops[k].kind == Op::Kind::Input) f(out_.ops[k].input);
        }
    }

    // Tries `f` with every input that `values` read at several places in its range, always both ends.
    template <class F>
    Reach reach(std::span<const Value> values, std::size_t at, F&& f) const {
        std::vector<u32> used;
        for (const Value& x : values) {
            each_input(x, [&](u32 i) {
                if (std::find(used.begin(), used.end(), i) == used.end()) used.push_back(i);
            });
        }
        if (used.size() > 8) fail({"this depends on ", std::to_string(used.size()), " inputs; the most is 8"}, at);
        constexpr std::size_t PARTS[] = {16, 16, 8, 4, 2, 1, 1, 1, 1};
        const std::size_t parts = PARTS[used.size()];
        std::vector<double> inputs = starts();
        Reach r;
        std::size_t turns = 1;
        for (std::size_t i = 0; i < used.size(); ++i) turns *= parts + 1;
        for (std::size_t turn = 0; turn < turns; ++turn) {
            std::size_t rest = turn;
            for (u32 i : used) {
                const core::Input& in = out_.inputs[i];
                const std::size_t k = rest % (parts + 1);
                rest /= parts + 1;
                inputs[i] = k == parts ? in.high : in.low + (in.high - in.low) * static_cast<double>(k) / static_cast<double>(parts);
            }
            const double x = f(std::span<const double>(inputs));
            if (!std::isfinite(x)) fail({"this divides by 0", when(values, inputs)}, at);
            if (x < r.low) {
                r.low = x;
                r.at_low = inputs;
            }
            if (x > r.high) {
                r.high = x;
                r.at_high = inputs;
            }
        }
        return r;
    }

    std::vector<double> starts() const {
        std::vector<double> out;
        for (const core::Input& i : out_.inputs) out.push_back(i.start);
        return out;
    }

    // ` when depth is 0.9`, for the inputs that `values` read.
    string when(std::span<const Value> values, std::span<const double> inputs) const {
        Texts parts;
        for (u32 i = 0; i < inputs.size(); ++i) {
            bool reads = false;
            for (const Value& x : values) each_input(x, [&](u32 k) { reads = reads || k == i; });
            if (reads) parts.push_back(say({out_.inputs[i].name, " is ", brief(inputs[i], out_.inputs[i].time)}));
        }
        return parts.empty() ? "" : " when " + listed(parts);
    }
    string when(const Amount& a, std::span<const double> inputs) const { return when(std::span(&a.value, 1), inputs); }

    Reach reach_of(const Amount& a) const {
        return reach(std::span(&a.value, 1), a.at, [&](std::span<const double> inputs) { return strict(a.value, out_.ops, inputs); });
    }

    // Refuses an amount that can leave low..high. `least` and `most` say what those are.
    void within(const Amount& a, string_view what, double low, string_view least, double high, string_view most) const {
        const Reach r = reach_of(a);
        const bool steady = a.value.kind == Value::Kind::Number;
        const bool over = r.high > high + 0.000001;
        if (!over && !(r.low < low - 0.000001)) return;
        const string x = brief(over ? r.high : r.low, a.time);
        const string_view limit = over ? most : least;
        if (steady) fail({what, " cannot be ", x, ": ", limit}, a.at);
        fail({what, over ? " goes up to " : " goes down to ", x, when(a, over ? r.at_high : r.at_low), ": ", limit}, a.at);
    }

    // A time that no input may set, because others are worked out from it once: seconds and ticks.
    Seconds fixed(string_view what, bool zero) {
        const Amount a = amount(what, true);
        if (a.value.kind != Value::Kind::Number) {
            fail({what, " cannot follow an input, because other times are worked out from it; write a plain time"}, a.at);
        }
        if (a.value.number == 0.0 && zero) return {0.0, 0};
        playable(a, what);
        return {a.value.number, frames(a.value.number)};
    }

    // Refuses times below one tick and above a day.
    void playable(const Amount& a, string_view what) const {
        within(a, what, 0.5 / RATE, say({"one frame lasts ", brief(1.0 / RATE), "s"}), MAX_SECONDS, say({"the most is a day, ", brief(MAX_SECONDS), "s"}));
    }

    // `for 10s`.
    Seconds length() {
        if (!take("for")) fail({"a pattern says how long it lasts, as in `for 10s`; here is ", found()}, at_);
        return fixed("the length of a pattern", false);
    }

    // `A`, `A -> B` or `A -> B -> C`, each between `low` and `high`, and `over NAME`.
    Motion motion_of(string_view what, double low, string_view least, double high, string_view most) {
        Motion m;
        m.count = 0;
        const std::size_t start = at_;
        do {
            const Amount a = amount(what, false);
            within(a, what, low, least, high, most);
            m.points[m.count++] = a.value;
        } while (m.count < 3 && take("->"));
        if (is("->")) fail({"a motion has at most three points: `A -> B -> C`"}, at_);
        if (word() == "ease") fail({"`ease` goes only with `every A -> B`"}, at_);
        const bool still = m.count == 1;
        m.block = scopes_.back().block;
        if (word() == "over") {
            if (still) fail({"`over` needs a motion, as in `0 -> 0.5 over ...`"}, at_);
            next();
            m.block = around();
        } else if (!still && scopes_.back().open) {
            fail({"nobody knows how long `usually` lasts, so a motion cannot fit it; put this in an `every`, or add `over NAME`"}, start);
        }
        if (still) m.block = core::NONE;
        return m;
    }

    // The pattern around this place that `over` names.
    u32 around() {
        Names names;
        for (const Scope& s : scopes_) {
            if (s.name.empty()) continue;
            if (s.name == word()) {
                next();
                return s.block;
            }
            names.push_back(s.name);
        }
        fail({"`over` needs the name of a pattern around it (", listed(names), "), not ", found()}, at_);
    }

    // ---- blocks ----

    // What stands between `{` and `}`. The scope is open already, and is closed here.
    Seen body() {
        const std::size_t opened = at_;
        if (!take("{")) fail({"a `{` is missing here, before ", found()}, at_);
        if (scopes_.size() > MAX_DEPTH) fail({"blocks can stand at most ", std::to_string(MAX_DEPTH), " deep inside each other"}, opened);
        Seen seen;
        // The last thing that draws, and what the words of the statement just before were, in case the next one is misspelt.
        string_view last;
        std::span<const string_view> more;
        while (!is("}")) {
            const string_view w = word();
            const std::size_t at = at_;
            Seen one;
            const bool thing = among(w, THINGS);
            if (thing) {
                one = line(w);
            } else if (w == "every") {
                one = every();
            } else if (w == "pattern") {
                one = steps();
            } else if (w == "usually" || w == "sometimes") {
                one = sometimes();
            } else if (w == "input") {
                declare(!last.empty());
                continue;
            } else {
                stranger(w, more);
            }
            if (one.solid && seen.draws) {
                fail({"this picture hides the `", last, "` above it, because later lines are drawn on top: move it up, or give it `opacity` or `fade`"}, *one.solid);
            }
            if (one.draws) last = w;
            seen.draws = seen.draws || one.draws;
            if (one.solid) seen.solid = one.solid;
            seen.lines += one.lines;
            if (seen.lines > MAX_LINES) {
                fail({"this is more than can be on screen at once: the most is ", std::to_string(MAX_LINES),
                      " of `image`, `word`, `caption`, `subtext` and `spiral` together"},
                     at);
            }
            more = thing ? options_of(w) : std::span<const string_view>();
        }
        next();
        out_.blocks[scopes_.back().block].end = static_cast<u32>(out_.blocks.size());
        scopes_.pop_back();
        return seen;
    }

    static std::span<const string_view> options_of(string_view thing) {
        if (thing == "image") return OF_IMAGE;
        if (thing == "spiral") return OF_SPIRAL;
        return OF_WORD;
    }

    // Says why something that starts no statement cannot stand here.
    [[noreturn]] void stranger(string_view w, std::span<const string_view> more) const {
        if (is(";")) fail({"no `;` is needed; leave it out"}, at_);
        if (w == "then") fail({"`then` joins two patterns: `pattern a for 2s { ... } then pattern b for 1s { ... }`"}, at_);
        Names words(std::begin(THINGS), std::end(THINGS));
        words.insert(words.end(), std::begin(BLOCKS), std::end(BLOCKS));
        const string all = listed(words);
        words.insert(words.end(), more.begin(), more.end());
        if (reserved(w)) fail({"`", w, "` cannot stand here; a block holds ", all}, at_);
        const string near = w.empty() ? "" : hint(w, words);
        if (!near.empty()) fail({"`", w, "` is not known", near}, at_);
        const string options = more.empty() ? "" : "; the line before it takes " + listed(more);
        fail({found(), " is not known here", options, "; a block holds ", all}, at_);
    }

    u32 add(Block b) {
        out_.blocks.push_back(std::move(b));
        return static_cast<u32>(out_.blocks.size() - 1);
    }

    Seen pattern(const string& called, double seconds, u32 ticks) {
        for (const Scope& s : scopes_) {
            if (s.name == called) fail({"the pattern around this one is called `", called, "` too"}, at_);
        }
        const u32 block = add({.name = called, .length = ticks});
        scopes_.push_back({.block = block, .name = called, .low = ticks, .high = ticks, .seconds = seconds});
        return body();
    }

    // `input depth 0..0.9 = 0.4`.
    void declare(bool late) {
        if (scopes_.size() > 1 || late || out_.blocks.size() > 1) fail({"inputs come first in the outermost pattern"}, at_);
        next();
        const std::size_t at = at_;
        const string called = name("input");
        for (const core::Input& i : out_.inputs) {
            if (i.name == called) fail({"there already is an input `", called, "`"}, at);
        }
        const auto [low, time] = plain(false);
        if (!take("..")) fail({"an input needs its range, as in `input ", called, " 0..1 = 0.5`; here is ", found()}, at_);
        std::size_t from = at_;
        const auto [high, high_time] = plain(time);
        if (high_time != time) fail({"both ends of the range need the same unit"}, from);
        if (high <= low) fail({"the range has to rise: ", brief(low, time), "..", brief(high, time), " does not"}, from);
        if (!take("=")) fail({"an input needs a value to start at, as in `= ", brief(low, time), "`; here is ", found()}, at_);
        from = at_;
        const auto [start, start_time] = plain(time);
        if (start_time != time) fail({"the value to start at needs the unit of the range"}, from);
        if (start < low || start > high) fail({brief(start, time), " is outside the range ", brief(low, time), "..", brief(high, time)}, from);
        out_.inputs.push_back({called, low, high, start, time});
        used_.push_back(false);
    }

    std::pair<double, bool> plain(bool time) {
        const bool minus = take("-");
        if (kind_ != Token::Number) fail({"an input needs plain numbers here, not ", found()}, at_);
        const auto [x, seconds] = literal("this input", time);
        return {minus ? -x : x, seconds};
    }

    // `every 0.5s [after 0.2s] { ... }` and `every 0.3s -> 0.1s [ease early] { ... }`.
    Seen every() {
        const std::size_t start = at_;
        next();
        if (kind_ == Token::Number && counted()) {
            fail({"`every ", text(), "` goes with `anim`, `word`, `caption` or `subtext`; a block needs a time, as in `every 0.5s {`"}, at_);
        }
        if (kind_ == Token::Number && digits_ == end_) {
            fail({text(), " needs a unit: write `every ", text(), "s {` for seconds; a count is written `every 4th`"}, at_);
        }
        const Amount a = amount("`every`", true);
        playable(a, "`every`");
        const Scope& owner = scopes_.back();
        const u32 low = owner.low;
        Block b;
        Scope mine;
        if (is("->")) {
            const std::size_t from = at_;
            if (owner.open || low != owner.high) fail({"a speed-up needs a block whose length is fixed"}, from);
            std::vector<double> ends{steady(a)};
            while (ends.size() < 3 && take("->")) {
                const Amount x = amount("`every`", true);
                playable(x, "`every`");
                ends.push_back(steady(x));
            }
            if (is("->")) fail({"a motion has at most three points: `A -> B -> C`"}, at_);
            const bool early = take("ease");
            if (early && !take("early")) fail({"write `ease early`, or leave `ease` out for an even change; here is ", found()}, at_);
            const std::vector<u32> cuts = speed_up(ends, early, low);
            if (cuts.size() < 2) fail({"the block lasts ", brief_ticks(low), "s, too short to go from the first length to the last"}, from);
            if (out_.cuts.size() + cuts.size() > MAX_CUTS) {
                fail({"this makes ", std::to_string(cuts.size()), " cuts, and a pattern can have ", std::to_string(MAX_CUTS)}, from);
            }
            b.cuts = {static_cast<u32>(out_.cuts.size()), static_cast<u32>(cuts.size())};
            b.length = cuts[0];
            const auto [least, most] = std::minmax_element(cuts.begin(), cuts.end());
            mine.low = *least;
            mine.high = *most;
            out_.cuts.insert(out_.cuts.end(), cuts.begin(), cuts.end());
        } else {
            const Reach r = reach_of(a);
            const bool number = a.value.kind == Value::Kind::Number;
            mine.low = frames(r.low);
            mine.high = frames(r.high);
            if (mine.high > low && !(number && r.high <= owner.seconds)) {
                const string what = number ? say({"`every ", brief(r.high), "s` is"}) : say({"`every` goes up to ", brief(r.high), "s", when(a, r.at_high), ","});
                fail({what, " longer than its block, which lasts ", brief_ticks(low), "s"}, a.at);
            }
            if (number) {
                mine.seconds = a.value.number;
                mine.low = fitted(mine.seconds, mine.low, owner.seconds, low);
                mine.high = mine.low;
                b.length = mine.low;
            } else {
                b.pace = a.value;
                b.length = std::clamp(frames(strict(a.value, out_.ops, starts())), mine.low, mine.high);
            }
        }
        if (word() == "ease") fail({"`ease` needs a speed-up, as in `every 0.5s -> 0.1s ease early`"}, at_);
        if (word() == "after") {
            const std::size_t from = at_;
            if (mine.seconds == 0.0) fail({"`after` needs an `every` whose length is fixed, or the two would drift apart"}, from);
            next();
            const auto [x, wait] = fixed("`after`", false);
            if (x >= mine.seconds || wait >= b.length) {
                fail({"`after ", brief(x), "s` has to be shorter than its `every ", brief(mine.seconds), "s`"}, from);
            }
            b.after = wait;
        }
        const std::size_t before_it = out_.blocks.size();
        mine.block = add(std::move(b));
        scopes_.push_back(std::move(mine));
        const Seen seen = body();
        if (!seen.draws && out_.blocks.size() == before_it + 1) fail({"this `every` is empty, so it does nothing"}, start);
        return seen;
    }

    static double steady(const Amount& a) {
        if (a.value.kind != Value::Kind::Number) {
            fail({"the lengths of a speed-up cannot follow an input, because the cuts are worked out from them once"}, a.at);
        }
        return a.value.number;
    }

    // `pattern a for 2s { ... } then pattern b for 1s { ... }`, or just one.
    Seen steps() {
        const std::size_t start = at_;
        const std::vector<double> all = ahead();
        const u32 low = scopes_.back().low;
        const double seconds = scopes_.back().seconds;
        const bool open = scopes_.back().open;
        if (low != scopes_.back().high) fail({"a pattern inside another block needs one whose length is fixed; this one's varies"}, start);
        double total = 0.0;
        std::uint64_t round = 0;
        std::vector<u32> lengths;
        for (double x : all) {
            total += x;
            lengths.push_back(frames(x));
            round += lengths.back();
        }
        if (!all.empty()) {
            const double times = std::round(seconds / total);
            if (times >= 1.0 && std::abs(times * total - seconds) < 0.000001) {
                // As with `every`, but shared out among the steps.
                const u32 whole = fitted(total, static_cast<u32>(std::min<std::uint64_t>(round, UINT32_MAX)), seconds, low);
                u32 from = 0;
                double so_far = 0.0;
                for (std::size_t i = 0; i < all.size(); ++i) {
                    so_far += all[i];
                    const u32 to = std::max(static_cast<u32>(std::round(whole * so_far / total)), from + 1);
                    lengths[i] = to - from;
                    from = to;
                }
            } else if (round > low || (!open && low % round != 0)) {
                const bool one = all.size() == 1;
                const string what = one ? "this pattern takes" : say({"these ", std::to_string(all.size()), " steps take"});
                const double block = low / RATE;
                const double fits = std::floor(block / total);
                const string advice = open         ? ""
                                      : fits < 1.0 ? say({"; make the block ", brief(total), "s"})
                                                   : say({"; make the block ", brief(total * fits), "s or ", brief(total * (fits + 1.0)), "s"});
                fail({what, " ", brief(total), "s", one ? "" : " in all", ", which does not go evenly into the block of ", brief(block), "s", advice}, start);
            }
        }
        const u32 node = all.size() > 1 ? add({.kind = BlockKind::Steps}) : core::NONE;
        Seen seen;
        std::size_t i = 0;
        do {
            if (word() != "pattern") fail({"`then` is followed by another pattern, as in `then pattern b for 1s {`, not ", found()}, at_);
            next();
            const string called = name("pattern");
            const auto [x, n] = length();
            const Seen one = pattern(called, x, i < lengths.size() ? lengths[i] : n);
            seen.solid = i == 0 || seen.solid ? one.solid : std::nullopt;
            seen.draws = seen.draws || one.draws;
            seen.lines = std::max(seen.lines, one.lines);
            ++i;
        } while (take("then"));
        if (node != core::NONE) out_.blocks[node].end = static_cast<u32>(out_.blocks.size());
        return seen;
    }

    // How long the patterns from here on last that `then` joins, in seconds. What cannot be read is left for later to refuse.
    std::vector<double> ahead() const {
        Parser q(src_);
        q.kind_ = kind_;
        q.at_ = at_;
        q.end_ = end_;
        q.digits_ = digits_;
        std::vector<double> out;
        while (q.take("pattern")) {
            if (q.kind_ != Token::Word) return {};
            q.next();
            if (!q.take("for") || q.kind_ != Token::Number || q.unit() != "s") return {};
            double x = 0.0;
            std::from_chars(src_.data() + q.at_, src_.data() + q.digits_, x, std::chars_format::fixed);
            if (x < 0.5 / RATE || x > MAX_SECONDS) return {};
            q.next();
            if (!q.is("{")) return {};
            std::size_t deep = 0;
            while (q.kind_ != Token::End) {
                if (q.is("{")) ++deep;
                if (q.is("}")) --deep;
                if (deep == 0) break;
                q.next();
            }
            if (deep > 0) return {};
            q.next();
            out.push_back(x);
            if (!q.take("then")) break;
        }
        return out;
    }

    // `usually { ... } sometimes chance C every T for T [apart T] { ... }`; the first half can be left out.
    Seen sometimes() {
        const u32 low = scopes_.back().low;
        const u32 node = add({.kind = BlockKind::Chance});
        const u32 usual = add({});
        out_.blocks[usual].end = usual + 1;
        Seen first;
        if (take("usually")) {
            scopes_.push_back({.block = usual, .low = low, .high = low, .open = true});
            first = body();
            if (word() != "sometimes") fail({"`usually { ... }` is followed by `sometimes`, not ", found()}, at_);
        }
        const std::size_t start = at_;
        next();
        std::optional<Chance> chance;
        std::optional<Seconds> every, hold, apart;
        const auto once = [&](bool given, string_view w) {
            if (given) fail({"`", w, "` is given twice"}, at_);
        };
        // Not longer than the block it is in.
        const auto inside = [&](string_view w, std::size_t at) {
            next();
            const Seconds s = fixed(say({"`", w, "`"}), false);
            if (s.second > low) {
                fail({"`", w, " ", brief(s.first), "s` is longer than the block it is in, which lasts ", brief_ticks(low), "s"}, at);
            }
            return s;
        };
        while (!is("{")) {
            const std::size_t at = at_;
            const string_view w = word();
            if (w == "chance") {
                once(chance.has_value(), w);
                chance = chance_of();
            } else if (w == "every") {
                once(every.has_value(), w);
                every = inside(w, at);
            } else if (w == "for") {
                once(hold.has_value(), w);
                hold = inside(w, at);
            } else if (w == "apart") {
                once(apart.has_value(), w);
                next();
                apart = fixed("`apart`", true);
            } else {
                constexpr string_view words[] = {"chance", "every", "for", "apart"};
                fail({"`sometimes` takes chance, every, for and apart, and then a {; here is ", found(), w.empty() ? "" : hint(w, words)}, at);
            }
        }
        if (!chance) fail({"`sometimes` needs `chance`: how likely it is, as in `chance 1/12`"}, start);
        if (!every) fail({"`sometimes` needs `every`: how often to try, as in `every 0.5s`"}, start);
        if (!hold) fail({"`sometimes` needs `for`: how long it lasts, as in `for 0.8s`"}, start);
        out_.blocks[node].chance = *chance;
        out_.blocks[node].every = every->second;
        out_.blocks[node].apart = apart ? apart->second : 0;
        const u32 some = add({.length = hold->second});
        scopes_.push_back({.block = some, .low = hold->second, .high = hold->second, .seconds = hold->first});
        const Seen second = body();
        out_.blocks[node].end = static_cast<u32>(out_.blocks.size());
        if (!first.draws && !second.draws) fail({"this `sometimes` is empty, so it does nothing"}, start);
        return {.draws = true, .solid = first.solid ? second.solid : std::nullopt, .lines = std::max(first.lines, second.lines)};
    }

    // `chance 0.25`, `chance words` or `chance 1/rarity`.
    Chance chance_of() {
        next();
        if (kind_ == Token::Number && text() == "1" && look(end_) == '/') {
            next();
            next();
            const Amount a = amount("`chance 1/`", false);
            within(a, "`chance 1/`", 0.0, "it is one chance in so many, and 0 is never", std::numeric_limits<double>::infinity(), "");
            return {.value = a.value, .one_in = true};
        }
        const Amount a = amount("`chance`", false);
        within(a, "`chance`", 0.0, "0 is never", 1.0, "1 is always");
        return {.value = a.value};
    }

    // ---- lines ----

    // `4th`: the number in it.
    u32 nth() {
        const double x = number();
        const u32 n = static_cast<u32>(x);
        if (n == 0 || n != x) fail({found(), " does not count anything; write 2nd, 3rd, 4th or more"}, at_);
        next();
        return n;
    }

    // Whether the next token, a number, is one such as `4th`.
    bool counted() const { return among(unit(), ORDINALS); }

    // Whether `every` and a count such as `4th` are next.
    bool counts() const {
        if (word() != "every") return false;
        std::size_t i = end_;
        while (look(i) == ' ' || look(i) == '\t') ++i;
        if (!is_digit(look(i))) return false;
        while (is_digit(look(i)) || look(i) == '.') ++i;
        std::size_t end = i;
        while (is_word(look(end))) ++end;
        return among(src_.substr(i, end - i), ORDINALS);
    }

    // Something on screen: `image`, `word`, `caption`, `subtext` or `spiral`, and its options in any order.
    Seen line(string_view what) {
        const std::size_t start = at_;
        next();
        Line l;
        l.kind = static_cast<LineKind>(std::find(std::begin(THINGS), std::end(THINGS), what) - std::begin(THINGS));
        l.block = scopes_.back().block;
        const std::span<const string_view> words = options_of(what);
        Names given;
        while (true) {
            const std::size_t at = at_;
            const string_view w = word();
            // `every 0.5s {` starts a block; `every 4th` belongs here.
            if (w == "every" && !counts()) break;
            if (!among(w, words)) {
                if (w == "every" && what == "image") fail({"to let every fourth picture move, write `anim every 4th`"}, at);
                if (w == "every") fail({"a spiral is always there, so `every` cannot count it"}, at);
                if (among(w, OF_IMAGE) || among(w, OF_WORD) || among(w, OF_SPIRAL)) {
                    fail({"`", what, "` takes no `", w, "`; it takes ", listed(words)}, at);
                }
                break;
            }
            if (among(w, given)) fail({"`", w, "` is given twice"}, at);
            given.push_back(w);
            if (w == "chance") {
                l.chance = chance_of();
                continue;
            }
            next();
            constexpr string_view NORMAL = "0 is normal size";
            constexpr string_view CLOSE = "1 is as close as it gets";
            if (w == "from") l.side = side();
            if (w == "zoom") l.zoom = motion_of("`zoom`", 0.0, NORMAL, 1.0, CLOSE);
            if (w == "approach") l.approach = motion_of("`approach`", 0.0, NORMAL, 1.0, CLOSE);
            if (w == "opacity") l.opacity = motion_of("`opacity`", 0.0, "0 is invisible", 1.0, "1 is solid");
            if (w == "speed") l.speed = motion_of("`speed`", -100.0, "the least is -100", 100.0, "the most is 100");
            if (w == "every") l.nth = nth();
            if (w == "fade") l.fade = fade(at);
            if (w == "show") l.show = show(at);
            if (w == "anim") {
                l.moves = true;
                if (counts()) {
                    next();
                    l.nth = nth();
                }
            }
        }
        if (l.kind == LineKind::Image) near_enough(l, start);
        if (l.kind != LineKind::Spiral) out_.blocks[l.block].enters = true;
        const bool solid = l.kind == LineKind::Image && l.opacity.is(1.0) && !l.fade && !l.show;
        out_.lines.push_back(std::move(l));
        return {.draws = true, .solid = solid ? std::optional(start) : std::nullopt, .lines = 1};
    }

    Side side() {
        const std::size_t at = at_;
        if (take("either")) {
            if (!take("theme")) fail({"write `from either theme`; here is ", found()}, at_);
            return Side::Either;
        }
        if (!take("theme")) fail({"write `from theme 1`, `from theme 2` or `from either theme`; here is ", found()}, at);
        const string_view n = text();
        if (n != "1" && n != "2") fail({"two themes play at a time, so write `theme 1` or `theme 2`, not ", found()}, at_);
        next();
        return n == "1" ? Side::One : Side::Two;
    }

    // Refuses a picture that `approach` and `zoom` together bring closer than the screen, where nothing of it would show.
    void near_enough(const Line& l, std::size_t at) const {
        if (l.approach.is(0.0)) return;
        std::vector<Value> values;
        for (const Motion* m : {&l.approach, &l.zoom}) values.insert(values.end(), m->points, m->points + m->count);
        const Reach r = reach(values, at, [&](std::span<const double> inputs) {
            double most = 0.0;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    // On one clock they are always equally far.
                    if (l.approach.block == l.zoom.block && i != j) continue;
                    most = std::max(most, motion(l.approach, out_.ops, inputs, i / 2.0) + motion(l.zoom, out_.ops, inputs, j / 2.0));
                }
            }
            return most;
        });
        if (r.high > 1.000001) {
            fail({"`approach` and `zoom` together go up to ", brief(r.high), when(values, r.at_high), ": 1 is as close as it gets"}, at);
        }
    }

    // `fade in 0.1s hold 0.2s out 0.1s`.
    Fade fade(std::size_t at) {
        const Scope& s = scopes_.back();
        if (s.open) fail({"nobody knows how long `usually` lasts, so a fade cannot fit it; put this in an `every`"}, at);
        if (!take("in")) fail({"write `fade in 0.1s out 0.1s`; here is ", found()}, at_);
        const auto [a, rise] = fixed("`in`", false);
        std::optional<Seconds> hold;
        if (take("hold")) hold = fixed("`hold`", true);
        if (!take("out")) fail({"a fade also needs `out`, as in `fade in 0.1s out 0.1s`; here is ", found()}, at_);
        const auto [c, fall] = fixed("`out`", false);
        const auto [b, stay] = hold.value_or(Seconds{0.0, 0});
        if (std::uint64_t{rise} + stay + fall > s.low && a + b + c > s.seconds + 0.000001) {
            fail({"this fade takes ", brief(a + b + c), "s, longer than its block, which lasts ", brief_ticks(s.low), "s", s.low == s.high ? "" : " at the least"}, at);
        }
        return {.rise = rise, .hold = hold ? std::optional(stay) : std::nullopt, .fall = fall};
    }

    // `show 0..0.25`.
    std::pair<double, double> show(std::size_t at) {
        const Scope& s = scopes_.back();
        if (s.open) fail({"nobody knows how long `usually` lasts, so it has no parts to show in; put this in an `every`"}, at);
        const double a = part();
        if (!take("..")) fail({"`show` needs two parts of its block, as in `show 0..0.25` for the first quarter; here is ", found()}, at_);
        const double b = part();
        if (a >= b) fail({"`show ", brief(a), "..", brief(b), "` ends before it starts"}, at);
        for (std::uint64_t n = s.low; n <= s.high; ++n) {
            const double ticks = static_cast<double>(n);
            // The first tick at or after `a` has to come before `b`.
            if (std::ceil(a * ticks) / ticks >= b) {
                fail({"`show ", brief(a), "..", brief(b), "` is too short to see: it falls between two frames of its block when that lasts ",
                      brief(ticks / RATE), "s"},
                     at);
            }
            // From here on there always is one.
            if ((b - a) * ticks >= 1.0) break;
        }
        return {a, b};
    }

    double part() {
        const Amount a = amount("`show`", false);
        if (a.value.kind != Value::Kind::Number) fail({"`show` takes plain numbers"}, a.at);
        within(a, "`show`", 0.0, "0 is the start of the block", 1.0, "1 is its end");
        return a.value.number;
    }

    string_view src_;
    // The next token.
    Token kind_ = Token::End;
    std::size_t at_ = 0;
    std::size_t end_ = 0;
    // Where its digits end, if it is a number.
    std::size_t digits_ = 0;
    std::vector<Scope> scopes_;
    core::Pattern out_;
    std::vector<bool> used_;
};

}  // namespace

bool reserved(string_view w) {
    return among(w, THINGS) || among(w, BLOCKS) || among(w, OF_IMAGE) || among(w, OF_WORD) || among(w, OF_SPIRAL) || among(w, OTHERS);
}

std::optional<core::Pattern> read(string_view source, Error& why) {
    try {
        return Parser(source).parse();
    } catch (const Fault& fault) {
        const string_view above = source.substr(0, fault.at);
        const std::size_t line = above.rfind('\n');
        why.message = fault.message;
        why.line = 1 + static_cast<std::size_t>(std::count(above.begin(), above.end(), '\n'));
        why.col = 1 + above.size() - (line == string_view::npos ? 0 : line + 1);
        return std::nullopt;
    }
}

}  // namespace lang
