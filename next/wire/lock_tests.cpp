#include <cstring>

#include "wire/lock.h"
#include "wire/tests.h"

using namespace wire;

namespace {

std::string hex(std::string_view bytes) {
    std::string s;
    for (char c : bytes) {
        s += "0123456789abcdef"[static_cast<unsigned char>(c) >> 4];
        s += "0123456789abcdef"[c & 15];
    }
    return s;
}
template <std::size_t N>
std::string hex(const std::array<std::uint8_t, N>& a) {
    return hex({reinterpret_cast<const char*>(a.data()), N});
}
std::string from_hex(std::string_view s) {
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    std::string out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) out += static_cast<char>(digit(s[i]) << 4 | digit(s[i + 1]));
    return out;
}
template <std::size_t N>
std::array<std::uint8_t, N> array_of(std::string_view text) {
    const std::string b = from_hex(text);
    std::array<std::uint8_t, N> out{};
    CHECK(b.size() == N);
    if (b.size() == N) std::memcpy(out.data(), b.data(), N);
    return out;
}
Key key_from(int first) {
    Key k;
    for (int i = 0; i < 32; ++i) k[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(first + i);
    return k;
}

constexpr std::string_view CODE = "K7QD-M2XP-9RTW-4HJC";

std::string opened(Lock& lock, std::string_view all, Lock::Opened& last) {
    std::string plain;
    std::size_t used = 0;
    while ((last = lock.open(all, plain, used)) == Lock::Opened::Plain) all.remove_prefix(used);
    return plain;
}

}  // namespace

TEST("ChaCha20-Poly1305 gives what RFC 8439 says, section 2.8.2") {
    Key key;
    for (std::size_t i = 0; i < 32; ++i) key[i] = static_cast<std::uint8_t>(0x80 + i);
    const auto nonce = array_of<12>("070000004041424344454647");
    const std::string about = from_hex("50515253c0c1c2c3c4c5c6c7");
    const std::string_view plain = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    std::string out(plain.size() + TAG, 0);
    seal(key, nonce, bytes_of(about), bytes_of(plain), reinterpret_cast<std::uint8_t*>(out.data()));
    CHECK(hex(out) ==
          "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
          "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b61161ae10b594f09e26a7e902ecbd060"
          "0691");
    std::string back(plain.size(), 0);
    CHECK(open(key, nonce, bytes_of(about), bytes_of(out), reinterpret_cast<std::uint8_t*>(back.data())) && back == plain);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] ^= 4;
        CHECK(!open(key, nonce, bytes_of(about), bytes_of(out), reinterpret_cast<std::uint8_t*>(back.data())));
        out[i] ^= 4;
    }
}

TEST("every length comes back as it was, in place too") {
    for (std::size_t n = 0; n < 700; ++n) {
        std::string text(n + TAG, 0);
        for (std::size_t i = 0; i < n; ++i) text[i] = static_cast<char>(i * 7 + n);
        const std::string was = text.substr(0, n);
        auto* at = reinterpret_cast<std::uint8_t*>(text.data());
        seal(key_from(3), {}, {}, {at, n}, at);
        CHECK(n < 16 || text.substr(0, n) != was);
        CHECK(open(key_from(3), {}, {}, bytes_of(text), at) && text.substr(0, n) == was);
    }
}

TEST("X25519 gives what RFC 7748 says") {
    Key out;
    CHECK(agree(array_of<32>("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4"), array_of<32>("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c"), out));
    CHECK(hex(out) == "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
    // This one has its top bit set, which has to be passed over.
    CHECK(agree(array_of<32>("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d"), array_of<32>("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493"), out));
    CHECK(hex(out) == "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957");
    const Key bob = array_of<32>("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    CHECK(hex(public_of(bob)) == "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
    CHECK(agree(bob, array_of<32>("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"), out));
    CHECK(hex(out) == "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    // Keys chosen to make the result known: 0, 1, and one of order 8.
    CHECK(!agree(key_from(1), {}, out) && !agree(key_from(1), {1}, out));
    CHECK(!agree(key_from(1), array_of<32>("e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800"), out));
    // A number that is not below the prime counts as what is left of it: this is 9 again.
    CHECK(agree(key_from(1), array_of<32>("f6ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"), out) && out == public_of(key_from(1)));
}

// The expected bytes come from a separate implementation, in Python, that was itself checked against RFC 7748 and 8439.
TEST("the handshake and the messages are the ones Noise describes, and Blood's to the byte") {
    const Key secret = secret_of(CODE);
    const Greeting greeting(secret, key_from(1));
    CHECK(hex(greeting.message()) == "07a37cbc142093c8b755dc1b10e86cb426374ad16aa853ed0bdfc0b2b86d1c7c22cb000606b693bee2b7de8dfbb18217");
    Hello two;
    auto player = welcome(secret, key_from(101), greeting.message(), two);
    CHECK(player.has_value());
    if (!player) return;
    CHECK(hex(two) == "5714769d116bf76436ae74bc793d2c30ad1903c59ac5273805c7e2698b410c36bab6e8d90fb66fe786d711828cb0d383");
    auto caller = greeting.finish(two);
    CHECK(caller.has_value());
    if (!caller) return;
    std::string there, back;
    caller->seal("\"look\"\n", there);
    caller->seal("\"save\"\n", there);
    player->seal("\"ok\"\n", back);
    CHECK(hex(there) == "001745e7cf18f0b987e3d441554fc7da77191f9b692ad3aa4f0017119e7c77af09b65a87aad8e1b8bf8701a96a378ea07b67");
    CHECK(hex(back) == "00150165f54906bacfce86461da2efdbcf919ec8f60a1f");
    Lock::Opened last;
    CHECK(opened(*player, there, last) == "\"look\"\n\"save\"\n" && last == Lock::Opened::Wait);
    CHECK(opened(*caller, back, last) == "\"ok\"\n" && last == Lock::Opened::Wait);
}

TEST("neither side gets anywhere without the code, or with a message that was changed") {
    const Key secret = secret_of(CODE);
    const Greeting greeting(secret, key_from(1));
    Hello two, none;
    CHECK(!welcome(secret_of("K7QD-M2XP-9RTW-4HJD"), key_from(101), greeting.message(), none));
    CHECK(welcome(secret, key_from(101), greeting.message(), two).has_value());
    for (std::size_t i = 0; i < two.size(); ++i) {
        // The top bit of a public key means nothing, but the hash still covers it.
        Hello bad = greeting.message(), worse = two;
        bad[i] ^= 0x80;
        worse[i] ^= 0x80;
        CHECK(!welcome(secret, key_from(101), bad, none) && !greeting.finish(worse));
    }
}

TEST("a message that was changed, repeated, swapped or cut does not open") {
    for (int damage = 0; damage < 4; ++damage) {
        Lock a(key_from(7), key_from(9)), b(key_from(9), key_from(7));
        std::string sent;
        a.seal("one", sent);
        const std::size_t first = sent.size();
        a.seal("two", sent);
        if (damage == 0) sent[first - 1] ^= 1;
        if (damage == 1) sent = sent.substr(0, first) + sent.substr(0, first);
        if (damage == 2) sent = sent.substr(first);
        if (damage == 3) sent[1] -= 1;
        Lock::Opened last;
        CHECK(opened(b, sent, last) == (damage == 1 ? "one" : "") && last == Lock::Opened::Broken);
    }
}
