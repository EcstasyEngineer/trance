// Reads and writes JSON as Blood's std.json does, down to where a mistake is said to be: next/golden/settings.txt and wire.txt.
//
// Types are read straight from the text, field by field, with the lists of fields in core/show.h. The first mistake ends the reading.
#include "json/json.h"

#include <charconv>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace core {

namespace {

// What is said besides settings. The same kind of list as in core/show.h, without the meanings.
template <class F>
void each_field(const Note*, F&& f) {
    f("file", &Note::file);
    f("line", &Note::line);
    f("col", &Note::col);
    f("text", &Note::text);
}
template <class F>
void each_field(const Now*, F&& f) {
    f("folder", &Now::folder);
    f("file", &Now::file);
    f("pattern", &Now::pattern);
    f("held", &Now::held);
    f("themes", &Now::themes);
    f("loading", &Now::loading);
    f("headset", &Now::headset);
    f("late", &Now::late);
    f("found_themes", &Now::found_themes);
    f("found_patterns", &Now::found_patterns);
    f("inputs", &Now::inputs);
    f("changed", &Now::changed);
    f("notes", &Now::notes);
}
template <class F>
void each_field(const reply::Look*, F&& f) {
    f("show", &reply::Look::show);
    f("now", &reply::Look::now);
}

// A dial's numbers are in an object of their own.
struct Bounds {
    float low = 0, high = 0, start = 0, now = 0, goal = 0;
};
struct WireDial {
    std::string name;
    Bounds at;
    bool time = false;
};
template <class F>
void each_field(const Bounds*, F&& f) {
    f("low", &Bounds::low);
    f("high", &Bounds::high);
    f("start", &Bounds::start);
    f("now", &Bounds::now);
    f("goal", &Bounds::goal);
}
template <class F>
void each_field(const WireDial*, F&& f) {
    f("name", &WireDial::name);
    f("at", &WireDial::at);
    f("time", &WireDial::time);
}

// Settings refuse names they do not know. In answers they come from a newer player, and are passed over.
template <class T>
inline constexpr bool STRICT = !std::is_same_v<T, Note> && !std::is_same_v<T, Now> && !std::is_same_v<T, reply::Look> && !std::is_same_v<T, Bounds> && !std::is_same_v<T, WireDial>;

// What people read for a type, as Blood names it.
constexpr std::string_view called(const Show*) { return "Show"; }
constexpr std::string_view called(const Theme*) { return "Theme"; }
constexpr std::string_view called(const PatternChoice*) { return "Pattern"; }
constexpr std::string_view called(const Spiral*) { return "Spiral"; }
constexpr std::string_view called(const Words*) { return "Words"; }
constexpr std::string_view called(const Tone*) { return "Tone"; }
constexpr std::string_view called(const Sound*) { return "SoundText"; }
constexpr std::string_view called(const Screen*) { return "Screen"; }
constexpr std::string_view called(const Turn*) { return "Turn"; }
constexpr std::string_view called(const void*) { return "an object"; }

enum class Token : std::uint8_t { End, Text, Number, True, False, Null, Open, Close, OpenList, CloseList, Comma, Colon, Missing, Other };

constexpr std::string_view VALUE = "a JSON value";
constexpr std::string_view TEXT = "str";
constexpr int DEEPEST = 128;

std::string_view found_in_words(Token t) {
    switch (t) {
        case Token::End: return "the end of the file";
        case Token::Text: return "text";
        case Token::Number: return "a number";
        case Token::True:
        case Token::False: return "true or false";
        case Token::Null: return "null";
        case Token::Open: return "\"{\"";
        case Token::Close: return "\"}\"";
        case Token::OpenList: return "\"[\"";
        case Token::CloseList: return "\"]\"";
        case Token::Comma: return "a comma";
        case Token::Colon: return "a colon";
        case Token::Missing: return "nothing";
        case Token::Other: break;
    }
    return "something else";
}

bool digit(char c) { return c >= '0' && c <= '9'; }
bool space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

template <class T>
struct IsNamed : std::false_type {};
template <class T>
struct IsNamed<Named<T>> : std::true_type {};
template <class T>
struct IsList : std::false_type {};
template <class T>
struct IsList<std::vector<T>> : std::true_type {};

class Reader {
public:
    explicit Reader(std::string_view text) : s_(text) {}

    // Everything has to be read by now.
    bool done() {
        const Seen t = look();
        return t.kind == Token::End || fail(t.at, "the end of the input", t.kind);
    }

    Misread why() const {
        std::string text;
        if (range_ && found_ == Token::Number) {
            text = "\"" + field_ + "\" goes from " + std::to_string(static_cast<int>(range_->low)) + " to " + std::to_string(static_cast<int>(range_->high));
        } else {
            if (named_) text = "\"" + field_ + "\": ";
            text += "expected ";
            text += expected_;
            text += ", found ";
            text += found_in_words(found_);
        }
        return {bad_at_, std::move(text)};
    }

    template <class T>
    bool read(T& to, const Range* range = nullptr) {
        if constexpr (std::is_same_v<T, bool>) {
            Seen t;
            if (!value(t)) return false;
            if (t.kind != Token::True && t.kind != Token::False) return fail(t.at, "bool", t.kind);
            to = t.kind == Token::True;
            at_ = t.end;
            return true;
        } else if constexpr (std::is_same_v<T, float>) {
            return read_float(to, range);
        } else if constexpr (std::is_integral_v<T>) {
            std::uint64_t x = 0;
            if (!read_whole(x, sizeof(T) == 4 ? UINT32_MAX : UINT64_MAX, range)) return false;
            to = static_cast<T>(x);
            return true;
        } else if constexpr (std::is_enum_v<T>) {
            const auto names = names_of(T{});
            const std::size_t which = choice(names.data(), names.size(), called(static_cast<const T*>(nullptr)));
            if (which == NONE_OF_THEM) return false;
            to = static_cast<T>(which);
            return body_ == Body::None || (empty_body() && close());
        } else if constexpr (std::is_same_v<T, std::string>) {
            return read_string(to);
        } else if constexpr (std::is_same_v<T, Json>) {
            return read_any(to);
        } else if constexpr (std::is_same_v<T, Dial>) {
            WireDial d;
            if (!object(d)) return false;
            to = {std::move(d.name), d.at.low, d.at.high, d.at.start, d.at.now, d.at.goal, d.time};
            return true;
        } else if constexpr (IsNamed<T>::value) {
            to.clear();
            return members([&](std::string& name) {
                typename T::value_type::second_type one{};
                if (!read(one)) return false;
                // The last one counts, in the place of the first.
                for (auto& [there, old] : to) {
                    if (there == name) {
                        old = std::move(one);
                        return true;
                    }
                }
                to.emplace_back(std::move(name), std::move(one));
                return true;
            });
        } else if constexpr (IsList<T>::value) {
            to.clear();
            Seen t;
            if (!value(t)) return false;
            if (t.kind != Token::OpenList) return fail(t.at, "a list", t.kind);
            at_ = t.end;
            if (!deeper(t.at)) return false;
            if (look().kind == Token::CloseList) {
                at_ = look().end;
            } else {
                for (;;) {
                    typename T::value_type one{};
                    if (!read(one)) return false;
                    to.push_back(std::move(one));
                    t = look();
                    if (t.kind != Token::Comma && t.kind != Token::CloseList) return fail_sign(t.at, "`,` or `]`", t.kind);
                    at_ = t.end;
                    if (t.kind == Token::CloseList) break;
                }
            }
            --depth_;
            return true;
        } else {
            return object(to);
        }
    }

    // `"name"` or `{"name":` with something after it. The number of the name in `names`.
    std::size_t choice(const std::string_view* names, std::size_t count, std::string_view type) {
        Seen t;
        if (!value(t)) return NONE_OF_THEM;
        const std::size_t start = t.at;
        std::string name;
        body_ = Body::None;
        if (t.kind == Token::Open) {
            at_ = t.end;
            if (!key(name)) {
                raw_ = found_ == Token::End || found_ == Token::Other;
                return NONE_OF_THEM;
            }
            body_ = Body::Object;
        } else if (t.kind != Token::Text) {
            fail(t.at, type, t.kind);
            return NONE_OF_THEM;
        } else if (!read_string(name)) {
            return NONE_OF_THEM;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (names[i] != name) continue;
            return body_ == Body::None || colon() ? i : NONE_OF_THEM;
        }
        fail(start, type, Token::Text);
        return NONE_OF_THEM;
    }
    static constexpr std::size_t NONE_OF_THEM = SIZE_MAX;

    bool with_body() const { return body_ == Body::Object; }

    // What follows the name of something that has nothing to say.
    bool empty_body() {
        return fields("nothing", [](std::string_view, std::size_t, auto&&) { return Field::Unknown; });
    }

    // The end of the object that `choice` opened.
    bool close() {
        const Seen t = look();
        if (t.kind != Token::Close) return fail(t.at, "`}`", t.kind);
        at_ = t.end;
        return true;
    }

    enum class Field : std::uint8_t { Unknown, Read, Failed };

    // An object. `f(name)` reads the value of a member it knows.
    template <class F>
    bool fields(std::string_view type, F&& f, bool strict = false) {
        Seen t;
        if (!value(t)) return false;
        if (t.kind != Token::Open) return fail(t.at, type, t.kind);
        at_ = t.end;
        if (!deeper(t.at)) return false;
        std::string name;
        const std::optional<Late> outside = std::move(late_);
        late_.reset();
        for (bool first = true;; first = false) {
            const std::size_t before = at_;
            t = look();
            if (t.kind == Token::Close) {
                at_ = t.end;
                break;
            }
            if (first ? !quoted(t.at) : t.kind != Token::Comma) {
                if (t.kind == Token::End || t.kind == Token::Other) return fail(t.at, VALUE, t.kind);
                return fail_sign(before, "a key or `}`", t.kind);
            }
            if (!first) at_ = t.end;
            const std::size_t at = json::skip_space(s_, at_);
            if (!key(name)) return false;
            const std::size_t after = at_;
            t = look();
            // A name that is not known is worth more than what is wrong behind it.
            const Field known = f(name, at, [&] { return field_colon(after); });
            if (known == Field::Failed) {
                if (!named_ && !raw_) {
                    named_ = true;
                    field_ = name;
                }
                return false;
            }
            if (late_ && late_->field.empty()) late_->field = name;
            if (known == Field::Unknown) {
                if (strict) return fail_field(at, "a known field", name);
                Json skipped;
                if (!field_colon(after) || !read_any(skipped)) return false;
            }
        }
        --depth_;
        if (late_) {
            fail(late_->at, "", Token::Number);
            field_ = late_->field;
            named_ = true;
            range_ = &(limits_ = late_->range);
            return false;
        }
        late_ = outside;
        return true;
    }
    bool fail_field(std::size_t at, std::string_view expected, std::string_view name) {
        fail(at, expected, Token::Text);
        named_ = true;
        field_ = name;
        return false;
    }
    // Something that has to be there and is not.
    bool missing(std::string_view name, std::string_view type) {
        fail(0, type, Token::Missing);
        named_ = true;
        field_ = name;
        return false;
    }

private:
    struct Seen {
        Token kind = Token::End;
        std::size_t at = 0, end = 0;
    };
    enum class Body : std::uint8_t { None, Object };

    bool fail(std::size_t at, std::string_view expected, Token found) {
        bad_at_ = at;
        expected_ = expected;
        found_ = found;
        named_ = false;
        range_ = nullptr;
        raw_ = expected == VALUE;
        return false;
    }
    // Something wrong with the braces, commas and names themselves, for which no field is to blame.
    bool fail_sign(std::size_t at, std::string_view expected, Token found) {
        fail(at, expected, found);
        raw_ = true;
        return false;
    }

    bool deeper(std::size_t at) {
        if (++depth_ <= DEEPEST) return true;
        return fail(at, "at most 128 levels of nesting", s_[at] == '{' ? Token::Open : Token::OpenList);
    }

    bool quoted(std::size_t at) const { return at < s_.size() && s_[at] == '"'; }

    // The next token, without taking it.
    Seen look() const {
        Seen t;
        t.at = t.end = json::skip_space(s_, at_);
        if (t.at == s_.size()) return t;
        const char c = s_[t.at];
        const auto one = [&](Token kind) {
            t.kind = kind;
            t.end = t.at + 1;
            return t;
        };
        const auto word = [&](std::string_view w, Token kind) {
            const std::string_view rest = s_.substr(t.at, w.size());
            if (rest != w) {
                t.kind = t.at + rest.size() == s_.size() && w.starts_with(rest) ? Token::End : Token::Other;
                return t;
            }
            t.end = t.at + w.size();
            t.kind = ends(t.end) ? kind : Token::Other;
            return t;
        };
        switch (c) {
            case '{': return one(Token::Open);
            case '}': return one(Token::Close);
            case '[': return one(Token::OpenList);
            case ']': return one(Token::CloseList);
            case ',': return one(Token::Comma);
            case ':': return one(Token::Colon);
            case 't': return word("true", Token::True);
            case 'f': return word("false", Token::False);
            case 'n': return word("null", Token::Null);
            case '"': t.kind = text_end(t.at, t.end); return t;
            default: break;
        }
        t.kind = c == '-' || digit(c) ? number_end(t.at, t.end) : Token::Other;
        return t;
    }

    // A number or a word ends where something else can begin.
    bool ends(std::size_t at) const {
        if (at == s_.size()) return true;
        const char c = s_[at];
        return space(c) || c == ',' || c == ']' || c == '}';
    }

    Token number_end(std::size_t i, std::size_t& end) const {
        const auto digits = [&] {
            const std::size_t from = i;
            while (i < s_.size() && digit(s_[i])) ++i;
            return i > from;
        };
        const auto bad = [&] { return i == s_.size() ? Token::End : Token::Other; };
        if (s_[i] == '-') ++i;
        if (i < s_.size() && s_[i] == '0') {
            ++i;
        } else if (!digits()) {
            return bad();
        }
        if (i < s_.size() && s_[i] == '.') {
            ++i;
            if (!digits()) return bad();
        }
        if (i < s_.size() && (s_[i] == 'e' || s_[i] == 'E')) {
            ++i;
            if (i < s_.size() && (s_[i] == '+' || s_[i] == '-')) ++i;
            if (!digits()) return bad();
        }
        end = i;
        return ends(i) ? Token::Number : Token::Other;
    }

    Token text_end(std::size_t i, std::size_t& end) const {
        for (++i; i < s_.size(); ++i) {
            const auto c = static_cast<unsigned char>(s_[i]);
            if (c == '"') {
                end = i + 1;
                return Token::Text;
            }
            if (c < 0x20) return Token::Other;
            if (c == '\\') ++i;
        }
        return Token::End;
    }

    // The beginning of a value.
    bool value(Seen& t) {
        t = look();
        switch (t.kind) {
            case Token::End:
            case Token::Other:
            case Token::Close:
            case Token::CloseList:
            case Token::Comma:
            case Token::Colon: return fail(t.at, VALUE, t.kind);
            default: return true;
        }
    }

    bool key(std::string& name) {
        const Seen t = look();
        at_ = t.at;
        if (t.kind == Token::Text && json::read_text(s_, at_, name)) return true;
        return fail_sign(t.at, TEXT, t.kind);
    }

    bool colon() { return field_colon(json::skip_space(s_, at_)); }
    bool field_colon(std::size_t before) {
        const Seen t = look();
        if (t.kind == Token::Colon) {
            at_ = t.end;
            return true;
        }
        if (t.kind == Token::End || t.kind == Token::Other) return fail(t.at, VALUE, t.kind);
        return fail_sign(before, "`:`", t.kind);
    }

    // Names of any kind, each with a value that `f` reads.
    template <class F>
    bool members(F&& f) {
        Seen t;
        if (!value(t)) return false;
        if (t.kind != Token::Open) return fail(t.at, "an object", t.kind);
        at_ = t.end;
        if (!deeper(t.at)) return false;
        t = look();
        if (t.kind == Token::Close) {
            at_ = t.end;
            --depth_;
            return true;
        }
        std::string name;
        for (;;) {
            if (!key(name)) return false;
            t = look();
            if (t.kind != Token::Colon) return fail_sign(t.at, "`:`", t.kind);
            at_ = t.end;
            if (!f(name)) return false;
            t = look();
            if (t.kind != Token::Comma && t.kind != Token::Close) return fail_sign(t.at, "`,` or `}`", t.kind);
            at_ = t.end;
            if (t.kind == Token::Close) break;
        }
        --depth_;
        return true;
    }

    bool read_string(std::string& to) {
        Seen t;
        if (!value(t)) return false;
        if (t.kind != Token::Text) return fail(t.at, TEXT, t.kind);
        at_ = t.at;
        return json::read_text(s_, at_, to) || fail(t.at, VALUE, Token::Other);
    }

    bool read_float(float& to, const Range* range) {
        Seen t;
        if (!value(t)) return false;
        float x = 0;
        if (t.kind != Token::Number || !to_float(s_.substr(t.at, t.end - t.at), x)) return fail(t.at, "f32", t.kind);
        if (range && !(x >= range->low && x <= range->high)) out_of(t.at, *range);
        to = x;
        at_ = t.end;
        return true;
    }

    bool read_whole(std::uint64_t& to, std::uint64_t most, const Range* range) {
        Seen t;
        if (!value(t)) return false;
        std::uint64_t x = 0;
        const char* end = s_.data() + t.end;
        const auto got = std::from_chars(s_.data() + t.at, end, x);
        if (t.kind != Token::Number || got.ec != std::errc() || got.ptr != end || x > most) return fail(t.at, most == UINT32_MAX ? "u32" : "u64", t.kind);
        if (range && !(static_cast<double>(x) >= range->low && static_cast<double>(x) <= range->high)) out_of(t.at, *range);
        to = x;
        at_ = t.end;
        return true;
    }

    // A number out of its range, which is said when its object has been read: by then nothing worse has come.
    struct Late {
        std::size_t at;
        Range range;
        std::string field;
    };
    void out_of(std::size_t at, const Range& range) {
        if (!late_) late_ = Late{at, range, {}};
    }

    // Too large is refused; too small is 0.
    static bool to_float(std::string_view text, float& to) {
        const auto got = std::from_chars(text.data(), text.data() + text.size(), to);
        if (got.ec == std::errc()) return true;
        // Whether the first digit that counts stands before or behind the point says which of the two it was.
        std::int64_t place = 0;
        bool point = false, counts = false;
        std::size_t i = 0;
        for (; i < text.size() && text[i] != 'e' && text[i] != 'E'; ++i) {
            if (text[i] == '.') point = true;
            if (!digit(text[i])) continue;
            if (text[i] != '0') counts = true;
            if (counts && !point) ++place;
            if (!counts && point) --place;
        }
        const bool small = i + 1 < text.size() && text[i + 1] == '-';
        std::int64_t power = 0;
        for (; i < text.size(); ++i) {
            if (digit(text[i]) && power < 1'000'000'000) power = power * 10 + (text[i] - '0');
        }
        if (place + (small ? -power : power) > 0) return false;
        to = text[0] == '-' ? -0.0f : 0.0f;
        return true;
    }

    bool read_any(Json& to) {
        Seen t;
        if (!value(t)) return false;
        to = {};
        switch (t.kind) {
            case Token::Open:
                to.kind = Json::Kind::Object;
                return members([&](std::string& name) {
                    to.members.emplace_back(std::move(name), Json{});
                    return read_any(to.members.back().second);
                });
            case Token::OpenList:
                to.kind = Json::Kind::List;
                return read(to.items);
            case Token::Text:
                to.kind = Json::Kind::Text;
                at_ = t.at;
                return json::read_text(s_, at_, to.text) || fail(t.at, TEXT, Token::Text);
            case Token::Number:
                to.kind = Json::Kind::Number;
                to.text = s_.substr(t.at, t.end - t.at);
                break;
            case Token::True: to.kind = Json::Kind::True; break;
            case Token::False: to.kind = Json::Kind::False; break;
            default: break;
        }
        at_ = t.end;
        return true;
    }

    template <class T>
    bool object(T& to) {
        const Seen start = look();
        std::uint32_t had = 0;
        const bool good = fields(
            called(&to),
            [&](std::string_view name, std::size_t at, auto&& past_colon) {
                Field known = Field::Unknown;
                std::uint32_t bit = 1;
                each_field(&to, [&](std::string_view field, auto member, auto... rest) {
                    const std::uint32_t mine = bit;
                    bit <<= 1;
                    if (field != name) return;
                    if (had & mine) {
                        fail_field(at, "a unique field", name);
                        known = Field::Failed;
                        return;
                    }
                    had |= mine;
                    const Range* range = nullptr;
                    ((range = range_in(rest) ? range_in(rest) : range), ...);
                    known = past_colon() && read(to.*member, range) ? Field::Read : Field::Failed;
                });
                return known;
            },
            STRICT<T>);
        if constexpr (std::is_same_v<T, Sound>) {
            if (good && to.bed.size() > MOST_TONES) return fail_bed(start.at);
        }
        return good;
    }
    static const Range* range_in(const Range& r) { return &r; }
    static const Range* range_in(std::string_view) { return nullptr; }
    bool fail_bed(std::size_t at) {
        fail(at, "at most 16 tones", Token::OpenList);
        named_ = true;
        field_ = "bed";
        return false;
    }

    std::string_view s_;
    std::size_t at_ = 0;
    int depth_ = 0;
    Body body_ = Body::None;

    std::size_t bad_at_ = 0;
    std::string expected_;
    Token found_ = Token::End;
    bool named_ = false;
    // It is not even JSON there, so no field is to blame.
    bool raw_ = false;
    std::string field_;
    std::optional<Late> late_;
    Range limits_{};
    const Range* range_ = nullptr;
};

template <class T>
bool read_all(std::string_view text, T& to, Misread& why) {
    Reader r(text);
    if (r.read(to) && r.done()) return true;
    why = r.why();
    return false;
}

// Writing.

using std::string;

template <class T>
void put_value(string& out, const T& value);

void put_name(string& out, std::string_view name, char& before) {
    out += before;
    before = ',';
    json::put(out, name);
    out += ':';
}

template <class T>
void put_object(string& out, const T& value) {
    char before = '{';
    each_field(&value, [&](std::string_view name, auto member, const auto&...) {
        if constexpr (std::is_same_v<T, Now>) {
            // Left out as older players do, who have no such name.
            if (name == "file" && value.file.empty()) return;
        }
        if constexpr (std::is_same_v<T, Sound>) {
            // While it is off, so that a tist from before there was such a thing understands the answer.
            if (name == "link" && value.link == 0.0f) return;
        }
        put_name(out, name, before);
        put_value(out, value.*member);
    });
    out += '}';
}

void put_json(string& out, const Json& v) {
    switch (v.kind) {
        case Json::Kind::Null: out += "null"; break;
        case Json::Kind::False: out += "false"; break;
        case Json::Kind::True: out += "true"; break;
        case Json::Kind::Number: out += v.text; break;
        case Json::Kind::Text: json::put(out, v.text); break;
        case Json::Kind::List: put_value(out, v.items); break;
        case Json::Kind::Object: put_value(out, v.members); break;
    }
}

template <class T>
void put_value(string& out, const T& value) {
    if constexpr (std::is_same_v<T, bool>) {
        out += value ? "true" : "false";
    } else if constexpr (std::is_same_v<T, float>) {
        json::put(out, value);
    } else if constexpr (std::is_integral_v<T>) {
        out += std::to_string(value);
    } else if constexpr (std::is_enum_v<T>) {
        json::put(out, names_of(value)[static_cast<std::size_t>(value)]);
    } else if constexpr (std::is_same_v<T, string>) {
        json::put(out, std::string_view(value));
    } else if constexpr (std::is_same_v<T, Json>) {
        put_json(out, value);
    } else if constexpr (std::is_same_v<T, Dial>) {
        put_object(out, WireDial{value.name, {value.low, value.high, value.start, value.now, value.goal}, value.time});
    } else if constexpr (IsNamed<T>::value) {
        char before = '{';
        for (const auto& [name, one] : value) {
            put_name(out, name, before);
            put_value(out, one);
        }
        out += before == '{' ? "{}" : "}";
    } else if constexpr (IsList<T>::value) {
        out += '[';
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (i) out += ',';
            put_value(out, value[i]);
        }
        out += ']';
    } else {
        put_object(out, value);
    }
}

const char* wrong_colour(const Show& s, const string*& colour) {
    // The place is found by its name in one of the two groups.
    for (const auto& [name, value] : {std::pair{"a", &s.spiral.a}, {"b", &s.spiral.b}, {"colour", &s.words.colour}, {"shadow", &s.words.shadow}}) {
        colour = value;
        if (!json::is_colour(*value)) return name;
    }
    return nullptr;
}

bool good_colours(const Show& s, std::string_view text, Misread& why) {
    const string* colour = nullptr;
    const char* name = wrong_colour(s, colour);
    if (!name) return true;
    why = {json::place_of(text, {name[1] ? "words" : "spiral", name}), "\"" + *colour + "\" is not a colour such as #C81E78 or #C81E7880"};
    return false;
}

// `base` with `layer` over it, or, with `keep`, the two as one layer.
void lay(Json& base, const Json& layer, bool keep) {
    if (layer.kind == Json::Kind::Null) {
        if (keep) base = layer;
        return;
    }
    if (layer.kind != Json::Kind::Object) {
        base = layer;
        return;
    }
    if (base.kind != Json::Kind::Object) base = json::object();
    for (const auto& [name, value] : layer.members) {
        if (value.kind == Json::Kind::Null && !keep) continue;
        Json old;
        if (const Json* there = json::find(base, name)) old = *there;
        lay(old, value, keep);
        json::set(base, name, std::move(old));
    }
}

bool blank(std::string_view text) { return json::skip_space(text, 0) == text.size(); }

constexpr std::string_view REQUESTS[] = {"look", "change", "save", "reset", "play", "next", "read", "picture", "bring", "see", "open", "quit"};
// These come last, so that a remote is refused them like something unknown.
constexpr std::size_t FROM_AFAR = 9;

constexpr std::uint8_t DIGITS_OF_64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

bool from_base64(std::string_view text, std::vector<std::uint8_t>& out) {
    if (text.size() % 4) return false;
    while (!text.empty() && text.back() == '=' && text.size() % 4 != 2) text.remove_suffix(1);
    std::uint8_t worth[256];
    std::memset(worth, 0xff, sizeof worth);
    for (std::uint8_t i = 0; i < 64; ++i) worth[DIGITS_OF_64[i]] = i;
    out.reserve(text.size() / 4 * 3 + 2);
    std::uint32_t held = 0;
    int bits = 0;
    for (const char c : text) {
        const std::uint8_t v = worth[static_cast<unsigned char>(c)];
        if (v == 0xff) return false;
        held = held << 6 | v;
        if ((bits += 6) >= 8) out.push_back(static_cast<std::uint8_t>(held >> (bits -= 8)));
    }
    return true;
}

}  // namespace

std::optional<Json> read_json(std::string_view text, Misread& why) {
    Json v;
    if (!read_all(text, v, why)) return {};
    return v;
}

string write(const Json& value) {
    string out;
    put_json(out, value);
    return out;
}

std::optional<Show> read_show(std::string_view text, Misread& why) {
    Show s;
    if (blank(text)) return s;
    if (!read_all(text, s, why) || !good_colours(s, text, why)) return {};
    return s;
}

string write(const Show& show) {
    string out;
    put_object(out, show);
    return out;
}

std::optional<Request> read_request(std::string_view line, bool remote, Misread& why) {
    using Field = Reader::Field;
    Reader r(line);
    const auto read = [&]() -> std::optional<Request> {
        const std::size_t which = r.choice(REQUESTS, remote ? FROM_AFAR : std::size(REQUESTS), "a request");
        if (which == Reader::NONE_OF_THEM) return {};
        ask::Change change;
        string text;
        std::uint32_t side = 0;
        std::uint32_t had = 0;
        const std::string_view wants = which == 4 ? "source" : which == 6 ? "pattern" : which == 7 ? "side" : which == 8 ? "theme" : which == 9 ? "path" : which == 10 ? "folder" : "";
        static constexpr Range hour{0, 3600};
        const auto field = [&](std::string_view name, std::size_t at, auto&& past_colon) {
            const std::uint32_t bit = which == 1 ? (name == "show" ? 1u : name == "over" ? 2u : 0u) : !wants.empty() && name == wants ? 1u : 0u;
            if (!bit) return Field::Unknown;
            if (had & bit) {
                r.fail_field(at, "a unique field", name);
                return Field::Failed;
            }
            had |= bit;
            const bool good = past_colon() && (which == 1 ? (bit == 1 ? r.read(change.show) : r.read(change.over, &hour)) : which == 7 ? r.read(side) : r.read(text));
            return good ? Field::Read : Field::Failed;
        };
        if (r.with_body() && !(r.fields("a request", field, remote) && r.close())) return {};
        if (!(had & 1)) {
            if (which == 1 && !r.missing("show", "Value")) return {};
            if (!wants.empty() && !r.missing(wants, which == 7 ? "u32" : "str")) return {};
        }
        if (!r.done()) return {};
        switch (which) {
            case 0: return ask::Look{};
            case 1: return std::move(change);
            case 2: return ask::Save{};
            case 3: return ask::Reset{};
            case 4: return ask::Play{std::move(text)};
            case 5: return ask::Next{};
            case 6: return ask::Read{std::move(text)};
            case 7: return ask::Picture{side};
            case 8: return ask::Bring{std::move(text)};
            case 9: return ask::See{std::move(text)};
            case 10: return ask::Open{std::move(text)};
            default: return ask::Quit{};
        }
    };
    auto request = read();
    if (!request) why = r.why();
    return request;
}

string write(const Request& request) {
    string out;
    const auto named = [&](const char* open, std::string_view text) {
        out = open;
        json::put(out, text);
        out += "}}";
    };
    std::visit(
        [&](const auto& r) {
            using T = std::decay_t<decltype(r)>;
            if constexpr (std::is_same_v<T, ask::Change>) {
                out = "{\"change\":{\"show\":";
                put_json(out, r.show);
                out += ",\"over\":";
                json::put(out, r.over);
                out += "}}";
            } else if constexpr (std::is_same_v<T, ask::Play>) {
                named("{\"play\":{\"source\":", r.source);
            } else if constexpr (std::is_same_v<T, ask::Read>) {
                named("{\"read\":{\"pattern\":", r.pattern);
            } else if constexpr (std::is_same_v<T, ask::Bring>) {
                named("{\"bring\":{\"theme\":", r.theme);
            } else if constexpr (std::is_same_v<T, ask::See>) {
                named("{\"see\":{\"path\":", r.path);
            } else if constexpr (std::is_same_v<T, ask::Open>) {
                named("{\"open\":{\"folder\":", r.folder);
            } else if constexpr (std::is_same_v<T, ask::Picture>) {
                out = "{\"picture\":{\"side\":" + std::to_string(r.side) + "}}";
            } else {
                json::put(out, REQUESTS[request.index()]);
            }
        },
        request);
    return out;
}

std::optional<Reply> read_reply(std::string_view line, Misread& why) {
    using Field = Reader::Field;
    static constexpr std::string_view NAMES[] = {"ok", "look", "source", "picture", "error"};
    Reader r(line);
    const auto read = [&]() -> std::optional<Reply> {
        const std::size_t which = r.choice(NAMES, std::size(NAMES), "a reply");
        if (which == Reader::NONE_OF_THEM) return {};
        reply::Look look;
        reply::Source source;
        reply::Picture picture;
        reply::Error error;
        // Everything has something in it but `ok`, which older ones may write either way.
        if (!r.with_body()) return (which == 0 || r.missing(NAMES[which], "an object")) && r.done() ? std::optional<Reply>(reply::Ok{}) : std::nullopt;
        bool there = false;
        if (which == 1) {
            there = r.read(look);
        } else if (which == 3) {
            string text;
            there = r.read(text) && (from_base64(text, picture.png) || r.missing("picture", "base64"));
        } else {
            bool had = which == 0;
            there = r.fields("a reply", [&](std::string_view name, std::size_t, auto&& past_colon) {
                if (which == 2 && name == "text") return (had = true) && past_colon() && r.read(source.text) ? Field::Read : Field::Failed;
                if (which == 4 && name == "why") return (had = true) && past_colon() && r.read(error.why) ? Field::Read : Field::Failed;
                return Field::Unknown;
            }) && (had || r.missing(which == 2 ? "text" : "why", "a value"));
        }
        if (!there || !r.close() || !r.done()) return {};
        switch (which) {
            case 0: return reply::Ok{};
            case 1: return std::move(look);
            case 2: return std::move(source);
            case 3: return std::move(picture);
            default: return std::move(error);
        }
    };
    auto answer = read();
    if (!answer) why = r.why();
    return answer;
}

string write(const Reply& reply) {
    string out;
    std::visit(
        [&](const auto& r) {
            using T = std::decay_t<decltype(r)>;
            if constexpr (std::is_same_v<T, reply::Look>) {
                out = "{\"look\":";
                put_object(out, r);
                out += '}';
            } else if constexpr (std::is_same_v<T, reply::Source>) {
                out = "{\"source\":{\"text\":";
                json::put(out, std::string_view(r.text));
                out += "}}";
            } else if constexpr (std::is_same_v<T, reply::Picture>) {
                out = "{\"picture\":\"" + json::base64(r.png) + "\"}";
            } else if constexpr (std::is_same_v<T, reply::Error>) {
                out = "{\"error\":{\"why\":";
                put_object(out, r.why);
                out += "}}";
            } else {
                out = "\"ok\"";
            }
        },
        reply);
    return out;
}

Json overlay(Json changes, const Json& patch) {
    lay(changes, patch, true);
    return changes;
}

}  // namespace core

namespace json {

using core::Json;

std::optional<core::Show> resolve(std::string_view file, const Json& changes, core::Misread& why) {
    Json all = object();
    if (!core::blank(file) && !core::read_all(file, all, why)) return {};
    core::lay(all, changes, false);
    core::Show s;
    const std::string text = core::write(all);
    if (!core::read_all(text, s, why) || !core::good_colours(s, text, why)) return {};
    return s;
}

Json text(std::string_view value) { return {.kind = Json::Kind::Text, .text = std::string(value)}; }
Json number(float value) {
    Json v{.kind = Json::Kind::Number};
    put(v.text, value);
    return v;
}
Json boolean(bool value) { return {.kind = value ? Json::Kind::True : Json::Kind::False}; }
Json object() { return {.kind = Json::Kind::Object}; }

const Json* find(const Json& object, std::string_view name) {
    for (const auto& [there, value] : object.members) {
        if (there == name) return &value;
    }
    return nullptr;
}

void set(Json& object, std::string_view name, Json value) {
    if (object.kind != Json::Kind::Object) object = json::object();
    if (const Json* there = find(object, name)) {
        *const_cast<Json*>(there) = std::move(value);
    } else {
        object.members.emplace_back(std::string(name), std::move(value));
    }
}

void put(std::string& out, float value) {
    char all[32];
    const auto got = std::to_chars(all, all + sizeof all, value, std::chars_format::scientific);
    std::string_view text(all, static_cast<std::size_t>(got.ptr - all));
    if (text[0] == '-') {
        out += '-';
        text.remove_prefix(1);
    }
    const std::size_t e = text.find('e');
    if (e == text.npos) {
        out += '0';
        return;
    }
    std::string digits(text.substr(0, e));
    if (digits.size() > 1) digits.erase(1, 1);
    int power = 0;
    std::from_chars(text.data() + e + 2, text.data() + text.size(), power);
    if (text[e + 1] == '-') power = -power;
    if (power < -6 || power > 14) {
        out += digits[0];
        if (digits.size() > 1) out.append(".").append(digits, 1);
        out += 'e';
        if (power > 0) out += '+';
        out += std::to_string(power);
    } else if (power < 0) {
        out.append("0.").append(static_cast<std::size_t>(-power - 1), '0').append(digits);
    } else {
        const std::size_t whole = static_cast<std::size_t>(power) + 1;
        if (digits.size() < whole) digits.append(whole - digits.size(), '0');
        out.append(digits, 0, whole).append(".");
        if (digits.size() > whole) {
            out.append(digits, whole);
        } else {
            out += '0';
        }
    }
}

void put(std::string& out, std::string_view text) {
    out += '"';
    std::size_t from = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c >= 0x20 && c != '"' && c != '\\') continue;
        out.append(text, from, i - from);
        from = i + 1;
        out += '\\';
        switch (c) {
            case '\b': out += 'b'; break;
            case '\f': out += 'f'; break;
            case '\n': out += 'n'; break;
            case '\r': out += 'r'; break;
            case '\t': out += 't'; break;
            case '"':
            case '\\': out += static_cast<char>(c); break;
            default: out.append("u00") += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15];
        }
    }
    out.append(text, from, text.size() - from);
    out += '"';
}

bool is_colour(std::string_view s) {
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return false;
    for (const char c : s.substr(1)) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}

std::pair<std::size_t, std::size_t> line_of(std::string_view text, std::size_t at) {
    std::size_t line = 1, col = 1;
    for (std::size_t i = 0; i < at && i < text.size(); ++i) {
        if (text[i] == '\n') {
            ++line;
            col = 1;
        } else if ((text[i] & 0xC0) != 0x80) {
            ++col;
        }
    }
    return {line, col};
}

std::size_t skip_space(std::string_view text, std::size_t at) {
    while (at < text.size() && core::space(text[at])) ++at;
    return at;
}

std::size_t char_size(std::string_view s, std::size_t at) {
    const auto c = static_cast<unsigned char>(s[at]);
    if (c < 0x80) return 1;
    const std::size_t more = c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 0;
    if (!more || at + more >= s.size()) return 0;
    std::uint32_t point = c & (0x3Fu >> more);
    for (std::size_t k = 1; k <= more; ++k) {
        const auto next = static_cast<unsigned char>(s[at + k]);
        if ((next & 0xC0) != 0x80) return 0;
        point = point << 6 | (next & 0x3F);
    }
    if ((more == 2 && (point < 0x800 || (point >= 0xD800 && point < 0xE000))) || (more == 3 && (point < 0x10000 || point > 0x10FFFF))) return 0;
    return more + 1;
}

bool read_text(std::string_view all, std::size_t& at, std::string& out) {
    out.clear();
    std::size_t i = at + 1;
    const auto hex = [&](std::uint32_t& unit) {
        if (i + 4 > all.size()) return false;
        const auto got = std::from_chars(all.data() + i, all.data() + i + 4, unit, 16);
        if (got.ptr != all.data() + i + 4) return false;
        i += 4;
        return true;
    };
    const auto put_char = [&](std::uint32_t c) {
        if (c < 0x80) {
            out += static_cast<char>(c);
            return;
        }
        if (c < 0x800) {
            out += static_cast<char>(0xC0 | c >> 6);
        } else {
            if (c < 0x10000) {
                out += static_cast<char>(0xE0 | c >> 12);
            } else {
                out += static_cast<char>(0xF0 | c >> 18);
                out += static_cast<char>(0x80 | (c >> 12 & 63));
            }
            out += static_cast<char>(0x80 | (c >> 6 & 63));
        }
        out += static_cast<char>(0x80 | (c & 63));
    };
    while (i < all.size()) {
        const auto c = static_cast<unsigned char>(all[i]);
        if (c == '"') {
            at = i + 1;
            return true;
        }
        if (c < 0x20) return false;
        if (c < 0x80 && c != '\\') {
            out += all[i++];
            continue;
        }
        if (c != '\\') {
            // Only whole characters get in: everything behind this may count on it.
            const std::size_t size = char_size(all, i);
            if (!size) return false;
            out.append(all, i, size);
            i += size;
            continue;
        }
        if (++i >= all.size()) return false;
        const char e = all[i++];
        switch (e) {
            case '"':
            case '\\':
            case '/': out += e; continue;
            case 'b': out += '\b'; continue;
            case 'f': out += '\f'; continue;
            case 'n': out += '\n'; continue;
            case 'r': out += '\r'; continue;
            case 't': out += '\t'; continue;
            case 'u': break;
            default: return false;
        }
        std::uint32_t unit = 0;
        if (!hex(unit)) return false;
        if (unit >= 0xD800 && unit < 0xDC00 && all.substr(i, 2) == "\\u") {
            const std::size_t back = i;
            std::uint32_t low = 0;
            i += 2;
            if (!hex(low)) return false;
            if (low >= 0xDC00 && low < 0xE000) {
                put_char(0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
                continue;
            }
            i = back;
        }
        put_char(unit >= 0xD800 && unit < 0xE000 ? 0xFFFD : unit);
    }
    return false;
}

std::string base64(const std::vector<std::uint8_t>& bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const std::size_t n = bytes.size() - i;
        const std::uint32_t v = bytes[i] << 16 | (n > 1 ? bytes[i + 1] << 8 : 0) | (n > 2 ? bytes[i + 2] : 0);
        for (int k = 0; k < 4; ++k) out += k <= static_cast<int>(n) ? static_cast<char>(core::DIGITS_OF_64[v >> (18 - 6 * k) & 63]) : '=';
    }
    return out;
}

}  // namespace json
