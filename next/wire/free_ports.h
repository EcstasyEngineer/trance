// For tests: ports on this computer that nobody listens at.
#pragma once

#include <winsock2.h>

#include "json/check.h"

namespace check {

// Windows itself, or any other program, may have a port in the range.
inline bool nobody_at(int port) {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_port = htons(static_cast<u_short>(port));
    here.sin_addr.s_addr = htonl(INADDR_ANY);
    BOOL alone = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof alone);
    const bool free = bind(s, reinterpret_cast<const sockaddr*>(&here), sizeof here) == 0;
    closesocket(s);
    WSACleanup();
    return free;
}

// The first of `each` ports in a row, from `first` on, that are free and that no other run of these tests has taken.
inline int free_ports(const wchar_t* what, int first, int each, int most) {
    return first + each * place_of_our_own(what, most, [&](int n) {
        for (int k = 0; k < each; ++k)
            if (!nobody_at(first + n * each + k)) return false;
        return true;
    });
}

}  // namespace check
