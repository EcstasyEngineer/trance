#include "engine/tests/check.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>

namespace check {

namespace {

struct Entry {
    std::string_view name;
    void (*body)();
};
std::vector<Entry>& all() {
    static std::vector<Entry> tests;
    return tests;
}
int failures = 0;
thread_local std::size_t news = 0;

}  // namespace

Test::Test(std::string_view name, void (*body)()) { all().push_back({name, body}); }

void failed(const char* file, int line, const char* what) {
    if (++failures <= 5) std::printf("  %s:%d: %s\n", file, line, what);
}

std::size_t allocations() { return news; }
static void* allocate(std::size_t n) {
    ++news;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}

}  // namespace check

void* operator new(std::size_t n) { return check::allocate(n); }
void* operator new[](std::size_t n) { return check::allocate(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

int main(int count, char** words) {
    int bad = 0, run = 0;
    for (const auto& t : check::all()) {
        if (count > 1 && t.name.find(words[1]) == std::string_view::npos) continue;
        check::failures = 0;
        const auto start = std::chrono::steady_clock::now();
        t.body();
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("%s %.*s (%.2f s)\n", check::failures ? "FAILED" : "ok    ", static_cast<int>(t.name.size()), t.name.data(), took);
        std::fflush(stdout);
        bad += check::failures > 0;
        ++run;
    }
    std::printf("%d of %d tests passed\n", run - bad, run);
    return bad > 0 || run == 0;
}
