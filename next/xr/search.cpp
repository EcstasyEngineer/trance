#include "xr/search.h"

#include <tlhelp32.h>

#include <algorithm>
#include <cstring>
#include <thread>
#include <vector>

#include "core/codec.h"
#include "json/json.h"

namespace xr {

namespace {

std::wstring wide(std::string_view s) {
    std::wstring w(s.size(), 0);
    w.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()))));
    return w;
}
std::string narrow(std::wstring_view w) {
    std::string s(w.size() * 3, 0);
    s.resize(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr)));
    return s;
}

// More rights than usual: such a program must not load a library that an ordinary one can name.
bool is_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    alignas(TOKEN_MANDATORY_LABEL) BYTE room[128];
    DWORD size = 0, level = 0;
    if (GetTokenInformation(token, TokenIntegrityLevel, room, sizeof room, &size)) {
        const PSID sid = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(room)->Label.Sid;
        level = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1u);
    }
    CloseHandle(token);
    return level > SECURITY_MANDATORY_MEDIUM_RID;
}

// The whole of a small file. Shared for everything, so that an installer at work is not disturbed.
std::optional<std::string> read_small(const std::string& path) {
    const HANDLE file = CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    std::string s(65536, 0);
    DWORD got = 0;
    const bool ok = ReadFile(file, s.data(), 65536, &got, nullptr) && got < s.size();
    CloseHandle(file);
    s.resize(got);
    return ok ? std::optional(std::move(s)) : std::nullopt;
}

template <class F>
F function(GetProc get_proc, Handle instance, const char* name, std::int32_t& code) {
    Function f = nullptr;
    code = get_proc(instance, name, &f);
    return code < 0 ? nullptr : reinterpret_cast<F>(f);
}

void find_headset(Finding& f) {
    std::int32_t code = 0;
    const auto get = function<Result(__stdcall*)(Handle, const SystemGetInfo*, std::uint64_t*)>(f.instance.get_proc, f.instance.handle, "xrGetSystem", code);
    const SystemGetInfo want{{4}, 1};
    if (get) code = get(f.instance.handle, &want, &f.system);
    f.look = {get && code >= 0 ? Look::Found : Look::NoHeadset, code};
}

bool has_opengl(GetProc get_proc, std::int32_t& code) {
    const auto list = function<Result(__stdcall*)(const char*, std::uint32_t, std::uint32_t*, ExtensionProperties*)>(get_proc, 0, "xrEnumerateInstanceExtensionProperties", code);
    if (!list) return false;
    std::uint32_t n = 0;
    code = list(nullptr, 0, &n, nullptr);
    if (code < 0 || !n) return false;
    std::vector<ExtensionProperties> all(n, ExtensionProperties{{2}});
    code = list(nullptr, n, &n, all.data());
    if (code < 0) return false;
    all.resize(std::min<std::size_t>(n, all.size()));
    return std::any_of(all.begin(), all.end(), [](const ExtensionProperties& e) { return !std::strncmp(e.name, "XR_KHR_opengl_enable", sizeof e.name); });
}

}  // namespace

std::string Look::text() const {
    const std::string number = std::to_string(code);
    switch (answer) {
        case NotYet: return "";
        case NoRuntime: return "no OpenXR runtime is active on this computer";
        case Asleep: return "SteamVR is not running";
        case BadManifest: return "the active OpenXR runtime's manifest cannot be read";
        case NoLibrary: return "the active OpenXR runtime's library does not load (Windows error " + number + ")";
        case NotNegotiated: return "the active OpenXR runtime does not answer as one (" + number + ")";
        case NoOpenGl: return "the active OpenXR runtime does not take OpenGL pictures";
        case NoInstance: return "the active OpenXR runtime refused (" + number + ")";
        case NoHeadset: return code == FORM_FACTOR_UNAVAILABLE ? "no headset is connected" : "the active OpenXR runtime has no headset (" + number + ")";
        case Found: return "a headset was found";
        case Hung: return "the active OpenXR runtime hangs; not looking again until restart";
    }
    return "";
}

void close(const Instance& i) {
    std::int32_t code = 0;
    if (i.handle)
        if (const auto destroy = function<Result(__stdcall*)(Handle)>(i.get_proc, i.handle, "xrDestroyInstance", code)) destroy(i.handle);
    if (i.library) FreeLibrary(i.library);
}

std::optional<Manifest> parse_manifest(std::string_view text, std::string_view path) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    core::Misread why;
    const auto root = core::read_json(text, why);
    using Kind = core::Json::Kind;
    const auto word = [](const core::Json* in, std::string_view name) -> const std::string* {
        const core::Json* const v = in && in->kind == Kind::Object ? json::find(*in, name) : nullptr;
        return v && v->kind == Kind::Text ? &v->text : nullptr;
    };
    if (!root) return std::nullopt;
    const std::string* const version = word(&*root, "file_format_version");
    if (!version || *version != "1.0.0") return std::nullopt;
    const core::Json* const runtime = json::find(*root, "runtime");
    const std::string* const library = word(runtime, "library_path");
    if (!library) return std::nullopt;
    Manifest m{*library, "xrNegotiateLoaderRuntimeInterface"};
    // A bare name is looked up as Windows does for any library.
    const bool bare = library->find_first_of("\\/") == std::string::npos;
    const bool absolute = library->starts_with("\\\\") || library->starts_with("//") || (library->size() > 2 && (*library)[1] == ':' && ((*library)[2] == '\\' || (*library)[2] == '/'));
    if (!bare && !absolute) m.library.insert(0, path.substr(0, path.find_last_of("\\/") + 1));
    if (const core::Json* const renamed = json::find(*runtime, "functions"))
        if (const std::string* const name = word(renamed, m.negotiate)) m.negotiate = *name;
    const core::Json* const steam = json::find(*runtime, "VALVE_runtime_is_steamvr");
    m.steamvr = steam && steam->kind == Kind::True;
    return m;
}

std::string active_manifest() {
    std::wstring s(32768, 0);
    const DWORD n = GetEnvironmentVariableW(L"XR_RUNTIME_JSON", s.data(), static_cast<DWORD>(s.size()));
    if (n && n < s.size() && !is_elevated()) return narrow(std::wstring_view(s).substr(0, n));
    DWORD size = static_cast<DWORD>(s.size() * sizeof(wchar_t));
    // The computer's own, as the loader has it. Read only: which runtime it is, is the owner's business.
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Khronos\\OpenXR\\1", L"ActiveRuntime", RRF_RT_REG_SZ, nullptr, s.data(), &size)) return "";
    return narrow(s.c_str());
}

bool is_running(std::wstring_view program) {
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{.dwSize = sizeof e};
    bool found = false;
    for (bool more = Process32FirstW(all, &e); more && !found; more = Process32NextW(all, &e))
        found = CompareStringOrdinal(e.szExeFile, -1, program.data(), static_cast<int>(program.size()), TRUE) == CSTR_EQUAL;
    CloseHandle(all);
    return found;
}

GetProc agree(Negotiate negotiate, std::int32_t& code) {
    const LoaderInfo us;
    RuntimeRequest them;
    code = negotiate(&us, &them);
    if (code < 0) return nullptr;
    // XR_ERROR_FILE_CONTENTS_INVALID
    code = -33;
    return them.interface_version == 1 && them.api >> 48 == 1 ? them.get_proc : nullptr;
}

bool open_runtime(const Manifest& m, Look& look, Instance& out) {
    const std::wstring path = wide(m.library);
    HMODULE library = LoadLibraryExW(path.c_str(), nullptr, 0);
    if (!library) {
        look = {Look::NoLibrary, static_cast<std::int32_t>(GetLastError())};
        // Not found, though the file is there: something beside it is what is missing.
        const DWORD kind = GetFileAttributesW(path.c_str());
        if (look.code == ERROR_MOD_NOT_FOUND && kind != INVALID_FILE_ATTRIBUTES && !(kind & FILE_ATTRIBUTE_DIRECTORY))
            library = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
        if (!library) return false;
    }
    look = {Look::NotNegotiated, -2};
    if (const auto entry = reinterpret_cast<Negotiate>(GetProcAddress(library, m.negotiate.c_str())))
        if (const GetProc get_proc = agree(entry, look.code)) {
            out = {0, get_proc, library};
            return true;
        }
    FreeLibrary(library);
    return false;
}

Finding ask(const Instance& runtime, Finding f) {
    const bool kept = f.instance.handle;
    if (!kept) {
        f = {.instance = runtime, .source = std::move(f.source)};
        std::int32_t code = 0;
        if (!has_opengl(runtime.get_proc, code)) {
            f.look = {code < 0 ? Look::NoInstance : Look::NoOpenGl, code};
            return f;
        }
        const char* const name = "XR_KHR_opengl_enable";
        InstanceCreateInfo info{{3}};
        info.extension_count = 1;
        info.extensions = &name;
        const auto create = function<Result(__stdcall*)(const InstanceCreateInfo*, Handle*)>(runtime.get_proc, 0, "xrCreateInstance", code);
        if (create) code = create(&info, &f.instance.handle);
        if (code < 0 || !f.instance.handle) {
            f.instance.handle = 0;
            f.look = {Look::NoInstance, code};
            return f;
        }
    }
    find_headset(f);
    // Any other answer than "none now" means that the instance is no longer good. The next look starts afresh.
    if (f.look.answer == Look::NoHeadset && f.look.code != FORM_FACTOR_UNAVAILABLE) {
        close({f.instance.handle, f.instance.get_proc, kept ? f.instance.library : nullptr});
        f.instance.handle = 0;
        if (kept) f.instance.library = nullptr;
    }
    return f;
}

Finding look_around(Finding kept) {
    const std::string named = active_manifest();
    // From the root of its drive, for a library named relative to it.
    std::wstring full(32768, 0);
    const DWORD n = GetFullPathNameW(wide(named).c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    const std::string path = !n || n >= full.size() ? named : narrow(std::wstring_view(full).substr(0, n));
    if (kept.instance.handle) {
        if (!named.empty() && kept.source == path) return ask({}, std::move(kept));
        close(kept.instance);
    }
    Finding f{.source = path};
    f.look.answer = Look::NoRuntime;
    if (named.empty()) return f;
    f.look.answer = Look::BadManifest;
    const auto text = read_small(path);
    const auto m = text ? parse_manifest(*text, path) : std::nullopt;
    if (!m) return f;
    f.look.answer = Look::Asleep;
    if (m->steamvr && !is_running(L"vrserver.exe")) return f;
    Instance runtime;
    if (!open_runtime(*m, f.look, runtime)) return f;
    f = ask(runtime, std::move(f));
    // SteamVR ends a program that keeps it open and does not answer its events.
    if (f.look.answer != Look::Found && (m->steamvr || !f.instance.handle)) {
        close(f.instance);
        f.instance = {};
    }
    return f;
}

void Search::start(std::uint64_t now, bool closes, Finding with) {
    next_ = now + LOOK_EVERY;
    started_ = now;
    slot_ = std::make_shared<Slot>();
    slot_->closes = closes;
    slot_->found = std::move(with);
    std::thread([slot = slot_, way = way_] {
        // A damaged library must not put a message on the screen. This is for this thread alone.
        SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, nullptr);
        if (slot->closes) {
            close(slot->found.instance);
            slot->found = {};
        } else {
            slot->found = way(std::move(slot->found));
        }
        // Nobody waits for it any more.
        if (slot->either.exchange(true)) close(slot->found.instance);
        SetEvent(slot->done);
    }).detach();
}

std::optional<Finding> Search::poll(std::uint64_t now) {
    if (hung_) return std::nullopt;
    if (!slot_) {
        if (now >= next_) start(now, false, std::exchange(kept_, {}));
        return std::nullopt;
    }
    if (WaitForSingleObject(slot_->done, 0) != WAIT_OBJECT_0) {
        if (now - started_ >= HUNG_AFTER && now > started_) {
            abandon();
            hung_ = true;
            last_ = {Look::Hung};
        }
        return std::nullopt;
    }
    const auto slot = std::exchange(slot_, nullptr);
    next_ = now + LOOK_EVERY;
    if (slot->closes) return std::nullopt;
    last_ = slot->found.look;
    if (last_.answer == Look::Found) return std::move(slot->found);
    kept_ = std::move(slot->found);
    return std::nullopt;
}

void Search::retire(const Instance& i, std::uint64_t now) {
    // Never while a thread is at work: an instance is only there between two looks.
    abandon();
    start(now, true, {.instance = i});
}

// Leaves the thread at work, if any, to clean up after itself.
void Search::abandon() {
    const auto slot = std::exchange(slot_, nullptr);
    if (!slot || !slot->either.exchange(true)) return;
    // It is done already, and nobody has fetched what it found.
    WaitForSingleObject(slot->done, 1000);
    if (!slot->closes) kept_ = std::move(slot->found);
}

void Search::wait() const {
    if (slot_) WaitForSingleObject(slot_->done, 10'000);
}

Search::~Search() {
    if (slot_ && slot_->closes) WaitForSingleObject(slot_->done, 2000);
    abandon();
}

}  // namespace xr
