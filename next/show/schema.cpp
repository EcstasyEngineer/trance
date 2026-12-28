#include "show/schema.h"

#include <type_traits>

#include "core/show.h"

namespace show {

namespace {

using std::string;
using std::string_view;

string quoted(string_view text) {
    string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c == '\n' ? string_view("\\n") : string_view(&c, 1);
    }
    return out + "\"";
}

string meaning(string_view text) { return text.empty() ? "" : ",\"description\":" + quoted(text); }

// Every limit there is, is a whole number.
string whole(float x) { return std::to_string(static_cast<int>(x)) + ".0"; }

template <class S>
string object_of(string_view what = {});

// The type of a field, without the closing brace. `usual` is its default.
template <class T>
string type_of(const T& usual, string_view what, const core::Range* range) {
    if constexpr (std::is_same_v<T, bool>) {
        return string("{\"type\":\"boolean\",\"default\":") + (usual ? "true" : "false") + meaning(what);
    } else if constexpr (std::is_arithmetic_v<T>) {
        string out = std::is_integral_v<T> ? "{\"type\":\"integer\"" : "{\"type\":\"number\"";
        if (std::is_integral_v<T> && !range) out += ",\"minimum\":0,\"maximum\":4294967295,\"default\":" + std::to_string(usual);
        out += meaning(what);
        if (range) out += ",\"minimum\":" + whole(range->low) + ",\"maximum\":" + whole(range->high);
        return out;
    } else if constexpr (std::is_enum_v<T>) {
        string out = "{\"type\":\"string\",\"enum\":";
        char before = '[';
        for (string_view name : names_of(usual)) {
            out += before + quoted(name);
            before = ',';
        }
        return out + "]" + meaning(what);
    } else if constexpr (std::is_same_v<T, string>) {
        return "{\"type\":\"string\",\"default\":" + quoted(usual) + meaning(what);
    } else if constexpr (std::is_same_v<T, std::vector<string>>) {
        return "{\"type\":\"array\",\"items\":{\"type\":\"string\"}" + meaning(what);
    } else if constexpr (std::is_same_v<T, std::vector<core::Tone>>) {
        return "{\"type\":\"array\",\"items\":" + object_of<core::Tone>() + "}" + meaning(what) + ",\"maxItems\":" + std::to_string(core::MOST_TONES);
    } else if constexpr (std::is_same_v<T, core::Named<float>>) {
        return "{\"type\":\"object\",\"additionalProperties\":{\"type\":\"number\"}" + meaning(what);
    } else if constexpr (std::is_same_v<T, core::Named<core::Theme>>) {
        return "{\"type\":\"object\",\"additionalProperties\":" + object_of<core::Theme>(meaning_of(static_cast<const core::Theme*>(nullptr))) + "}" + meaning(what);
    } else if constexpr (std::is_same_v<T, core::Named<core::PatternChoice>>) {
        return "{\"type\":\"object\",\"additionalProperties\":" + object_of<core::PatternChoice>() + "}" + meaning(what);
    } else {
        return object_of<T>(what);
    }
}

template <class S>
string object_of(string_view what) {
    const S usual{};
    string out = "{\"type\":\"object\",\"properties\":";
    char before = '{';
    each_field(&usual, [&](string_view name, auto member, string_view text, auto... range) {
        const core::Range* limit = nullptr;
        ((limit = &range), ...);
        out += before + quoted(name) + ":" + type_of(usual.*member, text, limit) + "}";
        before = ',';
    });
    return out + "},\"additionalProperties\":false" + meaning(what);
}

}  // namespace

string schema() { return object_of<core::Show>() + "}"; }

}  // namespace show
