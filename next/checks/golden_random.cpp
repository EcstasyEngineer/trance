#include "checks/golden.h"
#include "core/random.h"

namespace golden {

namespace {

void randomness(const string& folder) {
    for (const auto& r : records(folder + "/random.txt")) {
        if (r[0] != "draws") continue;  // The bank's choices belong to the bank.
        core::Rng rng(std::stoull(r[1]));
        string raw, low, part;
        for (int i = 0; i < 8; ++i) raw += hex(rng.next(), 16) + " ";
        for (std::uint64_t n : {1ull, 2ull, 3ull, 4ull, 7ull, 100ull, 1'073'741'824ull, 0x8000'0000'0000'0001ull}) {
            for (int i = 0; i < 4; ++i) low += number(rng.below(n)) + " ";
        }
        for (int i = 0; i < 8; ++i) part += bits(rng.unit()) + " ";
        compare("seed " + r[1], raw + low + part, r[2] + r[3] + r[4]);
    }
}

const Part part("random", randomness);

}  // namespace

}  // namespace golden
