// `tist`: the menus when nothing is asked, and otherwise one rule, `PATH VALUE`, and the handful of things that are not settings.
#include <windows.h>

#include "tist/commands.h"
#include "tist/files.h"
#include "tist/window.h"
#include "wire/wire.h"

int wmain(int count, wchar_t** typed) {
    using namespace tist;
    Strings words;
    for (int i = 1; i < count; ++i) words.push_back(wire::narrow(typed[i]));
    const bool json = !words.empty() && words[0] == "--json";
    if (json) words.erase(words.begin());
    if (words.empty() && !json) {
        close_own_console();
        return show_menus();
    }
    Target who;
    try {
        take_target(words, who);
    } catch (const Trouble& t) {
        complain(t.why);
        return 1;
    }
    if (words == Strings{"mcp"}) return serve(who);
    const Utf8 page;
    if (words.empty()) words = {"look"};
    if (words == Strings{"prompt"}) return converse(who, json);
    if (words == Strings{"-"}) return follow(who, json);
    return run(*Player::to(who), words, join(words, " "), json);
}
