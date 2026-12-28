// The tests of this part: `TEST(name) { CHECK(..); }`, all of them in one program.
#pragma once

#include <cstdio>
#include <vector>

struct Test {
    const char* name;
    void (*run)();
    static std::vector<Test>& all() {
        static std::vector<Test> tests;
        return tests;
    }
    Test(const char* n, void (*r)()) : name(n), run(r) { all().push_back(*this); }
};

inline int failures = 0;

#define TEST_2(line, name)                           \
    static void test_##line();                       \
    static const Test add_##line(name, test_##line); \
    static void test_##line()
#define TEST_1(line, name) TEST_2(line, name)
#define TEST(name) TEST_1(__LINE__, name)
#define CHECK(x) ((x) ? void() : (++failures, void(std::printf("  %s:%d: %s\n", __FILE__, __LINE__, #x))))

// Runs those whose name has `only` in it.
int run_tests(const char* only);
