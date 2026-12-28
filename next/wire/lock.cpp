#include "wire/lock.h"

#include <windows.h>

#include <bcrypt.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace wire {

namespace {

using std::uint8_t;

// Windows documents no way for these to fail. Going on with a key of zeros would be worse than stopping.
void need(NTSTATUS status) {
    if (status < 0) std::abort();
}

Key hash_of(BCRYPT_ALG_HANDLE how, Bytes key, Bytes data) {
    Key out;
    need(BCryptHash(how, const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), out.data(), 32));
    return out;
}
Key sha256(Bytes data) { return hash_of(BCRYPT_SHA256_ALG_HANDLE, {}, data); }
Key hmac(const Key& key, Bytes data) { return hash_of(BCRYPT_HMAC_SHA256_ALG_HANDLE, key, data); }

template <class T>
void forget(T& secret) {
    SecureZeroMemory(&secret, sizeof secret);
}

// Opened once and kept: it takes longer than the rest of a handshake.
BCRYPT_ALG_HANDLE curve() {
    static const BCRYPT_ALG_HANDLE handle = [] {
        BCRYPT_ALG_HANDLE h = nullptr;
        need(BCryptOpenAlgorithmProvider(&h, BCRYPT_ECDH_ALGORITHM, nullptr, 0));
        need(BCryptSetProperty(h, BCRYPT_ECC_CURVE_NAME, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_ECC_CURVE_25519)), sizeof BCRYPT_ECC_CURVE_25519, 0));
        return h;
    }();
    return handle;
}

struct KeyBlob {
    BCRYPT_ECCKEY_BLOB head;
    Key x, y, d;
};

struct KeyHandle {
    BCRYPT_KEY_HANDLE at = nullptr;
    ~KeyHandle() {
        if (at) BCryptDestroyKey(at);
    }
};

void mix_hash(Mix& m, Bytes data) {
    uint8_t both[96];
    std::memcpy(both, m.hash.data(), 32);
    std::memcpy(both + 32, data.data(), data.size());
    m.hash = sha256({both, 32 + data.size()});
}

struct Derived {
    Key a, b, c;
    ~Derived() { forget(*this); }
};

// Noise's HKDF.
Derived derive(const Key& chain, Bytes input) {
    Key secret = hmac(chain, input);
    uint8_t block[33] = {1};
    Derived out;
    out.a = hmac(secret, {block, 1});
    std::memcpy(block, out.a.data(), 32);
    block[32] = 2;
    out.b = hmac(secret, block);
    std::memcpy(block, out.b.data(), 32);
    block[32] = 3;
    out.c = hmac(secret, block);
    forget(secret);
    forget(block);
    return out;
}

void mix_key(Mix& m, Bytes input) {
    const Derived d = derive(m.chain, input);
    m.chain = d.a;
    m.key = d.b;
    m.count = 0;
}

Mix begin(const Key& secret) {
    Mix m;
    // The name is longer than a hash, so it is hashed.
    m.chain = m.hash = sha256(bytes_of(core::wire::NOISE));
    // Both sides mix this in, so that another version's handshake fails instead of being misread.
    mix_hash(m, bytes_of(core::wire::PROLOGUE));
    const Derived d = derive(m.chain, secret);
    m.chain = d.a;
    mix_hash(m, d.b);
    m.key = d.c;
    m.count = 0;
    return m;
}

Nonce nonce_of(std::uint64_t count) {
    Nonce n{};
    std::memcpy(n.data() + 4, &count, 8);
    return n;
}

void push_public(Mix& m, const Key& mine, Hello& to) {
    const Key key = public_of(mine);
    std::copy(key.begin(), key.end(), to.begin());
    mix_hash(m, key);
    mix_key(m, key);
}

Key take_public(Mix& m, const Hello& from) {
    Key key;
    std::copy_n(from.begin(), 32, key.begin());
    mix_hash(m, key);
    mix_key(m, key);
    return key;
}

// Adds the tag of an empty message, which proves everything mixed in so far.
void sign(Mix& m, Hello& to) {
    seal(m.key, nonce_of(m.count++), m.hash, {}, to.data() + 32);
    mix_hash(m, Bytes(to).subspan(32));
}

bool is_signed(Mix& m, const Hello& from) {
    const Bytes tag = Bytes(from).subspan(32);
    uint8_t none;
    if (!open(m.key, nonce_of(m.count++), m.hash, tag, &none)) return false;
    mix_hash(m, tag);
    return true;
}

bool mix_shared(Mix& m, const Key& mine, const Key& theirs) {
    Key both;
    const bool good = agree(mine, theirs, both);
    if (good) mix_key(m, both);
    forget(both);
    return good;
}

}  // namespace

bool agree(const Key& mine, const Key& theirs, Key& both) {
    // Windows wants a public key beside the secret one and does not look at it.
    KeyBlob secret{{BCRYPT_ECDH_PRIVATE_GENERIC_MAGIC, 32}, {9}, {}, mine};
    secret.d[0] &= 248;
    secret.d[31] = static_cast<uint8_t>((secret.d[31] & 127) | 64);
    KeyBlob open{{BCRYPT_ECDH_PUBLIC_GENERIC_MAGIC, 32}, theirs, {}, {}};
    // The top bit means nothing.
    open.x[31] &= 127;
    // Windows refuses a number from the prime 2^255 - 19 up, where the RFC wants what is left of it.
    if (open.x[31] == 127 && open.x[0] >= 0xED && std::all_of(open.x.begin() + 1, open.x.end() - 1, [](uint8_t x) { return x == 0xFF; })) {
        open.x = {static_cast<uint8_t>(open.x[0] - 0xED)};
    }
    KeyHandle a, b;
    BCRYPT_SECRET_HANDLE shared = nullptr;
    both = {};
    ULONG size = 0;
    const bool good = BCryptImportKeyPair(curve(), nullptr, BCRYPT_ECCPRIVATE_BLOB, &a.at, reinterpret_cast<PUCHAR>(&secret), sizeof secret, BCRYPT_NO_KEY_VALIDATION) >= 0 &&
        BCryptImportKeyPair(curve(), nullptr, BCRYPT_ECCPUBLIC_BLOB, &b.at, reinterpret_cast<PUCHAR>(&open), sizeof open - 32, BCRYPT_NO_KEY_VALIDATION) >= 0 &&
        BCryptSecretAgreement(a.at, b.at, &shared, 0) >= 0 && BCryptDeriveKey(shared, BCRYPT_KDF_RAW_SECRET, nullptr, both.data(), 32, &size, 0) >= 0 && size == 32;
    if (shared) BCryptDestroySecret(shared);
    forget(secret);
    // Windows gives it the other way round.
    std::reverse(both.begin(), both.end());
    return good && std::any_of(both.begin(), both.end(), [](uint8_t x) { return x != 0; });
}

Key public_of(const Key& mine) {
    Key out;
    if (!agree(mine, {9}, out)) std::abort();
    return out;
}

Key random_key() {
    Key k;
    need(BCryptGenRandom(nullptr, k.data(), 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    return k;
}

Key secret_of(std::string_view code) { return sha256(bytes_of(code)); }

Lock::~Lock() {
    forget(out_key_);
    forget(in_key_);
}

void Lock::seal(std::string_view plain, std::string& out) {
    const std::size_t n = plain.size() + TAG, at = out.size();
    out.resize(at + 2 + n);
    out[at] = static_cast<char>(n >> 8);
    out[at + 1] = static_cast<char>(n & 255);
    wire::seal(out_key_, nonce_of(out_count_++), {}, bytes_of(plain), reinterpret_cast<uint8_t*>(out.data() + at + 2));
}

Lock::Opened Lock::open(std::string_view in, std::string& plain, std::size_t& used) {
    if (in.size() < 2) return Opened::Wait;
    const std::size_t n = static_cast<std::size_t>(static_cast<uint8_t>(in[0])) << 8 | static_cast<uint8_t>(in[1]);
    if (n < TAG || n > core::wire::SEALED + TAG) return Opened::Broken;
    if (in.size() < n + 2) return Opened::Wait;
    const std::size_t at = plain.size();
    plain.resize(at + n - TAG);
    if (!wire::open(in_key_, nonce_of(in_count_), {}, bytes_of(in.substr(2, n)), reinterpret_cast<uint8_t*>(plain.data() + at))) {
        plain.resize(at);
        return Opened::Broken;
    }
    ++in_count_;
    used = n + 2;
    return Opened::Plain;
}

Greeting::Greeting(const Key& secret, const Key& mine) : mix_(begin(secret)), mine_(mine) {
    push_public(mix_, mine, message_);
    sign(mix_, message_);
}

std::optional<Lock> Greeting::finish(const Hello& answer) const {
    Mix m = mix_;
    const Key theirs = take_public(m, answer);
    if (!mix_shared(m, mine_, theirs) || !is_signed(m, answer)) return {};
    const Derived d = derive(m.chain, {});
    return Lock(d.a, d.b);
}

std::optional<Lock> welcome(const Key& secret, const Key& mine, const Hello& message, Hello& answer) {
    Mix m = begin(secret);
    const Key theirs = take_public(m, message);
    if (!is_signed(m, message)) return {};
    push_public(m, mine, answer);
    if (!mix_shared(m, mine, theirs)) return {};
    sign(m, answer);
    const Derived d = derive(m.chain, {});
    return Lock(d.b, d.a);
}

}  // namespace wire
