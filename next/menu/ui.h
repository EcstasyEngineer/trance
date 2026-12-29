// A small toolkit on DirectWrite. The whole page is said again whenever something changed: rows, columns, stacks and one
// scrolled column hold texts, buttons, fields and a few drawn controls. Points are 1/96 inch; the target's scale does the rest.
#pragma once

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "menu/act.h"

struct IDWriteFactory;
struct IDWriteFontCollection;
struct IDWriteTextFormat;
struct IDWriteTextLayout;
struct IDWriteFontFace;

namespace menu::ui {

// A COM pointer, no more than is needed here.
template <class T>
class Com {
public:
    Com() = default;
    Com(Com&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
    Com& operator=(Com&& o) noexcept {
        std::swap(p_, o.p_);
        return *this;
    }
    ~Com() { reset(); }
    void reset() {
        if (T* p = std::exchange(p_, nullptr)) p->Release();
    }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T** out() {
        reset();
        return &p_;
    }

private:
    T* p_ = nullptr;
};

struct Color {
    float r = 0, g = 0, b = 0, a = 0;
};
constexpr Color rgb(std::uint32_t hex) { return {static_cast<float>(hex >> 16 & 255) / 255, static_cast<float>(hex >> 8 & 255) / 255, static_cast<float>(hex & 255) / 255, 1}; }
// `top` laid over `base`: as the eye counts, and as light adds up.
Color over(Color base, Color top, float a);
Color lit(Color base, Color top, float a);

struct Look {
    Color bg = rgb(0x14151a), side = rgb(0x0e0f13), card = rgb(0x1b1d24), line = rgb(0x292c36), raised = rgb(0x272a34);
    Color text = rgb(0xeceef4), muted = rgb(0xa4a9b8), faint = rgb(0x7c8193);
    Color accent = rgb(0xa99bff), on_accent = rgb(0x14121f), good = rgb(0x86d3a2), warn = rgb(0xe6bc6f), bad = rgb(0xf3938d);
};
inline constexpr Look LOOK;

enum class Face : std::uint8_t { Regular, Medium, Semibold, Mono };
enum class Align : std::uint8_t { Start, Center, End };
struct Font {
    float size = 13;
    Face face = Face::Regular;
    Align align = Align::Start;
};

struct Pad {
    float l = 0, t = 0, r = 0, b = 0;
    static constexpr Pad xy(float x, float y) { return {x, y, x, y}; }
};
struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool has(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    Rect inset(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    Rect cut(const Rect& o) const;
};

struct Size {
    enum class Kind : std::uint8_t { Hug, Fill, Fixed } kind = Kind::Hug;
    float pt = 0;
};
inline constexpr Size FILL{Size::Kind::Fill}, HUG{Size::Kind::Hug};
constexpr Size fixed(float pt) { return {Size::Kind::Fixed, pt}; }

inline constexpr float ROUND = 1e6f;  // a radius as large as fits

struct Style {
    Color bg{}, hover{}, pressed{}, border{};
    float border_w = 0, radius = 0;
};
struct Box {
    Size w = FILL, h = HUG;
    float gap = 0;
    Align align = Align::Start;  // across
    bool center = false;         // along
    Pad pad{};
    Style style{};
    bool clip = false;
};

// Where something is in the page, by the names on the way there. It stays the same from one drawing to the next.
using Id = std::uint64_t;
struct Key {
    std::string_view name;
    size_t ix = SIZE_MAX;
    Key(const char* s) : name(s) {}
    Key(std::string_view s) : name(s) {}
    Key(size_t i) : ix(i) {}
    Key(std::string_view s, size_t i) : name(s), ix(i) {}
};
Id child(Id parent, Key key);
template <class... K>
Id path(Id id, K... keys) {
    ((id = child(id, Key(keys))), ...);
    return id;
}

// A slider's range. `log` spreads low values out, as pitches and times need. With `square` the low end gets more of the way, for what
// the eye notices most when there is little of it.
struct Range {
    float lo = 0, hi = 1, step = 0.01f;
    bool log = false, square = false;
};
float range_snap(const Range& r, float x);
float range_ratio(const Range& r, float x);
float range_at(const Range& r, float ratio);

inline constexpr float THUMB = 14.0f;
// On the page for live use, where there is no time to aim.
inline constexpr float BIG_THUMB = 22.0f;

using Send = std::function<Act(float, bool)>;

enum class Role : std::uint8_t { None, Button, Switch, Choice, Radio, Slider, Field, Editor, Heading, Text, Image, Live };

struct Node {
    enum class Kind : std::uint8_t { Row, Col, Stack, Scroll, Text, Button, Field, Switch, Radio, Slider, Sheet, Image };
    Kind kind = Kind::Row;
    Role role = Role::None;
    // Chosen, checked or on.
    bool on = false;
    bool wrapped = false;
    Id id = 0;
    std::uint32_t parent = 0, end = 0;
    Box box;
    Font font;
    Color ink{};
    std::uint32_t text = 0, text_n = 0, spoken = 0, spoken_n = 0;
    // What a press does, or for a field what Enter does: an index into the acts, or -1.
    int act = -1;
    // Of a field, slider, sheet or image: an index into its own list.
    int more = -1;
    float nat_w = 0, nat_h = 0, line = 0;
    // `at.y`, exact also far outside of the window.
    double top = 0;
    Rect at, clip;
    bool leaf() const { return kind >= Kind::Text; }
    // What there is to see of it while the pointer or the keyboard is on it.
    std::uint32_t peek = 0, peek_n = 0;
    // Over the page, beside the node with this peek.
    bool floats = false;
    // Keys and presses can go to it.
    bool takes() const { return act >= 0 || kind == Kind::Field || kind == Kind::Slider || kind == Kind::Sheet; }
};

struct Metrics {
    // `base` is where the letters of the first line stand.
    float w = 0, h = 0, base = 0;
};

// Texts, laid out once and kept while they are used.
class Texts {
public:
    Texts();
    ~Texts();
    bool ok() const { return static_cast<bool>(factory_); }
    // `width` below 0: on one line. `cut`: on one line, with an ellipsis where it ends too soon.
    IDWriteTextLayout* layout(std::string_view text, const Font& font, float width, bool cut);
    Metrics measure(std::string_view text, const Font& font, float width);
    // The distance from the start to byte `at`, and the byte nearest to a distance.
    float x_of(std::string_view text, const Font& font, size_t at);
    size_t at_x(std::string_view text, const Font& font, float x);
    float cell();
    // One letter of a laid out text: where it stands from the text's corner, in points.
    struct Letter {
        std::uint16_t face = 0, index = 0;
        float em = 0, x = 0, y = 0;
    };
    const std::vector<Letter>& letters(std::string_view text, const Font& font, float width, bool cut);
    // How much a letter covers of the pixels around its place, once or, when smoothed for a screen, for red, green and blue.
    struct Mask {
        int x = 0, y = 0, w = 0, h = 0;
        std::vector<std::uint8_t> cover;
    };
    const Mask& mask(const Letter& l, float scale, int quarter, bool clear);
    // How strongly a letter of this much red, green or blue is drawn, by how much it covers.
    using Strength = std::array<std::uint8_t, 256>;
    const Strength& strength(int channel, bool clear);
    // As the person set it in Windows.
    float gamma();
    // Forgets what was not used since the last time.
    void sweep();

private:
    struct Laid {
        Com<IDWriteTextLayout> layout;
        std::vector<Letter> letters;
        bool spelled = false;
        Metrics size;
        unsigned used = 0;
    };
    Laid& laid(std::string_view text, const Font& font, float width, bool cut);
    Com<IDWriteFactory> factory_;
    Com<IDWriteFontCollection> variable_;
    std::vector<Com<IDWriteFontFace>> faces_;
    std::unordered_map<std::uint64_t, Mask> masks_;
    std::map<int, Strength> strengths_;
    float gamma_ = 0;
    bool blue_first_ = false;
    std::map<std::uint32_t, Com<IDWriteTextFormat>> formats_;
    std::unordered_map<std::string, Laid> laid_;
    unsigned turn_ = 0;
    float cell_ = 0;
};

// Pictures by a number that changes with their content.
struct Picture {
    std::uint64_t rev = 0;
    std::uint32_t w = 0, h = 0;
    const std::vector<std::uint8_t>* rgba = nullptr;
};

// Whole pixels, as Windows' RECT has them.
struct Pixels {
    int l = 0, t = 0, r = 0, b = 0;
    bool empty() const { return l >= r || t >= b; }
    Pixels cut(const Pixels& o) const;
    Pixels with(const Pixels& o) const;
    bool operator==(const Pixels&) const = default;
};

// Everything on a page as it is to be drawn, in order.
struct Drawing {
    struct Step {
        enum class Kind : std::uint8_t { Fill, Stroke, Text, Picture } kind;
        // `moves`: it is part of what scrolls.
        // `over`: it lies over that.
        bool wrap = false, cut = false, moves = false, over = false;
        Font font;
        Color color;
        Rect at, clip;
        float radius = 0, w = 0;
        std::uint32_t text = 0, text_n = 0;
        // Of a text; kept as long as the text itself.
        const std::vector<Texts::Letter>* letters = nullptr;
        Picture picture;
        // The pixels inside of `marks` that it covers wholly with `color`, if it does. For one with round corners that is all but them and
        // its edges, given as what is left when `corner` pixels are taken off sideways or upright.
        Pixels solid;
        int corner = 0;
        // Where it leaves a mark, and what it is: the same number means the same marks, but for how far the page is scrolled.
        Pixels marks;
        std::uint64_t what = 0;
    };
    std::vector<Step> steps;
    std::string bytes;
    // The part that scrolls: which it is, where, and how many pixels it is down.
    Id page = 0;
    Pixels view;
    int down = 0;
};
// What has to be drawn to come from one drawing to the next, and by how many pixels the scrolled part can be moved up first.
struct Change {
    int up = 0;
    std::vector<Pixels> parts;
};
Change change(const Drawing& from, const Drawing& to, const Pixels& all);

// A part of a drawing, taken apart: plain rectangles, to be filled in this order, and then what is over them and has to be drawn.
struct Pieces {
    struct Plain {
        Pixels at;
        Color color;
    };
    std::vector<Plain> plain;
    std::vector<Pixels> drawn;
};
// Whether the part is covered wholly by a step that is one plain colour there.
bool covers(const Drawing::Step& s, const Pixels& part);
void take_apart(const Drawing& d, const Pixels& part, Pieces& into);

// Memory for a part of a page, row after row, as blue, green, red and nothing.
struct Canvas {
    std::uint32_t* bits;
    Pixels part;
};
// Draws what shows in the canvas. With `clear` letters are smoothed as Windows is set.
void ink(const Drawing& d, Texts& texts, const Canvas& to, float scale, bool clear);

// Notes down what is drawn.
class Painter {
public:
    explicit Painter(Texts& texts);
    ~Painter();
    Painter(const Painter&) = delete;

    void begin(float scale);
    void fill(const Rect& r, float radius, Color c);
    void stroke(const Rect& r, float radius, float w, Color c);
    // The line of text stands in the middle of `r`; with `wrap` it begins at its top and goes on for as many lines as it takes.
    void text(std::string_view s, const Font& font, const Rect& r, Color c, bool wrap = false, bool cut = true);
    void picture(const Picture& p, const Rect& r);
    // What follows shows only inside of `clip`, until the `pop`. With `page` it is the part that scrolls, `down` points down.
    void push(const Rect& clip, Id page = 0, double down = 0);
    void pop();
    Drawing take() { return std::move(d_); }

    Texts& texts;

private:
    Rect settled(const Rect& r) const;
    void add(Drawing::Step s, const Rect& marks);
    struct Clip {
        Rect own, all;
        bool page;
    };
    Drawing d_;
    std::vector<Clip> clips_;
    float scale_ = 1;
    // Pixels.
    std::int64_t down_ = 0;
    bool moves_ = false;
};

struct Clipboard {
    virtual ~Clipboard() = default;
    virtual std::string get() = 0;
    virtual void put(const std::string& text) = 0;
};

struct Event {
    enum class Kind : std::uint8_t { Move, Out, Down, Up, Cancel, Wheel, Key, Text };
    Kind kind = Kind::Move;
    float x = 0, y = 0;
    int clicks = 1;
    float dy = 0;  // points; more is further down
    std::uint32_t key = 0;
    Mods mods;
    // A key that is held down.
    bool again = false;
    std::string text;
};

class Scene;

// Says a page. A `Scope` is open until it goes away.
class View {
public:
    class Scope {
    public:
        explicit Scope(View& v) : v_(v) {}
        ~Scope() { v_.close(); }
        Scope(const Scope&) = delete;

    private:
        View& v_;
    };

    // Begins a row that a `Scope` made later ends.
    void begin_row(Key key, const Box& box) { begin(Node::Kind::Row, key, box); }
    [[nodiscard]] Scope row(Key key, const Box& box = {}) { return open(Node::Kind::Row, key, box); }
    [[nodiscard]] Scope col(Key key, const Box& box = {}) { return open(Node::Kind::Col, key, box); }
    // Beside each other where there is room, or else below each other.
    [[nodiscard]] Scope either(bool row, Key key, const Box& box = {}) { return open(row ? Node::Kind::Row : Node::Kind::Col, key, box); }
    [[nodiscard]] Scope stack(Key key, const Box& box = {}) { return open(Node::Kind::Stack, key, box); }
    [[nodiscard]] Scope scroll(Key key, const Box& box) { return open(Node::Kind::Scroll, key, box); }
    // A row that is one large control. `spoken` is its name for a screen reader.
    [[nodiscard]] Scope press(Key key, const Box& box, std::string_view spoken, Role role, bool on, Act act);

    void rect(Key key, Size w, Size h, const Style& style = {});
    void text(Key key, std::string_view s, Font font, Color ink, Size w = HUG, Size h = HUG, Pad pad = {}, Role role = Role::Text);
    void button(Key key, std::string_view label, std::string_view spoken, Font font, Color ink, const Box& box, Role role, bool on, Act act);
    // `hint` is shown while it is empty, and is its name.
    void field(Key key, std::string_view hint, Slot slot, std::string_view value, Size w, bool enters);
    void toggle(Key key, std::string_view spoken, bool on, bool radio, Act act);
    void slider(Key key, std::string_view spoken, std::string_view shown, float value, const Range& r, float width, bool lit, float thumb, Send send);
    void sheet(Key key, std::string_view spoken, const Sheet& sheet, size_t bad_line, std::string_view bad);
    void image(Key key, std::string_view spoken, float w, float h, const Picture& p);
    // `n` rows below each other, each `h` high, of which only those in sight or near it are said, and the one that has the keyboard. Lists
    // may have many thousands.
    void rows(Key key, size_t n, float h, const std::function<void(size_t)>& one);
    // Names what the innermost open row shows more of while the pointer or the keyboard rests on it: see `Scene::pointed`.
    void peeks(std::string_view name);
    // A box over everything else, beside the row that `peeks` at `name`, as wide as it needs. Said after all the rest is closed.
    [[nodiscard]] Scope beside(Key key, std::string_view name, const Box& box);
    // A key for the whole window, unless what has the keyboard wants it.
    void key(std::uint32_t key, Mods mods, Act act);

    float width() const;
    float height() const;

private:
    friend class Scene;
    explicit View(Scene& s) : s_(s) {}
    void begin(Node::Kind kind, Key key, const Box& box);
    Scope open(Node::Kind kind, Key key, const Box& box) {
        begin(kind, key, box);
        return Scope(*this);
    }
    Node& add(Node::Kind kind, Key key);
    void close();
    Scene& s_;
};

// A window's content: what is on it, and where the pointer and the keyboard are.
class Scene {
public:
    explicit Scene(Texts& texts) : texts_(texts) {}

    // Says and lays out everything anew.
    void build(float w, float h, const std::function<void(View&)>& page);
    // Whether every row that is in sight has been said. If not, it is time to `build`.
    bool covered();
    // Lays out heights again, after scrolling. Whatever is scrolled goes down by whole pixels of this size.
    void settle();
    void scale(float s) { scale_ = s; }
    void paint(Painter& p);
    // What comes of an event. True when something looks different although nobody did anything.
    bool input(const Event& e, Clipboard& clips, std::vector<Act>& acts);
    void scroll(float by);

    const Node* find(Id id) const;
    const Node* focused() const { return find(focus_); }
    void focus(Id id, bool ring);
    // Presses a control, as a screen reader or a test does.
    bool press(Id id, std::vector<Act>& acts);
    bool slide(Id id, float value, std::vector<Act>& acts);
    bool write(Id id, std::string_view text, std::vector<Act>& acts);
    // All of the text in the editor or a field.
    std::string_view value(const Node& n) const;
    std::string_view words(const Node& n) const { return std::string_view(bytes_).substr(n.text, n.text_n); }
    std::string_view spoken(const Node& n) const { return n.spoken_n ? std::string_view(bytes_).substr(n.spoken, n.spoken_n) : words(n); }
    const std::vector<Node>& nodes() const { return nodes_; }
    // The scrolled column, how far it is down and how far it can go.
    double offset() const;
    // What the pointer or the keyboard is on, whichever moved last, or nothing.
    std::string_view pointed() const;
    // Where the scroll bar's handle is, or an empty one.
    Rect handle() const;
    float room() const { return room_; }
    // Where the caret is, for whoever composes characters there.
    Rect caret() const { return caret_; }
    // A slider's value as text and as a number, for a screen reader.
    struct Slide {
        float value = 0;
        Range range;
        std::string shown;
        bool lit = true;
        float thumb = THUMB;
        Send send;
    };
    const Slide& slide_of(const Node& n) const { return slides_[static_cast<size_t>(n.more)]; }

private:
    friend class View;
    struct Field {
        Slot slot;
        bool enters = false;
    };
    struct Page {
        const Sheet* sheet;
        size_t bad;
        std::string why;
    };
    // A list whose rows from `from` up to `to` are there.
    struct List {
        std::uint32_t node;
        size_t n;
        float h;
        size_t from, to;
    };
    struct Seen {
        size_t first = 0, last = 0;
    };
    struct Shortcut {
        std::uint32_t key;
        Mods mods;
        int act;
    };

    std::uint32_t text(std::string_view s) {
        bytes_ += s;
        return static_cast<std::uint32_t>(bytes_.size() - s.size());
    }
    int act(Act a) {
        acts_.push_back(std::move(a));
        return static_cast<int>(acts_.size() - 1);
    }
    void fit_width(Node& n);
    void grow_width(size_t i);
    void fit_height(size_t i);
    void grow_height(size_t i);
    const Node* hit(float x, float y) const;
    bool typed(const Node& n, After after, Clipboard& clips, std::vector<Act>& acts);
    bool field_input(const Node& n, const Event& e, Clipboard& clips, std::vector<Act>& acts);
    void sheet_input(const Node& n, Touch t, const Event& e, std::vector<Act>& acts) const;
    void drag(const Node& n, float x, bool done, std::vector<Act>& acts);
    void move_focus(bool back);
    void layout(const std::function<void(View&)>& page);
    void pull(float y);
    const Node* peeker(std::string_view name) const;
    // Which nodes the pointer is over, in one number.
    std::uint64_t hovered() const;
    void show_focused();
    Rect text_rect(const Node& n) const;
    void paint_field(Painter& p, const Node& n);
    void paint_sheet(Painter& p, const Node& n);
    void paint_slider(Painter& p, const Node& n);

    Texts& texts_;
    float w_ = 0, h_ = 0, scale_ = 1;
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> open_;
    std::string bytes_;
    std::vector<Act> acts_;
    std::vector<Field> fields_;
    std::vector<Slide> slides_;
    std::vector<Page> pages_;
    std::vector<Picture> pictures_;
    std::vector<Shortcut> keys_;
    std::vector<List> lists_;
    std::unordered_map<Id, Seen> seen_;
    // The list and the row in it that has the keyboard.
    Id kept_in_ = 0;
    size_t kept_ = 0;
    std::unordered_map<Id, std::uint32_t> where_;

    Id focus_ = 0, down_ = 0;
    float mouse_x_ = -1, mouse_y_ = -1;
    std::uint64_t hover_ = 0;
    bool ring_ = false;
    // The keyboard did something after the pointer did.
    bool by_key_ = false;
    // The field that has the keyboard, as it is being edited.
    Sheet line_;
    Id line_of_ = 0;
    float line_left_ = 0;
    // Whole pixels, in points.
    std::unordered_map<Id, double> offsets_;
    // While the scroll bar is held: how far below its top.
    std::optional<float> pulled_;
    Id scrolled_ = 0;
    float room_ = 0;
    Rect caret_;
};

}  // namespace menu::ui
