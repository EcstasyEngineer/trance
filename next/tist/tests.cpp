#include "tist/tests.h"

int main(int count, char** words) {
    // The tests' players and the owner's never see each other, and nothing here is kept where the owner keeps things.
    SetEnvironmentVariableW(L"TRANCE_PIPES", L"trance.test-");
    const Folder home;
    SetEnvironmentVariableW(L"LOCALAPPDATA", wire::wide(home.path).c_str());
    return check::run(count > 1 ? words[1] : "");
}
