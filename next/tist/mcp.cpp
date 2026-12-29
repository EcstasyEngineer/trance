// The same console for an agent: MCP over standard input and output, one JSON-RPC message a line, with three tools. The descriptions
// are those of the settings and commands; only what an agent has to know beyond them is written here.
#include <windows.h>
// After windows.h.
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>

#include "core/codec.h"
#include "json/json.h"
#include "tist/commands.h"
#include "tist/files.h"
#include "tist/mcp.h"
#include "wire/wire.h"

namespace tist {

namespace {

// Protocol revisions whose handshake, tool list and tool results this serves. The first is offered to anyone else.
constexpr string_view REVISIONS[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
constexpr std::size_t LONGEST_MESSAGE = 4194304;
// More pixels cost an agent more and show it nothing. `SEE` says this number too.
constexpr UINT LONGEST_SIDE = 1200;
// Hosts give up on a tool after a minute or so. The inputs of a pattern can take longer, because the player moves those.
constexpr float LONGEST_TOOL_GLIDE = 45.0f;

constexpr string_view INSTRUCTIONS =
    "trance shows patterned pictures, words and a spiral from a folder, over a drone, to hold attention and deepen absorption. Call look first. If nothing runs, change with open starts it on a folder; ask the person which. A player started that way is hidden and silent: once the person is ready, change with show {\"screen\":null} shows it. Steer the playing pattern through its inputs, with over to take time, and use see to check. Before writing a pattern, call look with guide. Changes show at once and are not written to disk unless you pass save.";

constexpr string_view LOOK =
    "Everything about the running show, as JSON. `show` holds every setting as it is now, in the shape `change` takes. `now` holds the folder, the pattern and themes on screen, every theme (`found_themes`) and pattern (`found_patterns`) there is, `inputs` with what the playing pattern lets you steer (its range `low` to `high`, `now`, the `goal` it is on its way to, the `start` it has when left alone, and `time` if it is in seconds), whether `play` holds a pattern (`held`), whether the next theme is still `loading`, a line about the `headset` if there is one, whether there are unsaved changes (`changed`), and `notes` with problems to fix. Look before changing anything that has a name. With `pattern` it answers the text of that pattern instead, and with `guide` how to write one.";

constexpr string_view CHANGE =
    "Change the running show. Put the settings to change in `show` and leave out the rest; everything else stays as it is. The change shows at once and lasts until the player quits, unless you also pass `save`. Examples: {\"show\":{\"fps\":90}}; {\"show\":{\"themes\":{\"coast/night\":{\"on\":false}}}}; {\"show\":{\"inputs\":{\"depth\":0.8}},\"over\":300}; {\"show\":{\"theme_change\":\"chance\"}}; {\"next\":true} for the next theme and {\"next\":\"coast\"} for that one; {\"show\":{\"fps\":null}} to go back to what the file says. With several arguments the order is open, reset, play, drone, show, next, save, quit.";

constexpr string_view WHICH = "Only when several players run: which one, by its number or part of its folder.";

constexpr string_view SEE =
    "A picture of what is on screen right now, at most 1200 pixels on a side. What is shown changes many times a second, so look at several to judge a pattern.";

constexpr string_view OVER =
    "Seconds to take. The inputs of a pattern take that long on their own, up to an hour, and the answer comes at once; without it they take one second. Other numbers in `show` can take up to 45, and the answer comes when they are there. Everything else changes at the start.";

Json flag(bool on) { return json::boolean(on); }
Json said(string_view s) { return list({object({{"type", text("text")}, {"text", text(s)}})}); }

string result(const Json& id, Json what) { return core::write(object({{"jsonrpc", text("2.0")}, {"id", id}, {"result", std::move(what)}})); }
string problem(const Json& id, int code, string_view why) {
    const Json number{.kind = Json::Kind::Number, .text = std::to_string(code)};
    return core::write(object({{"jsonrpc", text("2.0")}, {"id", id}, {"error", object({{"code", number}, {"message", text(why)}})}}));
}

string_view text_in(const Json& v, string_view key) {
    const Json* t = part(v, key);
    return t && t->kind == Json::Kind::Text ? string_view(t->text) : string_view();
}

string about_command(string_view name) {
    for (const auto& c : commands()) {
        if (string_view(c.first).substr(0, stop(c.first)) == name) return c.second;
    }
    return "";
}

Json taking(string_view kind, string_view what) { return object({{"type", text(kind)}, {"description", text(what)}}); }

// The same schema, where every setting may also be `null`, which is how a change is taken back.
Json nullable(const Json& schema);
Json or_null(const Json& schema) {
    Json out = schema;
    for (auto& [key, value] : out.members) {
        if (key == "properties") {
            for (auto& inner : value.members) inner.second = nullable(inner.second);
        } else if (key == "additionalProperties" && value.kind == Json::Kind::Object) {
            value = nullable(value);
        }
    }
    return out;
}
Json nullable(const Json& schema) {
    Json out = or_null(schema);
    for (auto& [key, value] : out.members) {
        if (key == "type") value = list({value, text("null")});
        if (key == "enum") value.items.emplace_back();
    }
    return out;
}

Json look_arguments() {
    return object({
        {"pattern", taking("string", about_command("read"))},
        {"guide", taking("boolean", "Answer how to write a pattern, with examples. Needs no player.")},
        {"player", taking("string", WHICH)},
    });
}

// `show` is the schema of a show. Everything else the player can be asked is an argument too.
Json change_arguments() {
    std::vector<Json> drones;
    for (const core::Drone& d : core::DRONES) drones.push_back(text(d.name));
    Json all = object({
        {"show", or_null(schema())},
        {"over", object({{"type", text("number")}, {"minimum", whole_number(0)}, {"maximum", whole_number(3600)}, {"description", text(OVER)}})},
        {"play", taking("string", about_command("play") + " " + string(PLAY))},
        {"drone", object({{"type", text("string")}, {"enum", list(std::move(drones))},
                          {"description", text("One of the drones, the only sound there is: it fills in `show.sound.bed`, which also takes tones of your own.")}})},
        {"open", taking("string", about_command("open") + " Starts the player, hidden and silent, if it is not running. A whole path.")},
        {"player", taking("string", WHICH)},
    });
    for (const char* word : {"reset", "next", "save", "quit"}) all.members.emplace_back(word, taking("boolean", about_command(word)));
    for (auto& [key, value] : all.members)
        if (key == "next") value = object({{"type", list({text("boolean"), text("string")})}, {"description", text("true for the next theme, or the name of one from `found_themes` to bring in that one, even if it is off. It comes as soon as it is loaded.")}});
    return all;
}

Json tool(string_view name, string_view about, Json arguments, bool reads) {
    return object({
        {"name", text(name)},
        {"description", text(about)},
        {"inputSchema", object({{"type", text("object")}, {"properties", std::move(arguments)}, {"additionalProperties", flag(false)}})},
        {"annotations", object({{"readOnlyHint", flag(reads)}, {"openWorldHint", flag(false)}})},
    });
}

Json tools() {
    return list({
        tool("look", LOOK, look_arguments(), true),
        tool("change", CHANGE, change_arguments(), false),
        tool("see", SEE, object({{"player", taking("string", WHICH)}}), true),
    });
}

// An argument that does not exist is refused by name, so that a misspelt one is not passed over.
void only(const Json& args, const Strings& known) {
    for (const string& key : keys_of(args)) {
        if (!contains(known, key)) throw unknown({}, key, known);
    }
}

bool wants(const Json& args, string_view name) {
    const Json* v = part(args, name);
    if (!v || v->kind == Json::Kind::False) return false;
    if (v->kind != Json::Kind::True) fail(string(name) + " is true or false");
    return true;
}

// An argument that is text, or nothing when it is not there. `what` is what to say when it is something else.
const string* text_of_argument(const Json& args, string_view name, const char* what) {
    const Json* v = part(args, name);
    if (v && v->kind != Json::Kind::Text) fail(what);
    return v ? &v->text : nullptr;
}

Json look_tool(Player& player, const Json& args) {
    only(args, keys_of(look_arguments()));
    if (wants(args, "guide")) return said(GUIDE);
    if (const string* name = text_of_argument(args, "pattern", "pattern is a name, as text")) return said(source_of(player, sight(player), *name));
    const core::Reply reply = player.ask(core::ask::Look{});
    if (const auto* e = std::get_if<core::reply::Error>(&reply)) fail(note_text(e->why));
    // What is inside `{"look":` and `}`.
    const string all = core::write(reply);
    return said(all.starts_with("{\"look\":") ? string_view(all).substr(8, all.size() - 9) : "null");
}

Json change_tool(Player& player, const Json& args) {
    only(args, keys_of(change_arguments()));
    std::optional<float> over;
    if (const Json* v = part(args, "over")) {
        const auto s = number_in(*v);
        if (!s) fail("over is a number of seconds");
        over = static_cast<float>(*s);
        if (!(*over >= 0.0f && *over <= 3600.0f)) fail("over is from 0 to 3600 seconds");
        const Json* show = part(args, "show");
        const Strings keys = show ? keys_of(*show) : Strings{};
        if (*over > LONGEST_TOOL_GLIDE && std::any_of(keys.begin(), keys.end(), [](const string& k) { return k != "inputs"; })) {
            fail("only inputs can take longer than " + brief(LONGEST_TOOL_GLIDE) + " seconds; send the other settings by themselves");
        }
    }
    Strings did, notes;
    if (const string* folder = text_of_argument(args, "open", "open is a folder, as text")) {
        const string whole = whole_path(*folder);
        ask_for(player, core::ask::Open{whole}, true);
        did.push_back("playing " + whole);
    }
    if (wants(args, "reset")) {
        tell(player, core::ask::Reset{});
        did.push_back("reset");
    }
    if (const string* what = text_of_argument(args, "play", "play is a pattern, as text")) {
        // A pattern always has a brace, and a name on disk could have one but never does.
        hold(player, what->empty() || what->find('{') != string::npos ? *what : source_of(player, sight(player), *what), "");
        did.push_back(what->empty() ? "back to the show's own patterns" : "holding the pattern");
    }
    if (const string* drone = text_of_argument(args, "drone", "drone is a name, as text")) {
        const Sight s = sight(player);
        change(player, s, drone_patch(*drone), {});
        did.push_back("the drone is " + *drone);
    }
    if (const Json* show = part(args, "show")) {
        if (show->kind != Json::Kind::Object) fail("show is an object with the settings to change");
        const Sight s = sight(player);
        notes = s.check(*show);
        change(player, s, *show, over);
        did.push_back("changed");
    }
    if (const Json* next = part(args, "next"); next && next->kind == Json::Kind::Text) {
        bring(player, next->text);
        did.push_back(next->text + " comes next, as soon as it is loaded");
    } else if (wants(args, "next")) {
        tell(player, core::ask::Next{});
        did.push_back("the next theme comes as soon as it is loaded");
    }
    if (wants(args, "save")) {
        tell(player, core::ask::Save{});
        did.push_back("saved");
    }
    if (wants(args, "quit")) {
        tell(player, core::ask::Quit{});
        return said("the player quit");
    }
    if (did.empty()) fail("nothing to change: pass show, play, drone, next, open, reset, save or quit");
    string out = join(did, ", ");
    for (const string& note : notes) out += "\nnote: " + note;
    // A change can be taken and still not do what was meant, and what can be steered next depends on it.
    const Sight s = sight(player);
    if (s.hidden()) out += "\nnote: the player is hidden and silent; show {\"screen\":null} shows it";
    const auto& problems = s.now.notes;
    for (std::size_t i = 0; i < std::min(problems.size(), MANY); ++i) out += "\nproblem: " + note_text(problems[i]);
    if (problems.size() > MANY) out += "\nand " + std::to_string(problems.size() - MANY) + " more problems";
    for (const auto& row : input_rows(s)) out += "\n" + row.first + " " + row.second;
    return said(out);
}

Json see_tool(Player& player, const Json& args) {
    only(args, {"player"});
    std::vector<std::uint8_t> jpeg;
    if (!small_jpeg(picture(player, wire::LARGEST_PICTURE), jpeg)) fail("the player took a picture that is damaged");
    return list({object({{"type", text("image")}, {"data", text(json::base64(jpeg))}, {"mimeType", text("image/jpeg")}})});
}

string call_tool(const Json& id, const Json& params, const Target& who) {
    const string_view name = text_in(params, "name");
    const Json none = json::object();
    const Json* given = part(params, "arguments");
    const Json& args = given ? *given : none;
    if (name != "look" && name != "change" && name != "see") return problem(id, -32602, "there is no tool called " + string(name) + "; there are look, change and see");
    const Json* which = part(args, "player");
    const string pick = !which ? "" : which->kind == Json::Kind::Text ? which->text : core::write(*which);
    // An agent that names a player means one on this computer, whatever the program was started with.
    const auto player = Player::to(pick.empty() ? who : Target{pick, {}, {}});
    try {
        return result(id, object({{"content", name == "look" ? look_tool(*player, args) : name == "change" ? change_tool(*player, args) : see_tool(*player, args)}}));
    } catch (const Trouble& t) {
        return result(id, object({{"content", said(t.why)}, {"isError", flag(true)}}));
    }
}

}  // namespace

extern const string_view PLAY =
    "Either the name of a pattern from `found_patterns`, or the text of one, for example:\npattern drift for 20s {\n  input depth 0..0.9 = 0.5\n  every 1s {\n    image zoom 0 -> depth\n    word every 2nd show 0..0.5\n  }\n  spiral speed 1 -> 4\n}\nThe whole language is in look with guide. A mistake is answered with its line, and what was playing goes on. Nothing is written to disk: to keep a pattern, save it as NAME.pattern in the show's folder.";
extern const string_view TOLD = INSTRUCTIONS;

string message(string_view line, const Target& who) {
    if (trimmed(line).empty()) return "";
    core::Misread bad;
    const auto root = core::read_json(line, bad);
    if (!root) return problem({}, -32700, "not JSON: " + bad.why + " at byte " + std::to_string(bad.at));
    const Json* id = part(*root, "id");
    const Json* called = part(*root, "method");
    if (!called || called->kind != Json::Kind::Text) {
        // An answer to something this server never asked.
        if (part(*root, "result") || part(*root, "error")) return "";
        return problem(id ? *id : Json{}, -32600, "a request needs a method");
    }
    if (!id) return "";
    const string& method = called->text;
    const Json* given = part(*root, "params");
    const Json params = given ? *given : Json{};
    if (method == "initialize") {
        const string_view theirs = text_in(params, "protocolVersion");
        const bool spoken = std::find(std::begin(REVISIONS), std::end(REVISIONS), theirs) != std::end(REVISIONS);
        return result(*id, object({
                               {"protocolVersion", text(spoken ? theirs : REVISIONS[0])},
                               {"capabilities", object({{"tools", object({})}})},
                               {"serverInfo", object({{"name", text("trance")}, {"version", text("1")}})},
                               {"instructions", text(INSTRUCTIONS)},
                           }));
    }
    if (method == "ping") return result(*id, object({}));
    if (method == "tools/list") return result(*id, object({{"tools", tools()}}));
    if (method == "tools/call") return call_tool(*id, params, who);
    return problem(*id, -32601, "no method " + method);
}

int serve(const Target& who) {
    string received;
    std::size_t scanned = 0;
    for (;;) {
        const bool more = read_in(received);
        // The last line may lack its newline.
        if (!more && !received.empty()) received += '\n';
        std::size_t from = 0;
        for (std::size_t end; (end = received.find('\n', std::max(from, scanned))) != received.npos; from = end + 1) {
            const string answer = message(string_view(received).substr(from, end - from), who);
            // False: the host went away.
            if (!answer.empty() && !write_out(answer + "\n")) return 0;
        }
        received.erase(0, from);
        scanned = received.size();
        if (!more) return 0;
        if (received.size() > LONGEST_MESSAGE) {
            complain("a message is longer than " + std::to_string(LONGEST_MESSAGE) + " bytes");
            return 1;
        }
    }
}

bool small_jpeg(const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& jpeg) {
    using Microsoft::WRL::ComPtr;
    // Once, and for as long as the program runs.
    static const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IStream> in, out;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> plain, shrunk;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> page;
    ComPtr<IPropertyBag2> options;
    UINT w = 0, h = 0;
    if (FAILED(com) && com != RPC_E_CHANGED_MODE) return false;
    in.Attach(SHCreateMemStream(png.data(), static_cast<UINT>(png.size())));
    if (!in || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromStream(in.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) || FAILED(decoder->GetFrame(0, &frame)) ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat24bppBGR, frame.Get(), &plain)) || FAILED(plain->GetSize(&w, &h)) || w == 0 || h == 0) {
        return false;
    }
    shrunk = plain;
    if (const UINT most = std::max(w, h); most > LONGEST_SIDE) {
        const auto less = [&](UINT x) { return std::max(static_cast<UINT>(std::uint64_t{x} * LONGEST_SIDE / most), 1u); };
        ComPtr<IWICBitmapScaler> scaler;
        w = less(w), h = less(h);
        if (FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(plain.Get(), w, h, WICBitmapInterpolationModeFant))) return false;
        shrunk = scaler;
    }
    wchar_t name[] = L"ImageQuality";
    PROPBAG2 quality{};
    quality.pstrName = name;
    VARIANT value{};
    value.vt = VT_R4;
    value.fltVal = 0.85f;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    out.Attach(SHCreateMemStream(nullptr, 0));
    STATSTG about{};
    if (!out || FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)) || FAILED(encoder->Initialize(out.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&page, &options)) || FAILED(options->Write(1, &quality, &value)) || FAILED(page->Initialize(options.Get())) ||
        FAILED(page->SetSize(w, h)) || FAILED(page->SetPixelFormat(&format)) || FAILED(page->WriteSource(shrunk.Get(), nullptr)) || FAILED(page->Commit()) ||
        FAILED(encoder->Commit()) || FAILED(out->Stat(&about, STATFLAG_NONAME)) || FAILED(out->Seek({}, STREAM_SEEK_SET, nullptr))) {
        return false;
    }
    jpeg.resize(about.cbSize.LowPart);
    ULONG got = 0;
    return SUCCEEDED(out->Read(jpeg.data(), about.cbSize.LowPart, &got)) && got == jpeg.size();
}

}  // namespace tist
