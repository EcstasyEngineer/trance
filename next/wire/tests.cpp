#include "wire/tests.h"

#include <cstring>

int run_tests(const char* only) {
    int bad = 0, count = 0;
    for (const Test& t : Test::all()) {
        if (!std::strstr(t.name, only)) continue;
        const int before = failures;
        t.run();
        ++count;
        if (failures > before) ++bad, std::printf("FAILED: %s\n", t.name);
        std::fflush(stdout);
    }
    std::printf("%d of %d tests passed\n", count - bad, count);
    return bad > 0 || count == 0;
}

int main(int count, char** words) { return run_tests(count > 1 ? words[1] : ""); }
