// Behaviour tests: TEST("what holds") { CHECK(..); }. A program of them runs all, or those whose name has the first argument in it.
#pragma once

#include <cstddef>
#include <string_view>

namespace check {

struct Test {
    Test(std::string_view name, void (*body)());
};
// Counts a failure, and says where unless there were many.
void failed(const char* file, int line, const char* what);
// How often `new` was called on this thread.
std::size_t allocations();

}  // namespace check

#define CHECK_JOIN2(a, b) a##b
#define CHECK_JOIN(a, b) CHECK_JOIN2(a, b)
#define TEST(name)                                                                  \
    static void CHECK_JOIN(test_, __LINE__)();                                      \
    static const check::Test CHECK_JOIN(entry_, __LINE__)(name, CHECK_JOIN(test_, __LINE__)); \
    static void CHECK_JOIN(test_, __LINE__)()
#define CHECK(x) ((x) ? void() : check::failed(__FILE__, __LINE__, #x))
