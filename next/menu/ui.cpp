#include "menu/ui.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>

namespace menu::ui {

using Kind = Node::Kind;

Rect Rect::cut(const Rect& o) const {
    const float l = std::max(x, o.x), t = std::max(y, o.y);
    return {l, t, std::max(std::min(right(), o.right()) - l, 0.0f), std::max(std::min(bottom(), o.bottom()) - t, 0.0f)};
}

Id child(Id parent, Key key) {
    Id h = (parent ^ 0xcbf2'9ce4'8422'2325) * 0x100'0000'01b3;
    for (const char c : key.name) h = (h ^ static_cast<unsigned char>(c)) * 0x100'0000'01b3;
    if (key.ix != SIZE_MAX) h = (h ^ (key.ix + 0x9E37'79B9'7F4A'7C15)) * 0xBF58'476D'1CE4'E5B9;
    h ^= h >> 31;
    return h ? h : 1;
}

float range_snap(const Range& r, float x) {
    if (!std::isfinite(x)) return r.lo;
    const double n = std::round((static_cast<double>(x) - r.lo) / r.step);
    return std::clamp(static_cast<float>(r.lo + n * r.step), r.lo, r.hi);
}
namespace {
// 0 has no logarithm, so a range that begins there is spread as if it began at 1.
double lift(const Range& r) { return r.lo > 0 ? 0.0 : 1.0 - r.lo; }
double log_span(const Range& r) { return std::log((r.hi + lift(r)) / (r.lo + lift(r))); }
}  // namespace
float range_ratio(const Range& r, float x) {
    const double c = std::clamp(x, r.lo, r.hi);
    if (r.log) return std::clamp(static_cast<float>(std::log((c + lift(r)) / (r.lo + lift(r))) / log_span(r)), 0.0f, 1.0f);
    const float t = r.hi > r.lo ? std::clamp(static_cast<float>((c - r.lo) / (r.hi - r.lo)), 0.0f, 1.0f) : 0.0f;
    return r.square ? std::sqrt(t) : t;
}
float range_at(const Range& r, float ratio) {
    const float t = std::isfinite(ratio) ? std::clamp(ratio, 0.0f, 1.0f) : 0.0f;
    if (r.log) return range_snap(r, static_cast<float>((r.lo + lift(r)) * std::exp(t * log_span(r)) - lift(r)));
    return range_snap(r, r.lo + (r.hi - r.lo) * (r.square ? t * t : t));
}

// --- Saying a page ---

Node& View::add(Kind kind, Key key) {
    Node n;
    n.kind = kind;
    n.parent = s_.open_.empty() ? 0 : s_.open_.back();
    n.id = child(s_.open_.empty() ? 0 : s_.nodes_[n.parent].id, key);
    n.end = static_cast<std::uint32_t>(s_.nodes_.size() + 1);
    s_.where_[n.id] = n.end - 1;
    s_.nodes_.push_back(n);
    return s_.nodes_.back();
}

void View::begin(Kind kind, Key key, const Box& box) {
    add(kind, key).box = box;
    s_.open_.push_back(static_cast<std::uint32_t>(s_.nodes_.size() - 1));
    if (kind == Kind::Scroll) s_.scrolled_ = s_.nodes_.back().id;
}

void View::close() {
    s_.nodes_[s_.open_.back()].end = static_cast<std::uint32_t>(s_.nodes_.size());
    s_.open_.pop_back();
}

View::Scope View::press(Key key, const Box& box, std::string_view spoken, Role role, bool on, Act act) {
    Node& n = add(Kind::Row, key);
    n.box = box;
    n.spoken = s_.text(spoken);
    n.spoken_n = static_cast<std::uint32_t>(spoken.size());
    n.role = role;
    n.on = on;
    n.act = s_.act(std::move(act));
    s_.open_.push_back(static_cast<std::uint32_t>(s_.nodes_.size() - 1));
    return Scope(*this);
}

void View::rect(Key key, Size w, Size h, const Style& style) { add(Kind::Row, key).box = {.w = w, .h = h, .style = style}; }

void View::text(Key key, std::string_view s, Font font, Color ink, Size w, Size h, Pad pad, Role role) {
    Node& n = add(Kind::Text, key);
    n.box = {.w = w, .h = h, .pad = pad};
    n.font = font;
    n.ink = ink;
    n.role = role;
    n.text = s_.text(s);
    n.text_n = static_cast<std::uint32_t>(s.size());
}

void View::button(Key key, std::string_view label, std::string_view spoken, Font font, Color ink, const Box& box, Role role, bool on, Act act) {
    Node& n = add(Kind::Button, key);
    n.box = box;
    n.font = font;
    n.ink = ink;
    n.role = role;
    n.on = on;
    n.text = s_.text(label);
    n.text_n = static_cast<std::uint32_t>(label.size());
    n.spoken = s_.text(spoken);
    n.spoken_n = static_cast<std::uint32_t>(spoken.size());
    if (act.what != Act::Do::None) n.act = s_.act(std::move(act));
    else n.role = Role::Text;
}

void View::field(Key key, std::string_view hint, Slot slot, std::string_view value, Size w, bool enters) {
    Node& n = add(Kind::Field, key);
    n.box = {.w = w, .h = fixed(30), .pad = Pad::xy(10, 5), .style = {.bg = LOOK.side, .border = LOOK.line, .border_w = 1, .radius = 7}};
    n.role = Role::Field;
    n.ink = LOOK.text;
    n.text = s_.text(value);
    n.text_n = static_cast<std::uint32_t>(value.size());
    n.spoken = s_.text(hint);
    n.spoken_n = static_cast<std::uint32_t>(hint.size());
    n.more = static_cast<int>(s_.fields_.size());
    s_.fields_.push_back({slot, enters});
}

void View::toggle(Key key, std::string_view spoken, bool on, bool radio, Act act) {
    Node& n = add(radio ? Kind::Radio : Kind::Switch, key);
    n.box = {.w = fixed(38), .h = fixed(24)};
    n.role = radio ? Role::Radio : Role::Switch;
    n.on = on;
    n.spoken = s_.text(spoken);
    n.spoken_n = static_cast<std::uint32_t>(spoken.size());
    n.act = s_.act(std::move(act));
}

void View::slider(Key key, std::string_view spoken, std::string_view shown, float value, const Range& r, float width, bool lit, float thumb, Send send) {
    Node& n = add(Kind::Slider, key);
    n.box = {.w = fixed(width), .h = fixed(thumb + 10)};
    n.role = Role::Slider;
    n.spoken = s_.text(spoken);
    n.spoken_n = static_cast<std::uint32_t>(spoken.size());
    n.more = static_cast<int>(s_.slides_.size());
    s_.slides_.push_back({value, r, std::string(shown), lit, thumb, std::move(send)});
}

void View::sheet(Key key, std::string_view spoken, const Sheet& sheet, size_t bad_line, std::string_view bad) {
    Node& n = add(Kind::Sheet, key);
    n.box = {.w = FILL, .h = FILL, .pad = Pad::xy(0, 6), .style = {.bg = LOOK.side, .border = LOOK.line, .border_w = 1, .radius = 8}};
    n.role = Role::Editor;
    n.spoken = s_.text(spoken);
    n.spoken_n = static_cast<std::uint32_t>(spoken.size());
    n.more = static_cast<int>(s_.pages_.size());
    s_.pages_.push_back({&sheet, bad_line, std::string(bad)});
}

void View::image(Key key, std::string_view spoken, float w, float h, const Picture& p) {
    Node& n = add(Kind::Image, key);
    n.box = {.w = fixed(w), .h = fixed(h)};
    n.role = Role::Image;
    n.spoken = s_.text(spoken);
    n.spoken_n = static_cast<std::uint32_t>(spoken.size());
    n.more = static_cast<int>(s_.pictures_.size());
    s_.pictures_.push_back(p);
}

void View::rows(Key key, size_t n, float h, const std::function<void(size_t)>& one) {
    auto all = col(key, {.h = fixed(h * static_cast<float>(n))});
    const auto node = static_cast<std::uint32_t>(s_.nodes_.size() - 1);
    const Id id = s_.nodes_[node].id;
    const Scene::Seen seen = s_.seen_[id];
    // As much again above and below, so that scrolling a little needs nothing new and Tab always finds the next.
    const size_t more = std::max<size_t>(seen.last - seen.first, 8);
    const size_t from = std::min(seen.first > more ? seen.first - more : 0, n), to = std::min(seen.last + more, n);
    const size_t kept = s_.kept_in_ == id && s_.kept_ < n ? s_.kept_ : SIZE_MAX;
    size_t at = 0;
    const auto skip = [&](size_t up_to) {
        if (up_to > at) rect({"gap", at}, FILL, fixed(h * static_cast<float>(up_to - at)));
        at = up_to;
    };
    const auto say = [&](size_t i) {
        skip(i);
        auto row = col(i, {.h = fixed(h)});
        one(i);
        at = i + 1;
    };
    if (kept < from) say(kept);
    for (size_t i = from; i < to; ++i) say(i);
    if (kept >= to && kept != SIZE_MAX) say(kept);
    skip(n);
    s_.lists_.push_back({node, n, h, from, to});
}

void View::peeks(std::string_view name) {
    const std::uint32_t at = s_.text(name);
    Node& n = s_.nodes_[s_.open_.back()];
    n.peek = at;
    n.peek_n = static_cast<std::uint32_t>(name.size());
}

View::Scope View::beside(Key key, std::string_view name, const Box& box) {
    begin(Kind::Col, key, box);
    peeks(name);
    s_.nodes_.back().floats = true;
    return Scope(*this);
}

void View::key(std::uint32_t key, Mods mods, Act act) { s_.keys_.push_back({key, mods, s_.act(std::move(act))}); }

float View::width() const { return s_.w_; }
float View::height() const { return s_.h_; }

// --- Laying it out ---

// Widths are known from the inside out, then shared out from the outside in; the same again for heights, once it is known how texts wrap.
void Scene::build(float w, float h, const std::function<void(View&)>& page) {
    w_ = w;
    h_ = h;
    // Which rows of a list are in sight is known only once everything has its place.
    for (int i = 0; i < 4; ++i) {
        layout(page);
        if (covered()) break;
    }
    if (nodes_.empty()) return;
    if (focus_ && !find(focus_)) focus_ = 0;
    const Node* f = focused();
    kept_in_ = 0;
    if (f) {
        // Whether it is in a row of a list.
        for (auto i = static_cast<std::uint32_t>(f - nodes_.data()); i > 0; i = nodes_[i].parent) {
            const auto l = std::find_if(lists_.begin(), lists_.end(), [&](const List& x) { return x.node == nodes_[i].parent; });
            if (l == lists_.end()) continue;
            kept_in_ = nodes_[l->node].id;
            kept_ = static_cast<size_t>(std::llround((nodes_[i].top - nodes_[l->node].top) / l->h));
            break;
        }
    }
    if (f && f->kind == Kind::Field) {
        const std::string_view value = words(*f);
        if (line_of_ != focus_) {
            line_ = sheet_of(value);
            line_.caret = {line_.text.size(), 0};
            line_left_ = 0;
            line_of_ = focus_;
        } else if (line_.text != value) {
            // The page made something else of it.
            line_ = sheet_of(value);
            line_.caret.at = line_.caret.mark = line_.text.size();
        }
    } else {
        line_of_ = 0;
    }
}

void Scene::layout(const std::function<void(View&)>& page) {
    nodes_.clear();
    open_.clear();
    bytes_.clear();
    acts_.clear();
    fields_.clear();
    slides_.clear();
    pages_.clear();
    pictures_.clear();
    keys_.clear();
    lists_.clear();
    where_.clear();
    scrolled_ = 0;
    room_ = 0;
    View v(*this);
    page(v);
    if (nodes_.empty()) return;
    for (size_t i = nodes_.size(); i-- > 0;) fit_width(nodes_[i]);
    nodes_[0].at = nodes_[0].clip = {0, 0, w_, h_};
    for (size_t i = 0; i < nodes_.size(); ++i) {
        Node& n = nodes_[i];
        if (n.floats) {
            const Node* row = peeker(std::string_view(bytes_).substr(n.peek, n.peek_n));
            n.at.w = std::min(n.nat_w, w_);
            n.at.x = (row ? row->at.right() : w_) - n.at.w;
            n.clip = nodes_[0].at;
        }
        grow_width(i);
    }
    for (size_t i = nodes_.size(); i-- > 0;) fit_height(i);
    settle();
}

const Node* Scene::peeker(std::string_view name) const {
    for (const Node& n : nodes_)
        if (n.peek_n && !n.floats && std::string_view(bytes_).substr(n.peek, n.peek_n) == name) return &n;
    return nullptr;
}

std::string_view Scene::pointed() const {
    if (pulled_) return {};
    const auto name = [&](const Node& n) { return std::string_view(bytes_).substr(n.peek, n.peek_n); };
    if (by_key_) {
        const Node* f = focused();
        for (auto i = f ? static_cast<std::uint32_t>(f - nodes_.data()) : 0; i > 0; i = nodes_[i].parent)
            if (nodes_[i].peek_n) return name(nodes_[i]);
        return {};
    }
    for (const Node& n : nodes_)
        if (n.peek_n && !n.floats && n.at.has(mouse_x_, mouse_y_) && n.clip.has(mouse_x_, mouse_y_)) return name(n);
    return {};
}

bool Scene::covered() {
    const Node* page = find(scrolled_);
    if (!page) return true;
    bool all = true;
    for (const List& l : lists_) {
        const auto row = [&](double y) { return static_cast<size_t>(std::clamp(y / l.h, 0.0, static_cast<double>(l.n))); };
        const double above = page->top - nodes_[l.node].top;
        const Seen now{row(above), std::min(row(above + page->at.h) + 1, l.n)};
        seen_[nodes_[l.node].id] = now;
        if (now.first < now.last && (now.first < l.from || now.last > l.to)) all = false;
    }
    return all;
}


void Scene::settle() {
    for (size_t i = 0; i < nodes_.size(); ++i) {
        Node& n = nodes_[i];
        if (n.floats) {
            // Below its row, or above it where there is more room, but never far away for a row that is out of sight.
            const Node* row = peeker(std::string_view(bytes_).substr(n.peek, n.peek_n));
            const Node* page = find(scrolled_);
            const float top = page ? page->at.y : 0;
            n.at.h = n.nat_h;
            n.at.y = -1e5f;
            if (row && row->at.bottom() > top && row->at.y < h_) {
                const float below = row->at.bottom() + 5, above = row->at.y - 5 - n.at.h;
                n.at.y = below + n.at.h <= h_ - 4 || above < top ? std::min(below, h_ - 4 - n.at.h) : above;
            }
            n.top = n.at.y;
        }
        grow_height(i);
    }
}

void Scene::fit_width(Node& n) {
    const Pad& pad = n.box.pad;
    const size_t i = static_cast<size_t>(&n - nodes_.data());
    float content = 0;
    if (n.kind == Kind::Text || n.kind == Kind::Button) {
        const Metrics m = texts_.measure(words(n), n.font, -1);
        n.line = content = m.w;
        n.nat_h = n.box.h.kind == Size::Kind::Fixed ? n.box.h.pt : m.h + pad.t + pad.b;
    } else if (n.leaf()) {
        n.nat_h = n.box.h.pt;
    } else {
        size_t count = 0;
        for (size_t j = i + 1; j < n.end; j = nodes_[j].end) {
            if (n.kind == Kind::Row) content += nodes_[j].nat_w;
            else content = std::max(content, nodes_[j].nat_w);
            ++count;
        }
        if (n.kind == Kind::Row && count > 1) content += n.box.gap * static_cast<float>(count - 1);
    }
    n.nat_w = n.box.w.kind == Size::Kind::Fixed ? n.box.w.pt : content + pad.l + pad.r;
}

void Scene::grow_width(size_t i) {
    Node& n = nodes_[i];
    const Pad& pad = n.box.pad;
    const float inner = std::max(n.at.w - pad.l - pad.r, 0.0f);
    const float x0 = n.at.x + pad.l;
    if (n.kind == Kind::Text) {
        if (n.box.h.kind != Size::Kind::Fixed && n.at.w < n.nat_w && inner < n.line) {
            n.wrapped = true;
            n.nat_h = texts_.measure(words(n), n.font, inner).h + pad.t + pad.b;
        }
        return;
    }
    if (n.leaf()) return;
    const bool enough = n.box.w.kind != Size::Kind::Fixed && n.at.w >= n.nat_w;
    if (n.kind != Kind::Row) {
        float room = inner;
        if (enough)
            for (size_t j = i + 1; j < n.end; j = nodes_[j].end) room = std::max(room, nodes_[j].nat_w);
        for (size_t j = i + 1; j < n.end; j = nodes_[j].end) {
            Node& c = nodes_[j];
            c.at.w = c.box.w.kind == Size::Kind::Fill ? room : c.box.w.kind == Size::Kind::Fixed ? c.box.w.pt : std::min(c.nat_w, room);
            const float slack = room - c.at.w;
            c.at.x = x0 + (n.kind != Kind::Col || n.box.align == Align::Start ? 0 : n.box.align == Align::Center ? slack / 2 : slack);
        }
        return;
    }
    float set = 0, hugged = 0, fill_nat = 0;
    size_t hugs = 0, fills = 0, count = 0;
    bool alike = true;
    for (size_t j = i + 1; j < n.end; j = nodes_[j].end, ++count) {
        const Node& c = nodes_[j];
        if (c.box.w.kind == Size::Kind::Fixed) set += c.box.w.pt;
        else if (c.box.w.kind == Size::Kind::Hug) hugged += c.nat_w, ++hugs;
        else {
            if (fills++ == 0) fill_nat = c.nat_w;
            else if (c.nat_w != fill_nat) alike = false;
        }
    }
    const float gaps = count > 1 ? n.box.gap * static_cast<float>(count - 1) : 0;
    const float free = std::max(inner - set - gaps, 0.0f);
    // When not all fit that want just their own width, the widest give way first.
    float most = 1e9f;
    if (!enough && hugged > free && hugs > 0) {
        most = free / static_cast<float>(hugs);
        for (size_t round = 0; round < hugs; ++round) {
            float small = 0;
            size_t large = 0;
            for (size_t j = i + 1; j < n.end; j = nodes_[j].end) {
                const Node& c = nodes_[j];
                if (c.box.w.kind != Size::Kind::Hug) continue;
                if (c.nat_w <= most) small += c.nat_w;
                else ++large;
            }
            const float next = large ? (free - small) / static_cast<float>(large) : most;
            if (next <= most + 0.01f) break;
            most = next;
        }
    }
    float share = fills ? std::max(free - hugged, 0.0f) / static_cast<float>(fills) : 0;
    if (enough && alike) share = std::max(share, fill_nat);
    float x = x0, used = gaps;
    for (size_t j = i + 1; j < n.end; j = nodes_[j].end) {
        Node& c = nodes_[j];
        c.at.w = c.box.w.kind == Size::Kind::Fixed ? c.box.w.pt : c.box.w.kind == Size::Kind::Fill ? share : std::min(c.nat_w, most);
        c.at.x = x;
        x += c.at.w + n.box.gap;
        used += c.at.w;
    }
    if (n.box.center)
        for (size_t j = i + 1; j < n.end; j = nodes_[j].end) nodes_[j].at.x += (inner - used) / 2;
}

void Scene::fit_height(size_t i) {
    Node& n = nodes_[i];
    if (n.leaf()) return;
    float h = 0;
    size_t count = 0;
    for (size_t j = i + 1; j < n.end; j = nodes_[j].end, ++count) {
        if (n.kind == Kind::Col || n.kind == Kind::Scroll) h += nodes_[j].nat_h;
        else h = std::max(h, nodes_[j].nat_h);
    }
    if ((n.kind == Kind::Col || n.kind == Kind::Scroll) && count > 1) h += n.box.gap * static_cast<float>(count - 1);
    n.nat_h = n.box.h.kind == Size::Kind::Fixed ? n.box.h.pt : h + n.box.pad.t + n.box.pad.b;
}

void Scene::grow_height(size_t i) {
    Node& n = nodes_[i];
    const Rect clip = n.box.clip || n.kind == Kind::Scroll ? n.clip.cut(n.at) : n.clip;
    if (n.leaf()) return;
    const Pad& pad = n.box.pad;
    const float inner = std::max(n.at.h - pad.t - pad.b, 0.0f);
    double y = n.top + pad.t;
    const auto height = [&](const Node& c, float room) { return c.box.h.kind == Size::Kind::Fill ? room : c.box.h.kind == Size::Kind::Fixed ? c.box.h.pt : c.nat_h; };
    if (n.kind == Kind::Row || n.kind == Kind::Stack) {
        for (size_t j = i + 1; j < n.end; j = nodes_[j].end) {
            Node& c = nodes_[j];
            c.at.h = height(c, inner);
            if (c.box.h.kind == Size::Kind::Hug) c.at.h = std::min(c.at.h, inner);
            const float slack = inner - c.at.h;
            c.top = y + (n.kind == Kind::Stack || n.box.align == Align::Start ? 0 : n.box.align == Align::Center ? slack / 2 : slack);
            c.at.y = static_cast<float>(c.top);
            c.clip = clip;
        }
        return;
    }
    float used = 0;
    size_t fills = 0, count = 0;
    for (size_t j = i + 1; j < n.end; j = nodes_[j].end, ++count) {
        if (nodes_[j].box.h.kind == Size::Kind::Fill) ++fills;
        else used += nodes_[j].nat_h;
    }
    if (count > 1) used += n.box.gap * static_cast<float>(count - 1);
    if (n.kind == Kind::Scroll) {
        room_ = std::max(used + pad.t + pad.b - n.at.h, 0.0f);
        double& down = offsets_[n.id];
        // Whole pixels, so that what is drawn can be moved.
        down = std::floor(std::clamp<double>(down, 0, room_) * scale_ + 0.5) / scale_;
        y -= down;
    }
    const float share = fills ? std::max(inner - used, 0.0f) / static_cast<float>(fills) : 0;
    for (size_t j = i + 1; j < n.end; j = nodes_[j].end) {
        Node& c = nodes_[j];
        c.at.h = height(c, share);
        c.top = y;
        c.at.y = static_cast<float>(y);
        c.clip = clip;
        y += static_cast<double>(c.at.h) + n.box.gap;
    }
}

const Node* Scene::find(Id id) const {
    const auto at = where_.find(id);
    return id && at != where_.end() ? &nodes_[at->second] : nullptr;
}

double Scene::offset() const {
    const auto at = offsets_.find(scrolled_);
    return at == offsets_.end() ? 0 : at->second;
}

void Scene::scroll(float by) {
    if (scrolled_) offsets_[scrolled_] = std::clamp<double>(offset() + by, 0, room_);
}

// Beside the page, where nothing else is.
constexpr float BAR = 14;

Rect Scene::handle() const {
    const Node* page = find(scrolled_);
    if (!page || room_ < 1) return {};
    const float h = std::max(page->at.h * page->at.h / (page->at.h + room_), 32.0f);
    return {page->at.right() - 10, page->at.y + (page->at.h - h) * static_cast<float>(offset() / room_), 6, h};
}

// Moves the handle's top to `y`.
void Scene::pull(float y) {
    const Node* page = find(scrolled_);
    const float way = page ? page->at.h - handle().h : 0;
    if (way > 0) offsets_[scrolled_] = static_cast<double>(std::clamp((y - page->at.y) / way, 0.0f, 1.0f)) * room_;
}

// --- Painting ---

Rect Scene::text_rect(const Node& n) const {
    const Pad& p = n.box.pad;
    return {n.at.x + p.l, n.at.y + p.t, std::max(n.at.w - p.l - p.r, 0.0f), std::max(n.at.h - p.t - p.b, 0.0f)};
}

std::uint64_t Scene::hovered() const {
    std::uint64_t h = handle().inset(-4).has(mouse_x_, mouse_y_);
    for (const Node& n : nodes_)
        if (n.box.style.hover.a > 0 && n.at.has(mouse_x_, mouse_y_) && n.clip.has(mouse_x_, mouse_y_)) h = (h ^ n.id) * 0x100'0000'01b3;
    return h;
}

void Scene::paint(Painter& p) {
    caret_ = {};
    std::vector<std::pair<std::uint32_t, Rect>> clips;
    for (std::uint32_t i = 0; i < nodes_.size(); ++i) {
        const Node& n = nodes_[i];
        while (!clips.empty() && clips.back().first <= i) {
            p.pop();
            clips.pop_back();
        }
        // A page may be thousands of points long, but only what is seen costs anything.
        if (n.at.cut(n.clip).h <= 0 && !n.box.clip) {
            if (!n.leaf() && n.end > i + 1 && n.at.h > 0) i = n.end - 1;
            continue;
        }
        const Style& s = n.box.style;
        const bool under = n.at.has(mouse_x_, mouse_y_) && n.clip.has(mouse_x_, mouse_y_);
        Color bg = s.bg;
        if (under && s.pressed.a > 0 && down_ == n.id) bg = s.pressed;
        else if (under && s.hover.a > 0 && (down_ == 0 || down_ == n.id)) bg = s.hover;
        const float round = std::min(s.radius, std::min(n.at.w, n.at.h) / 2);
        p.fill(n.at, round, bg);
        if (n.kind == Kind::Sheet && focus_ == n.id) p.stroke(n.at, round, s.border_w, LOOK.accent);
        else p.stroke(n.at, round, s.border_w, s.border);

        const bool ring = ring_ && focus_ == n.id && n.kind != Kind::Sheet;
        const auto focus_ring = [&](const Rect& r, float radius) {
            if (ring) p.stroke(r.inset(-3.5f), std::min(radius, std::min(r.w, r.h) / 2) + 3.5f, 1.5f, lit(LOOK.card, LOOK.text, 0.8f));
        };
        switch (n.kind) {
            case Kind::Text: p.text(words(n), n.font, text_rect(n), n.ink, n.wrapped); break;
            case Kind::Button:
                p.text(words(n), n.font, text_rect(n), n.ink);
                focus_ring(n.at, round);
                break;
            case Kind::Field:
                paint_field(p, n);
                focus_ring(n.at, round);
                break;
            case Kind::Sheet: paint_sheet(p, n); break;
            case Kind::Slider: paint_slider(p, n); break;
            case Kind::Switch: {
                const Rect track{n.at.x, n.at.y + (n.at.h - 20) / 2, 36, 20};
                p.fill(track, 10, n.on ? LOOK.accent : over(LOOK.line, LOOK.text, 0.14f));
                p.fill({track.x + (n.on ? 18.0f : 2.0f), track.y + 2, 16, 16}, 8, n.on ? LOOK.on_accent : LOOK.text);
                focus_ring(track, 10);
                break;
            }
            case Kind::Radio: {
                const Rect ring_at{n.at.x + (n.at.w - 18) / 2, n.at.y + (n.at.h - 18) / 2, 18, 18};
                if (n.on) p.fill(ring_at, 9, LOOK.on_accent);
                p.stroke(ring_at, 9, n.on ? 6.0f : 1.5f, n.on ? LOOK.accent : LOOK.faint);
                focus_ring(ring_at, 9);
                break;
            }
            case Kind::Image: p.picture(pictures_[static_cast<size_t>(n.more)], n.at); break;
            default: focus_ring(n.at, round); break;
        }
        if ((n.box.clip || n.kind == Kind::Scroll) && n.end > i + 1) {
            // What is beside the page stays where it is when that moves.
            if (n.kind == Kind::Scroll) p.push({n.at.x, n.at.y, n.at.w - BAR, n.at.h}, n.id, offset());
            else p.push(n.at);
            clips.emplace_back(n.end, n.at);
        }
    }
    while (!clips.empty()) {
        p.pop();
        clips.pop_back();
    }
    if (const Rect bar = handle(); bar.h > 0) p.fill(bar, 3, over(LOOK.line, LOOK.text, pulled_ || bar.inset(-4).has(mouse_x_, mouse_y_) ? 0.35f : 0.12f));
}

void Scene::paint_field(Painter& p, const Node& n) {
    const Rect r = text_rect(n);
    p.push(r);
    const std::string_view value = words(n);
    const bool here = focus_ == n.id && line_of_ == n.id;
    if (!here) {
        // An empty field shows what it is for, which has to look like a hint and not like text.
        p.text(value.empty() ? spoken(n) : value, n.font, r, value.empty() ? LOOK.faint : n.ink, false, false);
        p.pop();
        return;
    }
    const float x = texts_.x_of(value, n.font, line_.caret.at), all = texts_.measure(value, n.font, -1).w;
    const float room = r.w - 1.5f;
    if (all <= room) line_left_ = 0;
    else {
        const float margin = std::min(room * 0.2f, 14.0f);
        line_left_ = std::clamp(line_left_, 0.0f, all - room);
        if (x < line_left_) line_left_ = x - margin;
        else if (x > line_left_ + room) line_left_ = x - room + margin;
        line_left_ = std::clamp(line_left_, 0.0f, all - room);
    }
    if (line_.caret.at != line_.caret.mark) {
        const float m = texts_.x_of(value, n.font, line_.caret.mark);
        p.fill({r.x + std::min(x, m) - line_left_, r.y, std::abs(x - m), r.h}, 0, lit(LOOK.side, {88 / 255.0f, 132 / 255.0f, 1, 1}, 0.32f));
    }
    if (value.empty()) p.text(spoken(n), n.font, r, LOOK.faint, false, false);
    else p.text(value, n.font, {r.x - line_left_, r.y, all + 4, r.h}, n.ink, false, false);
    caret_ = {std::min(r.x + x - line_left_, r.right() - 1.5f), r.y, 1.5f, r.h};
    p.fill(caret_, 0, LOOK.text);
    p.pop();
}

// Each stretch of one colour goes out in one piece, and what is not plain text on its own, so that it cannot push later columns off the
// grid when its font is wider or narrower.
void Scene::paint_sheet(Painter& p, const Node& n) {
    const Page& page = pages_[static_cast<size_t>(n.more)];
    const Sheet& s = *page.sheet;
    const std::string_view all = s.text;
    const Font mono{.size = 13, .face = Face::Mono};
    const float cw = texts_.cell();
    const Rect r{n.at.x, n.at.y + 6, n.at.w, n.at.h - 12};
    p.push(n.at.inset(1));
    const size_t count = line_count(all), lo = s.caret.low(), hi = s.caret.high();
    size_t from = start_of(all, s.top);
    for (size_t at = s.top; at < count; ++at) {
        const float y = r.y + static_cast<float>(at - s.top) * LINE;
        if (y >= n.at.bottom()) break;
        const size_t end = line_end(all, from);
        const bool bad = page.bad == at + 1;
        if (bad) p.fill({r.x, y, r.w, LINE}, 0, over(LOOK.side, LOOK.bad, 0.14f));
        const float x0 = r.x + GUTTER;
        if (lo < hi && lo <= end && hi > from) {
            const size_t a = cells(all, from, std::max(lo, from));
            // A selection that runs on to the next line shows a little past the end of this one.
            const size_t b = hi > end ? cells(all, from, end) + 1 : cells(all, from, hi);
            if (b > s.left) {
                const size_t x = a > s.left ? a - s.left : 0;
                p.fill({x0 + static_cast<float>(x) * cw, y + 1, static_cast<float>(b - s.left - x) * cw, LINE - 2}, 0, over(LOOK.side, LOOK.accent, 0.35f));
            }
        }
        p.text(std::to_string(at + 1), {.size = 11, .face = Face::Mono, .align = Align::End}, {r.x, y, GUTTER - 12, LINE}, bad ? LOOK.bad : LOOK.faint);

        const size_t first = at_cell(all, from, s.left);
        // The left edge may fall into a wide character.
        float x = x0;
        for (size_t part = from; part < end;) {
            Ink kind{};
            size_t to = piece(all, part, end, kind);
            if (to > first) {
                const Color ink = kind == Ink::Plain ? LOOK.text : kind == Ink::Word ? LOOK.accent : kind == Ink::Number ? LOOK.good : LOOK.faint;
                for (size_t i = std::max(part, first); i < to && x < r.right();) {
                    size_t stop = i, w = 0;
                    while (stop < to && static_cast<unsigned char>(all[stop]) < 128 && all[stop] != '\t') ++stop;
                    if (stop > i) w = stop - i;
                    else stop = next_cell(all, i, w);
                    const float width = static_cast<float>(w) * cw;
                    if (all[i] != '\t') p.text(all.substr(i, stop - i), mono, {x, y, width, LINE}, ink, false, false);
                    x += width;
                    i = stop;
                }
            }
            part = to;
        }
        if (bad) p.text(page.why, {.size = 12}, {x + 20, y, std::max(r.right() - x - 28, 0.0f), LINE}, LOOK.bad);
        if (focus_ == n.id && s.caret.at >= from && s.caret.at <= end) {
            const size_t cell = cells(all, from, s.caret.at);
            if (cell >= s.left) {
                caret_ = {x0 + static_cast<float>(cell - s.left) * cw - 0.75f, y + 1, 1.5f, LINE - 2};
                p.fill(caret_, 0, LOOK.accent);
            }
        }
        from = end + 1;
    }
    p.pop();
}

void Scene::paint_slider(Painter& p, const Node& n) {
    const Slide& s = slides_[static_cast<size_t>(n.more)];
    const float rail = s.thumb > THUMB ? 8.0f : 4.0f;
    const float x = (n.at.w - s.thumb) * range_ratio(s.range, s.value), y = n.at.y + n.at.h / 2;
    p.fill({n.at.x, y - rail / 2, n.at.w, rail}, rail / 2, over(LOOK.line, LOOK.text, 0.10f));
    p.fill({n.at.x, y - rail / 2, x + s.thumb / 2, rail}, rail / 2, s.lit ? LOOK.accent : LOOK.faint);
    const Rect thumb{n.at.x + x, y - s.thumb / 2, s.thumb, s.thumb};
    p.fill(thumb, s.thumb / 2, s.lit ? LOOK.text : LOOK.muted);
    if (ring_ && focus_ == n.id) p.stroke(thumb.inset(-3.5f), s.thumb / 2 + 3.5f, 1.5f, lit(LOOK.card, LOOK.text, 0.8f));
}

// --- Input ---

const Node* Scene::hit(float x, float y) const {
    for (size_t i = nodes_.size(); i-- > 0;)
        if (nodes_[i].takes() && nodes_[i].at.has(x, y) && nodes_[i].clip.has(x, y)) return &nodes_[i];
    return nullptr;
}

void Scene::focus(Id id, bool ring) {
    focus_ = id;
    ring_ = ring;
    const Node* n = focused();
    if (n && n->kind == Kind::Field && line_of_ != id) {
        line_ = sheet_of(words(*n));
        line_.caret = {line_.text.size(), 0};
        line_left_ = 0;
        line_of_ = id;
    }
    if (ring) show_focused();
}

// Scrolls just enough to show what has the keyboard.
void Scene::show_focused() {
    const Node* n = focused();
    const Node* page = find(scrolled_);
    if (!n || !page || n <= page || static_cast<size_t>(n - nodes_.data()) >= page->end) return;
    const float above = page->at.y + 12 - n->at.y, below = n->at.bottom() + 12 - page->at.bottom();
    if (above > 0) scroll(-above);
    else if (below > 0) scroll(below);
}

void Scene::move_focus(bool back) {
    const size_t count = nodes_.size();
    const Node* now = focused();
    size_t at = now ? static_cast<size_t>(now - nodes_.data()) : back ? 0 : count - 1;
    for (size_t i = 0; i < count; ++i) {
        at = back ? (at + count - 1) % count : (at + 1) % count;
        if (nodes_[at].takes()) {
            focus(nodes_[at].id, true);
            return;
        }
    }
}

void Scene::drag(const Node& n, float x, bool done, std::vector<Act>& acts) {
    const Slide& s = slides_[static_cast<size_t>(n.more)];
    const float to = range_at(s.range, (x - n.at.x - s.thumb / 2) / (n.at.w - s.thumb));
    if (done || to != s.value) acts.push_back(s.send(to, done));
}

bool Scene::press(Id id, std::vector<Act>& acts) {
    const Node* n = find(id);
    if (!n || n->act < 0) return false;
    acts.push_back(acts_[static_cast<size_t>(n->act)]);
    return true;
}

bool Scene::slide(Id id, float value, std::vector<Act>& acts) {
    const Node* n = find(id);
    if (!n || n->kind != Kind::Slider) return false;
    const Slide& s = slides_[static_cast<size_t>(n->more)];
    acts.push_back(s.send(range_snap(s.range, value), true));
    return true;
}

std::string_view Scene::value(const Node& n) const { return n.kind == Kind::Sheet ? std::string_view(pages_[static_cast<size_t>(n.more)].sheet->text) : words(n); }

bool Scene::write(Id id, std::string_view text, std::vector<Act>& acts) {
    const Node* n = find(id);
    if (!n) return false;
    if (n->kind == Kind::Field) {
        acts.push_back({.what = Act::Do::Type, .slot = fields_[static_cast<size_t>(n->more)].slot, .text = std::string(text)});
        return true;
    }
    if (n->kind != Kind::Sheet) return false;
    sheet_input(*n, {.kind = Touch::Kind::Key, .key = 'A'}, {.mods = {.cmd = true}}, acts);
    acts.push_back({.what = Act::Do::Pasted, .text = std::string(text)});
    return true;
}

bool Scene::typed(const Node& n, After after, Clipboard& clips, std::vector<Act>& acts) {
    if (after == After::Copy || after == After::Cut) clips.put(line_.selected());
    if (after == After::Cut) line_.insert("");
    if (after == After::Paste) {
        std::string in = plain_lines(clips.get());
        // One line is all there is room for.
        std::replace(in.begin(), in.end(), '\n', ' ');
        line_.insert(in);
    }
    if (after != After::Nothing && after != After::Copy) acts.push_back({.what = Act::Do::Type, .slot = fields_[static_cast<size_t>(n.more)].slot, .text = line_.text});
    return true;
}

bool Scene::field_input(const Node& n, const Event& e, Clipboard& clips, std::vector<Act>& acts) {
    if (e.kind == Event::Kind::Text) {
        line_.insert(e.text);
        return typed(n, After::Changed, clips, acts);
    }
    const Field& f = fields_[static_cast<size_t>(n.more)];
    if (e.key == VK_RETURN && f.enters && e.mods == Mods{}) {
        acts.push_back({.what = Act::Do::Enter, .slot = f.slot});
        return true;
    }
    if (!wants(e.key, e.mods, true)) return false;
    return typed(n, line_.keyed(e.key, e.mods, {}), clips, acts);
}

void Scene::sheet_input(const Node& n, Touch t, const Event& e, std::vector<Act>& acts) const {
    const Sheet& s = *pages_[static_cast<size_t>(n.more)].sheet;
    const float cw = texts_.cell(), w = n.at.w, h = n.at.h - 12;
    const Grid grid{static_cast<size_t>(std::max(h / LINE, 1.0f)), w > GUTTER ? static_cast<size_t>((w - GUTTER) / cw) : 2};
    // The line or cell for a point, never below the first.
    const auto count = [](float x, float size, size_t first) { return static_cast<size_t>(std::max(std::floor(x / size) + static_cast<float>(first), 0.0f)); };
    t.line = count(e.y - n.at.y - 6, LINE, s.top);
    t.cell = count(e.x - n.at.x - GUTTER + cw / 2, cw, s.left);
    t.mods = e.mods;
    acts.push_back({.what = Act::Do::Sheet, .touch = std::move(t), .grid = grid});
}

bool Scene::input(const Event& e, Clipboard& clips, std::vector<Act>& acts) {
    const auto pointer = [&] {
        mouse_x_ = e.x;
        mouse_y_ = e.y;
        const std::uint64_t now = hovered();
        return std::exchange(hover_, now) != now;
    };
    const Node* held = find(down_);
    if (e.kind != Event::Kind::Cancel) by_key_ = e.kind == Event::Kind::Key || e.kind == Event::Kind::Text;
    switch (e.kind) {
        case Event::Kind::Out: {
            mouse_x_ = mouse_y_ = -1;
            return std::exchange(hover_, 0) != 0;
        }
        case Event::Kind::Move: {
            const bool different = pointer();
            if (pulled_) {
                pull(e.y - *pulled_);
                return true;
            }
            if (!held) return different;
            if (held->kind == Kind::Slider) drag(*held, e.x, false, acts);
            if (held->kind == Kind::Sheet) sheet_input(*held, {.kind = Touch::Kind::Drag}, e, acts);
            if (held->kind == Kind::Field && line_of_ == down_) {
                line_.place(texts_.at_x(line_.text, held->font, e.x - text_rect(*held).x + line_left_), true);
                return true;
            }
            return different || held->kind == Kind::Button;
        }
        case Event::Kind::Down: {
            pointer();
            if (const Rect bar = handle(); bar.h > 0 && e.x >= bar.x - 4 && e.y >= find(scrolled_)->at.y) {
                // Beside the handle, it comes to the pointer.
                pulled_ = bar.inset(-4).has(e.x, e.y) ? e.y - bar.y : bar.h / 2;
                pull(e.y - *pulled_);
                return true;
            }
            const Node* n = hit(e.x, e.y);
            const bool was_here = n && focus_ == n->id;
            down_ = n ? n->id : 0;
            if (!was_here) focus(down_, false);
            ring_ = false;
            if (!n) return true;
            if (n->kind == Kind::Slider) drag(*n, e.x, false, acts);
            if (n->kind == Kind::Sheet) sheet_input(*n, {.kind = Touch::Kind::Press, .clicks = e.clicks, .extend = e.mods.shift}, e, acts);
            if (n->kind == Kind::Field) {
                const size_t at = texts_.at_x(line_.text, n->font, e.x - text_rect(*n).x + line_left_);
                line_.touch({.kind = Touch::Kind::Press, .cell = cells(line_.text, 0, at), .clicks = e.clicks, .extend = e.mods.shift && was_here}, {});
            }
            return true;
        }
        case Event::Kind::Up: {
            const bool different = pointer() || pulled_;
            pulled_.reset();
            down_ = 0;
            if (!held) return different;
            if (held->kind == Kind::Slider) drag(*held, e.x, true, acts);
            else if (held->act >= 0 && hit(e.x, e.y) == held) press(held->id, acts);
            return true;
        }
        case Event::Kind::Cancel: {
            down_ = 0;
            pulled_.reset();
            if (held && held->kind == Kind::Slider) acts.push_back(slide_of(*held).send(slide_of(*held).value, true));
            return held != nullptr;
        }
        case Event::Kind::Wheel: {
            const Node* n = hit(e.x, e.y);
            if (n && n->kind == Kind::Sheet) {
                sheet_input(*n, {.kind = Touch::Kind::Wheel, .dy = e.dy}, e, acts);
                return false;
            }
            const double before = offset();
            scroll(e.dy);
            return offset() != before;
        }
        case Event::Kind::Text: {
            const Node* n = focused();
            if (!n) return false;
            if (n->kind == Kind::Sheet) sheet_input(*n, {.kind = Touch::Kind::Text, .text = e.text}, e, acts);
            return n->kind == Kind::Field && field_input(*n, e, clips, acts);
        }
        case Event::Kind::Key: break;
    }
    const Node* n = focused();
    const bool bare = e.mods == Mods{};
    if (n) {
        const bool go = bare && (e.key == VK_RETURN || e.key == VK_SPACE);
        if (n->kind == Kind::Field) {
            if (field_input(*n, e, clips, acts)) return true;
        } else if (n->kind == Kind::Sheet) {
            if (wants(e.key, e.mods, false)) {
                sheet_input(*n, {.kind = Touch::Kind::Key, .key = e.key}, e, acts);
                return true;
            }
        } else if (n->kind == Kind::Slider && bare) {
            const Slide& s = slides_[static_cast<size_t>(n->more)];
            const float step = s.range.step;
            float to = s.value;
            switch (e.key) {
                case VK_LEFT: to = range_snap(s.range, to - step); break;
                case VK_RIGHT:
                case VK_RETURN:
                case VK_SPACE: to = range_snap(s.range, to + step); break;
                case VK_NEXT: to = range_snap(s.range, to - step * 10); break;
                case VK_PRIOR: to = range_snap(s.range, to + step * 10); break;
                case VK_HOME: to = s.range.lo; break;
                case VK_END: to = s.range.hi; break;
                default: n = nullptr;
            }
            if (n) {
                ring_ = true;
                acts.push_back(s.send(to, true));
                return true;
            }
        } else if (go && n->act >= 0) {
            ring_ = true;
            if (!e.again) press(n->id, acts);
            return true;
        }
    }
    if (e.key == VK_TAB && !e.mods.cmd && !e.mods.alt) {
        move_focus(e.mods.shift);
        return true;
    }
    n = focused();
    // Letters that are shortcuts elsewhere are only letters where text goes.
    const bool writes = n && (n->kind == Kind::Field || n->kind == Kind::Sheet) && !e.mods.cmd && ((e.key >= '0' && e.key <= 'Z') || e.key == VK_SPACE);
    if (writes) return false;
    for (const Shortcut& k : keys_) {
        if (k.key != e.key || !(k.mods == e.mods)) continue;
        const Act& a = acts_[static_cast<size_t>(k.act)];
        if (!e.again || a.what == Act::Do::Scroll) acts.push_back(a);
        return true;
    }
    return false;
}

}  // namespace menu::ui
