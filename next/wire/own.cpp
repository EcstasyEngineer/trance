// Words for errors, this program's own files, codes and rules, and starting the player.
#include <algorithm>

#include "core/codec.h"
#include "wire/inside.h"

namespace wire {

namespace {

// Letters and digits that cannot be taken for one another. There are 32.
constexpr std::string_view LETTERS = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
constexpr std::size_t CODE_LETTERS = 16;
constexpr DWORD MOST_KEPT = 65536;

// The folder this program is in, with a backslash.
std::wstring own_folder() {
    std::wstring path(32768, 0);
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    path.resize(path.rfind(L'\\') + 1);
    return path;
}

}  // namespace

std::wstring wide(std::string_view text) {
    std::wstring out(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
    return out;
}

std::string narrow(std::wstring_view text) {
    std::string out(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr)), 0);
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

Error error(Error::Kind kind, std::string_view what) { return {kind, std::string(what)}; }
Error refused(std::string_view what, DWORD code) { return {Error::Kind::Refused, std::string(what), code}; }

std::string Error::text() const {
    switch (kind) {
        case Kind::None: return "";
        case Kind::NoPlayer: return "no player is running";
        case Kind::NotOurs: return "that player belongs to another user";
        case Kind::Busy: return "the player is busy with too many other programs";
        case Kind::Gone: return "the player went away";
        case Kind::Late: return "the player did not answer in time";
        case Kind::NoProgram: return "the player is not where it should be: " + what;
        case Kind::Unreachable:
            return "cannot reach trance on " + what + ": check that it is running there, that Allow remote control is on, and that a firewall lets it through";
        case Kind::NotPaired:
            return what + " does not accept that pairing code. Read it again from trance there; after 5 wrong ones it stops listening to this computer for a minute";
        case Kind::NotACode: return "a pairing code has 16 letters and digits, such as K7QD-M2XP-9RTW-4HJC";
        case Kind::Declined: return what;
        case Kind::Damaged: return "the player sent something unreadable: " + what;
        case Kind::Refused: return "Windows refused to " + what + " (error " + std::to_string(code) + ")";
    }
    return "";
}

std::string new_code() {
    const Key dice = random_key();
    std::string code;
    for (std::size_t i = 0; i < CODE_LETTERS; ++i) {
        if (i > 0 && i % 4 == 0) code += '-';
        code += LETTERS[dice[i] & 31];
    }
    return code;
}

std::string code_in(std::string_view text) {
    std::string code;
    std::size_t n = 0;
    for (char c : text) {
        if (c == ' ' || c == '-') continue;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        if (LETTERS.find(c) == LETTERS.npos || n == CODE_LETTERS) return "";
        if (n > 0 && n % 4 == 0) code += '-';
        code += c;
        ++n;
    }
    return n == CODE_LETTERS ? code : "";
}

std::string own_file(std::string_view name) {
    std::wstring path(32768, 0);
    path.resize(GetEnvironmentVariableW(L"LOCALAPPDATA", path.data(), static_cast<DWORD>(path.size())));
    return path.empty() ? "" : narrow(path) + "\\trance\\" + std::string(name);
}

std::string read_own(const std::string& path) {
    const HANDLE opened = CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (opened == INVALID_HANDLE_VALUE) return "";
    const Handle file(opened);
    std::string text(MOST_KEPT, 0);
    DWORD got = 0;
    if (!ReadFile(opened, text.data(), MOST_KEPT, &got, nullptr)) return "";
    text.resize(got);
    return text;
}

bool write_own(const std::string& path, std::string_view text, Error& why) {
    why = refused("keep a setting", 0);
    if (path.empty() || text.size() > MOST_KEPT) return false;
    const std::wstring to = wide(path), next = to + L".new";
    if (const std::size_t slash = to.rfind(L'\\'); slash != to.npos && slash > 0) CreateDirectoryW(to.substr(0, slash).c_str(), nullptr);
    DWORD sent = 0;
    const HANDLE file = CreateFileW(next.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    bool good = file != INVALID_HANDLE_VALUE;
    if (good) {
        good = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &sent, nullptr) && sent == text.size();
        if (!good) why = refused("keep a setting");
        CloseHandle(file);
        if (!good) return false;
        good = MoveFileExW(next.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    why = good ? Error{} : refused("keep a setting");
    return good;
}

Rules rules_in(const std::string& path) {
    core::Misread bad;
    const auto kept = core::read_json(read_own(path), bad);
    Rules r;
    if (!kept || kept->kind != core::Json::Kind::Object) return {};
    for (const auto& [name, value] : kept->members) {
        const bool on = value.kind == core::Json::Kind::True;
        const bool flag = on || value.kind == core::Json::Kind::False;
        if (name == "allow" && flag) {
            r.allow = on;
        } else if (name == "save" && flag) {
            r.save = on;
        } else if (name == "code" && value.kind == core::Json::Kind::Text) {
            r.code = code_in(value.text);
        } else {
            // Something this version does not know could be a limit.
            return {};
        }
    }
    if (r.code.empty()) r.allow = false;
    return r;
}

std::string write_rules(const Rules& r) {
    const auto flag = [](bool on) { return on ? "true" : "false"; };
    // A code has nothing in it that JSON would escape.
    return std::string("{\"allow\":") + flag(r.allow) + ",\"save\":" + flag(r.save) + ",\"code\":\"" + r.code + "\"}";
}

std::unique_ptr<Starting> Starting::start(std::string_view folder, Error& why, bool hidden) {
    const std::wstring exe = own_folder() + L"trance.exe";
    // A backslash before the closing quote would hide the quote.
    std::wstring line = L"\"" + exe + L"\"" + (hidden ? L" " + wide(HIDDEN) : L"");
    if (!folder.empty()) line += L" \"" + wide(folder) + (folder.ends_with('\\') ? L"\\\"" : L"\"");
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION p{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &startup, &p)) {
        const DWORD code = GetLastError();
        const bool missing = code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
        why = missing ? error(Error::Kind::NoProgram, narrow(exe)) : refused("start " + narrow(exe), code);
        return {};
    }
    CloseHandle(p.hThread);
    return std::unique_ptr<Starting>(new Starting(p.hProcess, p.dwProcessId));
}

}  // namespace wire
