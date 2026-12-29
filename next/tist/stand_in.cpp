#include "tist/stand_in.h"

#include <algorithm>

#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include "core/clock.h"
#include "core/codec.h"
#include "json/json.h"
#include "lang/lang.h"
#include "tist/files.h"

namespace tist {

namespace {

constexpr DWORD TURN = 4;
// How long the next theme takes to load.
constexpr std::uint64_t LOAD = 300'000'000;

// A picture as wide as asked, 16 to 9.
std::vector<std::uint8_t> painted(UINT side) {
    using Microsoft::WRL::ComPtr;
    const UINT w = side, h = std::max(side * 9 / 16, 1u);
    std::vector<std::uint8_t> pixels(std::size_t{w} * h * 3, 255), png;
    for (std::size_t i = 0; i < std::size_t{w} * h; ++i) pixels[i * 3] = static_cast<std::uint8_t>(i % w * 240 / w);
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> page;
    ComPtr<IStream> out;
    out.Attach(SHCreateMemStream(nullptr, 0));
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    STATSTG about{};
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(out.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&page, nullptr)) && SUCCEEDED(page->Initialize(nullptr)) && SUCCEEDED(page->SetSize(w, h)) && SUCCEEDED(page->SetPixelFormat(&format)) &&
        SUCCEEDED(page->WritePixels(h, w * 3, static_cast<UINT>(pixels.size()), pixels.data())) && SUCCEEDED(page->Commit()) && SUCCEEDED(encoder->Commit()) &&
        SUCCEEDED(out->Stat(&about, STATFLAG_NONAME)) && SUCCEEDED(out->Seek({}, STREAM_SEEK_SET, nullptr))) {
        png.resize(about.cbSize.LowPart);
        out->Read(png.data(), about.cbSize.LowPart, nullptr);
    }
    return png;
}

core::Reply refusal(string why) { return core::reply::Error{{.text = std::move(why)}}; }

struct Stage {
    string root, file;
    Json changes;
    core::Show show;
    Strings themes;
    std::vector<std::pair<string, string>> patterns;
    // What `play` holds, and what the inputs were read from.
    std::optional<string> held;
    string source;
    struct Dial {
        core::Dial at;
        double left = 0;
        bool set = false;
    };
    std::vector<Dial> dials;
    std::size_t turns = 0;
    std::uint64_t wanted = 0;
    // Changed since callers were last told.
    bool news = true;

    explicit Stage(string folder) : root(std::move(folder)) {
        string why;
        std::replace(root.begin(), root.end(), '\\', '/');
        file = text_of(read_file(root + "/show.json", why).value_or(""));
        for (const lang::Builtin& b : lang::BUILTINS) patterns.emplace_back(b.name, b.source);
        look_into("");
        settle({}, why);
    }

    void look_into(const string& at) {
        for (const Entry& e : list_folder(root + "/" + at)) {
            if (e.folder) {
                themes.push_back(at + e.name);
                look_into(at + e.name + "/");
            } else if (string why; e.name.ends_with(".pattern")) {
                const string body = text_of(read_file(root + "/" + at + e.name, why).value_or(""));
                patterns.emplace_back(at + e.name.substr(0, e.name.size() - 8), body);
            }
        }
    }

    // Takes these changes in place of those it had, if they make a show.
    bool settle(const Json& next, string& why) {
        core::Misread bad;
        const auto made = json::resolve(file, next, bad);
        why = bad.why;
        if (!made) return false;
        changes = next;
        show = *made;
        news = true;
        return true;
    }

    std::pair<string, string> playing() const {
        if (held) {
            for (const auto& p : patterns) {
                if (p.second == *held) return p;
            }
            lang::Error none;
            const auto read = lang::read(*held, none);
            return {read ? read->name : "", *held};
        }
        const auto only = std::find_if(show.patterns.begin(), show.patterns.end(), [](const auto& p) { return p.second.only; });
        for (const auto& p : patterns) {
            if (only == show.patterns.end() || p.first == only->first) return p;
        }
        return {};
    }

    // Follows another choice and the values set for inputs, which take `over` seconds to get there.
    void choose(float over) {
        const string now = playing().second;
        if (now != source) {
            lang::Error none;
            const auto read = lang::read(now, none);
            dials.clear();
            for (const core::Input& i : read ? read->inputs : std::vector<core::Input>{}) {
                const auto low = static_cast<float>(i.low), high = static_cast<float>(i.high), start = static_cast<float>(i.start);
                dials.push_back({{i.name, low, high, start, start, start, i.time}});
            }
            source = now;
        }
        for (Dial& d : dials) {
            float goal = d.at.start;
            for (const auto& i : show.inputs) {
                if (i.first == d.at.name) goal = std::clamp(i.second, d.at.low, d.at.high);
            }
            if (goal != d.at.goal) d.at.goal = goal, d.left = static_cast<double>(over);
            // Nothing has been seen yet, so there is nothing to glide from; and what is to take no time is there already.
            if (!d.set || d.left <= 0) d.at.now = d.at.goal, d.set = true;
        }
    }

    void glide(double seconds) {
        for (Dial& d : dials) {
            d.at.now = seconds >= d.left ? d.at.goal : d.at.now + (d.at.goal - d.at.now) * static_cast<float>(seconds / d.left);
            d.left -= std::min(seconds, d.left);
        }
    }

    core::reply::Look look() const {
        core::reply::Look l{show, {}};
        l.now.folder = root;
        l.now.pattern = playing().first;
        l.now.held = held.has_value();
        l.now.loading = wanted != 0;
        l.now.found_themes = themes;
        for (std::size_t i = 0; i < std::min<std::size_t>(themes.size(), 2); ++i) l.now.themes.push_back(themes[(turns + i) % themes.size()]);
        for (const auto& p : patterns) l.now.found_patterns.push_back(p.first);
        for (const Dial& d : dials) l.now.inputs.push_back(d.at);
        l.now.changed = changes.kind == Json::Kind::Object;
        return l;
    }

    core::Reply answer(const core::Request& request) {
        using namespace core::ask;
        string why;
        core::reply::Ok ok;
        if (std::holds_alternative<Look>(request)) return look();
        if (const auto* c = std::get_if<Change>(&request)) {
            if (!settle(core::overlay(changes, c->show), why)) return refusal(why);
            choose(c->over);
        } else if (std::holds_alternative<Reset>(request)) {
            settle({}, why);
            choose(core::GLIDE);
        } else if (std::holds_alternative<Save>(request)) {
            const string text = core::merged(file, changes);
            if (!write_file(root + "/show.json", text, why)) return refusal(why);
            file = text;
            settle({}, why);
        } else if (std::holds_alternative<Next>(request) || std::holds_alternative<Bring>(request)) {
            wanted = core::now_ns();
        } else if (const auto* p = std::get_if<Play>(&request)) {
            lang::Error bad;
            if (!p->source.empty() && !lang::read(p->source, bad)) return core::reply::Error{{"", bad.line, bad.col, bad.message}};
            held = p->source.empty() ? std::nullopt : std::optional(p->source);
            news = true;
            choose(core::GLIDE);
        } else if (const auto* r = std::get_if<Read>(&request)) {
            for (const auto& one : patterns) {
                if (one.first == r->pattern) return core::reply::Source{one.second};
            }
            return refusal("there is no pattern called " + r->pattern);
        } else if (const auto* picture = std::get_if<Picture>(&request)) {
            return core::reply::Picture{painted(picture->side)};
        } else if (const auto* see = std::get_if<See>(&request)) {
            const auto png = painted(1920);
            if (!write_file(see->path, {reinterpret_cast<const char*>(png.data()), png.size()}, why)) return refusal(why);
        }
        return ok;
    }
};

}  // namespace

StandIn::StandIn(std::uint32_t number, string folder, std::uint16_t port, bool hidden) : folder_(std::move(folder)), hidden_(hidden), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
    wire::Error why;
    door_ = wire::Server::open(why, number);
    if (!door_) return;
    if (port) door_->share_at({true, false, string(CODE)}, 0x0100'007F, port);
    thread_ = std::thread([this] { live(); });
}

StandIn::~StandIn() {
    stop_ = true;
    SetEvent(wake_);
    if (thread_.joinable()) thread_.join();
    CloseHandle(wake_);
}

void StandIn::live() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        Stage stage(folder_);
        string why;
        if (hidden_) stage.settle(object({{"screen", text("hidden")}}), why);
        stage.choose(0);
        std::uint64_t before = core::now_ns();
        for (bool playing = true; playing && !stop_;) {
            const std::uint64_t now = core::now_ns();
            stage.glide(static_cast<double>(now - before) / 1e9);
            before = now;
            if (stage.wanted != 0 && now - stage.wanted > LOAD) stage.wanted = 0, ++stage.turns, stage.news = true;
            while (auto asked = door_->poll()) {
                if (const auto* open = std::get_if<core::ask::Open>(&asked->request)) {
                    stage = Stage(open->folder);
                    stage.choose(0);
                }
                playing &= !std::holds_alternative<core::ask::Quit>(asked->request);
                door_->answer(*asked, stage.answer(asked->request));
            }
            if (stage.news) door_->changed();
            stage.news = false;
            // It has things to do in between, as a player has.
            const HANDLE both[] = {wake_, door_->ready()};
            WaitForMultipleObjects(2, both, FALSE, std::min(TURN, door_->rest()));
        }
        door_.reset();
    }
    CoUninitialize();
    ended_ = true;
}

}  // namespace tist
