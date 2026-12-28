// Writes changes into a JSON file without disturbing the rest of it: spacing, order and number formats stay as the owner wrote
// them. The text has been read without error before, so this only has to find its way.
#include "json/json.h"

namespace json {

namespace {

using core::Json;
using std::string;
using std::string_view;

struct Member {
    string key;
    std::size_t name_at, at, end;
};

std::size_t text_end(string_view b, std::size_t i) {
    for (++i; i < b.size() && b[i] != '"'; ++i) {
        if (b[i] == '\\') ++i;
    }
    return i + 1 < b.size() ? i + 1 : b.size();
}

std::size_t value_end(string_view b, std::size_t i) {
    std::size_t depth = 0;
    while (i < b.size()) {
        const char c = b[i];
        if (c == '"') {
            i = text_end(b, i);
            if (!depth) return i;
            continue;
        }
        if (c == '{' || c == '[') {
            ++depth;
        } else if (c == '}' || c == ']') {
            if (depth <= 1) return i + depth;
            --depth;
        } else if (!depth && (c == ',' || static_cast<unsigned char>(c) <= ' ')) {
            return i;
        }
        ++i;
    }
    return i;
}

std::vector<Member> members(string_view b, std::size_t open) {
    std::vector<Member> all;
    std::size_t i = skip_space(b, open + 1);
    while (i < b.size() && b[i] == '"') {
        Member m;
        m.name_at = i;
        i = text_end(b, i);
        std::size_t at = m.name_at;
        read_text(b, at, m.key);
        m.at = skip_space(b, skip_space(b, i) + 1);
        m.end = value_end(b, m.at);
        i = skip_space(b, m.end);
        all.push_back(std::move(m));
        if (i >= b.size() || b[i] != ',') break;
        i = skip_space(b, i + 1);
    }
    return all;
}

// The line break and the indentation before `at`, or nothing when the object is on one line.
string line_of(string_view b, std::size_t at) {
    std::size_t i = at;
    while (i > 0 && (b[i - 1] == ' ' || b[i - 1] == '\t')) --i;
    if (i == 0 || b[i - 1] != '\n') return {};
    return string(b.substr(i - 1, at - i + 1));
}

void write_object(string& out, const Json& v, const string& indent);

void write_value(string& out, const Json& v, const string& indent) {
    if (v.kind == Json::Kind::Object) {
        write_object(out, v, indent);
    } else if (v.kind == Json::Kind::List) {
        out += '[';
        for (std::size_t i = 0; i < v.items.size(); ++i) {
            if (i) out += ", ";
            write_value(out, v.items[i], {});
        }
        out += ']';
    } else {
        out += core::write(v);
    }
}

// Over several lines when that helps: when it holds objects itself, or is the file. Otherwise on one.
void write_object(string& out, const Json& v, const string& indent) {
    bool tall = false;
    for (const auto& m : v.members) tall |= m.second.kind == Json::Kind::Object;
    const string inner = indent == "\n" || (tall && !indent.empty()) ? indent + "  " : "";
    bool any = false;
    out += '{';
    for (const auto& [name, value] : v.members) {
        if (value.kind == Json::Kind::Null) continue;
        if (any) out += ',';
        any = true;
        out += inner.empty() ? " " : inner;
        put(out, string_view(name));
        out += ": ";
        write_value(out, value, inner);
    }
    if (any) out += inner.empty() ? " " : indent;
    out += '}';
}

// Writes the object at `open` with `layer` over it, and returns where it ended. `indent` is a line break and the spaces before its
// closing brace.
std::size_t merge_at(string& out, string_view b, std::size_t open, const Json& layer, const string& indent) {
    const auto all = members(b, open);
    const std::size_t end = value_end(b, open);
    const auto put_from = [&](std::size_t from, std::size_t to) { out += b.substr(from, to - from); };
    if (all.empty()) {
        if (layer.members.empty()) {
            put_from(open, end);
        } else {
            write_object(out, layer, indent);
        }
        return end;
    }
    std::size_t done = open;
    for (const Member& m : all) {
        const Json* v = find(layer, m.key);
        if (!v || v->kind == Json::Kind::Null) continue;
        put_from(done, m.at);
        if (v->kind == Json::Kind::Object && b[m.at] == '{') {
            done = merge_at(out, b, m.at, *v, line_of(b, m.name_at));
        } else {
            write_value(out, *v, line_of(b, m.name_at));
            done = m.end;
        }
    }
    const Member& last = all.back();
    put_from(done, last.end);
    // New members are spaced as the last one was.
    const std::size_t gap_at = all.size() == 1 ? open + 1 : all[all.size() - 2].end;
    string_view gap = b.substr(gap_at, last.name_at - gap_at);
    if (all.size() > 1) gap.remove_prefix(gap.find(',') + 1);
    const bool tight = last.at > 0 && b[last.at - 1] == ':';
    for (const auto& [name, value] : layer.members) {
        bool there = value.kind == Json::Kind::Null;
        for (const Member& m : all) there |= m.key == name;
        if (there) continue;
        out += ',';
        out += gap;
        put(out, string_view(name));
        out += tight ? ":" : ": ";
        write_value(out, value, line_of(b, last.name_at));
    }
    put_from(last.end, end);
    return end;
}

}  // namespace

std::size_t place_of(string_view text, std::initializer_list<string_view> path) {
    std::size_t at = skip_space(text, 0);
    for (const string_view name : path) {
        if (at >= text.size() || text[at] != '{') return 0;
        std::size_t found = 0;
        for (const Member& m : members(text, at)) {
            if (m.key == name) found = m.at;
        }
        if (!found) return 0;
        at = found;
    }
    return at;
}

}  // namespace json

namespace core {

std::string merged(std::string_view file, const Json& changes) {
    std::string out;
    const std::size_t open = json::skip_space(file, 0);
    if (open == file.size()) {
        json::write_object(out, changes, "\n");
        out += '\n';
    } else {
        out = file.substr(0, open);
        const std::size_t end = json::merge_at(out, file, open, changes, "\n");
        out += file.substr(end);
    }
    return out;
}

}  // namespace core
