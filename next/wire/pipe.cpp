// Pipes only this user can reach, and the players that have one.
#include <aclapi.h>
#include <sddl.h>

#include <algorithm>

#include "wire/inside.h"

namespace wire {

namespace {

constexpr DWORD PIPE_BYTES = 65536;

struct Me {
    // TOKEN_USER and the SID it points to.
    alignas(8) std::uint8_t user[256];
    PSID sid() const { return reinterpret_cast<const TOKEN_USER*>(user)->User.Sid; }
};

// The user this process runs as.
bool find_me(Me& me, Error& why) {
    HANDLE token = nullptr;
    DWORD used;
    const bool open = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token);
    const bool good = open && GetTokenInformation(token, TokenUser, me.user, sizeof me.user, &used);
    if (!good) why = refused("read this program's user");
    if (open) CloseHandle(token);
    return good;
}

std::wstring name_of(std::uint32_t number) { return L"\\\\.\\pipe\\" + pipe_prefix() + std::to_wstring(number); }

}  // namespace

std::wstring pipe_prefix() {
    wchar_t text[64];
    const DWORD n = GetEnvironmentVariableW(L"TRANCE_PIPES", text, 64);
    return n == 0 || n >= 64 ? std::wstring(core::wire::PIPES) : std::wstring(text, n);
}

Descriptor only_me(Error& why) {
    Me me;
    if (!find_me(me, why)) return {};
    wchar_t* sid = nullptr;
    if (!ConvertSidToStringSidW(me.sid(), &sid)) {
        why = refused("name a user");
        return {};
    }
    const std::wstring text = std::wstring(L"O:") + sid + L"D:P(A;;GA;;;" + sid + L")";
    LocalFree(sid);
    void* made = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(), SDDL_REVISION_1, &made, nullptr)) why = refused("describe who may connect");
    return Descriptor(made);
}

Handle new_place(std::uint32_t number, void* descriptor, bool first, Error& why) {
    SECURITY_ATTRIBUTES security{sizeof security, descriptor, FALSE};
    const DWORD access = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
    const HANDLE pipe = CreateNamedPipeW(name_of(number).c_str(), access, PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES, PIPE_BYTES, PIPE_BYTES, 0, &security);
    if (pipe != INVALID_HANDLE_VALUE) return Handle(pipe);
    why = refused("open the control pipe");
    return {};
}

Handle reach(std::uint32_t number, DWORD ms, Error& why) {
    Me me;
    if (!find_me(me, why)) return {};
    const std::wstring name = name_of(number);
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        // The player learns who is calling and cannot act as them.
        const HANDLE opened = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (opened != INVALID_HANDLE_VALUE) {
            // Another user could make a pipe with this name before a player does, so see whose it is before talking.
            Handle pipe(opened);
            PSID owner = nullptr;
            void* about = nullptr;
            const bool known = GetSecurityInfo(opened, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &about) == ERROR_SUCCESS;
            const bool ours = known && owner && EqualSid(owner, me.sid());
            LocalFree(about);
            if (ours) return pipe;
            why = error(Error::Kind::NotOurs);
            return {};
        }
        const DWORD code = GetLastError();
        const ULONGLONG now = GetTickCount64();
        if (code == ERROR_FILE_NOT_FOUND) {
            why = error(Error::Kind::NoPlayer);
        } else if (code == ERROR_ACCESS_DENIED) {
            why = error(Error::Kind::NotOurs);
        } else if (code != ERROR_PIPE_BUSY) {
            why = refused("connect to the player", code);
        } else if (now >= end) {
            why = error(Error::Kind::Busy);
        } else {
            WaitNamedPipeW(name.c_str(), static_cast<DWORD>(end - now));
            continue;
        }
        return {};
    }
}

std::uint32_t player_number(std::wstring_view pipe, std::wstring_view prefix) {
    if (!pipe.starts_with(prefix)) return 0;
    pipe.remove_prefix(prefix.size());
    if (pipe.empty() || pipe.size() > 10) return 0;
    std::uint64_t n = 0;
    for (wchar_t c : pipe) {
        if (c < L'0' || c > L'9') return 0;
        n = n * 10 + static_cast<std::uint64_t>(c - L'0');
    }
    return n > UINT32_MAX ? 0 : static_cast<std::uint32_t>(n);
}

std::vector<std::uint32_t> players() {
    std::vector<std::uint32_t> all;
    const std::wstring prefix = pipe_prefix();
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileW(L"\\\\.\\pipe\\*", &found);
    if (search == INVALID_HANDLE_VALUE) return all;
    do {
        if (const std::uint32_t n = player_number(found.cFileName, prefix)) all.push_back(n);
    } while (FindNextFileW(search, &found));
    FindClose(search);
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    return all;
}

}  // namespace wire
