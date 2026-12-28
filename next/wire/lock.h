// The lock on a network connection: the handshake `Noise_NNpsk0_25519_ChaChaPoly_SHA256` of the Noise protocol framework,
// revision 34, and its messages. The pairing code is the shared secret, so whoever finishes the handshake knows it, on both
// sides. The keys last for one connection: a code that leaks later does not open what was recorded before.
//
// SHA-256, X25519 and random bytes are Windows' own. ChaCha20-Poly1305 is here, because Windows 10 does not have it.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "core/message.h"

namespace wire {

using Bytes = std::span<const std::uint8_t>;
using Key = std::array<std::uint8_t, 32>;
using Nonce = std::array<std::uint8_t, 12>;
// Each of the two messages of the handshake: a public key and a tag.
using Hello = std::array<std::uint8_t, core::wire::HELLO>;

inline constexpr std::size_t TAG = 16;

inline Bytes bytes_of(std::string_view s) { return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()}; }

// RFC 8439. `out` is as long as `plain` and a tag; `plain` may be its beginning.
void seal(const Key& key, const Nonce& nonce, Bytes about, Bytes plain, std::uint8_t* out);
// `out` is as long as `sealed` without its tag, and may be where that is. False, and `out` untouched, when anything was changed.
bool open(const Key& key, const Nonce& nonce, Bytes about, Bytes sealed, std::uint8_t* out);

// RFC 7748. False for a key chosen to make the result known.
bool agree(const Key& mine, const Key& theirs, Key& both);
Key public_of(const Key& mine);

Key random_key();
// What both sides prove they know.
Key secret_of(std::string_view code);

// The keys of a finished handshake.
class Lock {
public:
    Lock() = default;
    Lock(const Key& out, const Key& in) : out_key_(out), in_key_(in) {}
    ~Lock();
    Lock(const Lock&) = default;
    Lock& operator=(const Lock&) = default;

    // Adds one message to `out`: two bytes of length, then the sealed bytes. `plain` is at most core::wire::SEALED bytes.
    void seal(std::string_view plain, std::string& out);
    enum class Opened { Plain, Wait, Broken };
    // Opens the first message of `in` and adds it to `plain`; `used` is how long it was. `Broken`: changed on the way, or not ours.
    Opened open(std::string_view in, std::string& plain, std::size_t& used);
    // Messages opened so far.
    std::uint64_t opened() const { return in_count_; }

private:
    Key out_key_{}, in_key_{};
    std::uint64_t out_count_ = 0, in_count_ = 0;
};

// Noise's symmetric state.
struct Mix {
    Key chain, hash, key;
    std::uint64_t count = 0;
};

// The caller's half. `mine` has to be 32 random bytes that are used once.
class Greeting {
public:
    Greeting(const Key& secret, const Key& mine);
    // What goes out first.
    const Hello& message() const { return message_; }
    // Nothing means that whoever answered does not know the secret.
    std::optional<Lock> finish(const Hello& answer) const;

private:
    Mix mix_;
    Key mine_;
    Hello message_;
};

// The player's half, with its answer. Nothing means that the caller does not know the secret; nothing costly was done for it.
std::optional<Lock> welcome(const Key& secret, const Key& mine, const Hello& message, Hello& answer);

}  // namespace wire
