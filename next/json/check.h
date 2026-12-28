// For tests: one program per part, and each `TEST` in it says what holds. No window, no sound.
#pragma once

#include <cstdio>
#include <vector>

namespace check {

struct Test {
    const char* name;
    void (*body)();
};
inline std::vector<Test>& tests() {
    static std::vector<Test> all;
    return all;
}
inline int failed = 0;
struct Add {
    Add(const char* name, void (*body)()) { tests().push_back({name, body}); }
};
inline void that(bool good, const char* what, const char* file, int line) {
    if (good) return;
    ++failed;
    std::printf("%s:%d: %s\n", file, line, what);
}
inline int run() {
    int bad = 0;
    for (const Test& t : tests()) {
        const int before = failed;
        t.body();
        if (failed > before) {
            ++bad;
            std::printf("FAILED %s\n", t.name);
        }
    }
    std::printf("%d of %d tests failed\n", bad, static_cast<int>(tests().size()));
    return bad ? 1 : 0;
}

}  // namespace check

#define CHECK_JOIN2(a, b) a##b
#define CHECK_JOIN(a, b) CHECK_JOIN2(a, b)
#define TEST(name)                                                                        \
    static void CHECK_JOIN(test_, __LINE__)();                                            \
    static const check::Add CHECK_JOIN(add_, __LINE__)(name, CHECK_JOIN(test_, __LINE__)); \
    static void CHECK_JOIN(test_, __LINE__)()
#define CHECK(...) check::that(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__)
