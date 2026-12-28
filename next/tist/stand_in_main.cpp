#include <cstdlib>

#include "tist/files.h"
#include "tist/stand_in.h"

int wmain(int count, wchar_t** typed) {
    using namespace tist;
    int at = 1;
    const bool hidden = count > 1 && wire::narrow(typed[1]) == wire::HIDDEN;
    if (hidden) ++at;
    // One that a test left behind ends by itself.
    const int seconds = count > at + 1 ? _wtoi(typed[at + 1]) : 60;
    const int port = count > at + 2 ? _wtoi(typed[at + 2]) : 0;
    const StandIn player(GetCurrentProcessId(), count > at ? whole_path(wire::narrow(typed[at])) : ".", static_cast<std::uint16_t>(port), hidden);
    if (!player.good()) return 1;
    for (int i = 0; i < seconds * 20 && !player.ended(); ++i) Sleep(50);
    return 0;
}
