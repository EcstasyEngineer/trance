// For tests: one program per part, and each `TEST` in it says what holds. No window, no sound.
#pragma once

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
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
// A number below `most` that no other program running these tests has now and that is `good`. Held until this one ends.
template <class Good>
int place_of_our_own(const wchar_t* what, int most, Good good) {
    static const int mine = [&] {
        for (int i = 0;; ++i) {
            const int n = static_cast<int>((GetCurrentProcessId() / 4 + static_cast<DWORD>(i)) % static_cast<DWORD>(most));
            wchar_t name[64];
            swprintf_s(name, L"%s-%d", what, n);
            const HANDLE held = CreateMutexW(nullptr, FALSE, name);
            if (i == most || (held && GetLastError() != ERROR_ALREADY_EXISTS && good(n))) return n;
            if (held) CloseHandle(held);
        }
    }();
    return mine;
}
struct Add {
    Add(const char* name, void (*body)()) { tests().push_back({name, body}); }
};
inline void that(bool good, const char* what, const char* file, int line) {
    if (good) return;
    ++failed;
    std::printf("%s:%d: %s\n", file, line, what);
}
// A crash says in which test, what, and from where: addresses are from the start of the program, for its link map.
inline const char* now = "";
inline void trail(const char* what, unsigned long code, const void* at) {
    const auto base = reinterpret_cast<const char*>(GetModuleHandleW(nullptr));
    std::printf("CRASHED in \"%s\": %s %08lx at %llx\n", now, what, code, static_cast<unsigned long long>(static_cast<const char*>(at) - base));
    void* from[24];
    const int n = CaptureStackBackTrace(0, 24, from, nullptr);
    for (int i = 0; i < n; ++i) std::printf(" %llx", static_cast<unsigned long long>(static_cast<const char*>(from[i]) - base));
    std::printf("\n");
}
inline LONG WINAPI crashed(EXCEPTION_POINTERS* e) {
    trail("exception", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_CONTINUE_SEARCH;
}
// With a word, only the tests that have it in their names.
inline int run(const char* word = "") {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    SetUnhandledExceptionFilter(crashed);
    std::set_terminate([] {
        trail("terminate", 0, nullptr);
        std::_Exit(3);
    });
    int bad = 0;
    for (const Test& t : tests()) {
        if (!std::strstr(t.name, word)) continue;
        now = t.name;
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
