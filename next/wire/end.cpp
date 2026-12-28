#include <algorithm>
#include <cstring>

#include "wire/inside.h"

namespace wire {

namespace {

// Bytes read at once, and how often in one visit, so that a fast talker cannot hold up the rest.
constexpr DWORD CHUNK = 65536;
constexpr int VISITS = 16;

}  // namespace

bool Lines::take(std::string_view bytes, std::size_t most) {
    if (dropping_) {
        const std::size_t end = bytes.find('\n');
        if (end == bytes.npos) return true;
        bytes.remove_prefix(end + 1);
        dropping_ = false;
    }
    if (start_ > 0) {
        kept_.erase(0, start_);
        scanned_ -= start_;
        start_ = 0;
    }
    kept_ += bytes;
    if (kept_.size() <= most || first()) return true;
    kept_ = {};
    scanned_ = 0;
    dropping_ = true;
    return false;
}

std::optional<std::string_view> Lines::first() {
    if (scanned_ < kept_.size()) {
        const void* end = std::memchr(kept_.data() + scanned_, '\n', kept_.size() - scanned_);
        scanned_ = end ? static_cast<std::size_t>(static_cast<const char*>(end) - kept_.data()) : kept_.size();
    }
    if (scanned_ == kept_.size()) return {};
    return std::string_view(kept_).substr(start_, scanned_ - start_);
}

void Lines::drop() {
    start_ = ++scanned_;
    if (start_ < kept_.size()) return;
    // A long line is not kept room for.
    if (kept_.capacity() > 4 * CHUNK) kept_ = {};
    kept_.clear();
    start_ = scanned_ = 0;
}

End::~End() {
    for (Doing* d : {&reading_, &writing_, &accepting_}) {
        if (!d->on) continue;
        CancelIoEx(pipe_.get(), d);
        // `event_` is shared, so waiting for it would not do. Being cancelled takes no time.
        while (!HasOverlappedIoCompleted(d)) SwitchToThread();
    }
}

void End::begin(Doing& d) {
    static_cast<OVERLAPPED&>(d) = {};
    d.hEvent = event_;
    d.on = true;
    started = true;
}

End::Went End::went(Doing& d, DWORD& bytes) {
    if (!HasOverlappedIoCompleted(&d)) return Went::Waits;
    d.on = false;
    return GetOverlappedResult(pipe_.get(), &d, &bytes, FALSE) ? Went::Done : Went::Failed;
}

bool End::accepted() {
    if (accepted_) return true;
    DWORD none;
    if (accepting_.on) {
        const Went w = went(accepting_, none);
        if (w == Went::Waits) return false;
        // Whoever connected and left at once may have said something, which the next reading finds.
        return accepted_ = true;
    }
    begin(accepting_);
    if (ConnectNamedPipe(pipe_.get(), &accepting_)) return false;
    if (GetLastError() == ERROR_IO_PENDING) return false;
    accepting_.on = false;
    return accepted_ = true;
}

bool End::fill(std::size_t most) {
    if (socket_) return fill_sealed(most);
    if (!chunk_) chunk_ = std::make_unique_for_overwrite<char[]>(CHUNK);
    for (int i = 0; i < VISITS && !gone_ && !lines.first(); ++i) {
        DWORD got = 0;
        if (!reading_.on) {
            begin(reading_);
            if (!ReadFile(pipe_.get(), chunk_.get(), CHUNK, nullptr, &reading_) && GetLastError() != ERROR_IO_PENDING) {
                reading_.on = false;
                gone_ = true;
                return true;
            }
        }
        const Went w = went(reading_, got);
        if (w == Went::Waits) return true;
        if (w == Went::Failed) {
            // Windows drops what a thread was reading when that thread ends. Nothing is lost by it.
            if (GetLastError() == ERROR_OPERATION_ABORTED) continue;
            gone_ = true;
            return true;
        }
        if (!lines.take({chunk_.get(), got}, most)) return false;
    }
    return true;
}

bool End::fill_sealed(std::size_t most) {
    if (!chunk_) chunk_ = std::make_unique_for_overwrite<char[]>(CHUNK);
    std::string plain;
    for (int i = 0; i < VISITS && !lines.first(); ++i) {
        std::size_t used = 0;
        plain.clear();
        switch (lock_.open(std::string_view(raw_in_).substr(raw_used_), plain, used)) {
            case Lock::Opened::Plain:
                raw_used_ += used;
                if (!lines.take(plain, most)) return false;
                continue;
            case Lock::Opened::Broken:
                gone_ = true;
                return true;
            case Lock::Opened::Wait: break;
        }
        if (gone_) return true;
        raw_in_.erase(0, raw_used_);
        raw_used_ = 0;
        const int n = recv(socket_.get(), chunk_.get(), CHUNK, 0);
        if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return true;
        if (n <= 0) {
            gone_ = true;
            return true;
        }
        raw_in_.append(chunk_.get(), static_cast<std::size_t>(n));
        started = true;
    }
    // There may be more, and a socket does not say so twice.
    if (!lines.first()) started = true;
    return true;
}

void End::put(std::string_view line) {
    out_ += line;
    out_ += '\n';
}

void End::flush() {
    if (!owes()) return;
    if (socket_) {
        flush_sealed();
    } else {
        flush_pipe();
    }
    if (gone_ && !writing_.on) {
        out_.clear();
        raw_out_.clear();
        raw_sent_ = 0;
    }
}

void End::flush_pipe() {
    while (!gone_ && (writing_.on || !out_.empty())) {
        if (!writing_.on) {
            sending_.swap(out_);
            out_.clear();
            begin(writing_);
            if (!WriteFile(pipe_.get(), sending_.data(), static_cast<DWORD>(sending_.size()), nullptr, &writing_) && GetLastError() != ERROR_IO_PENDING) {
                writing_.on = false;
                gone_ = true;
                return;
            }
        }
        DWORD sent = 0;
        const Went w = went(writing_, sent);
        if (w == Went::Waits) return;
        if (w == Went::Failed || sent != sending_.size()) gone_ = true;
        if (sending_.capacity() > 4 * CHUNK) sending_ = {};
        sending_.clear();
    }
}

void End::flush_sealed() {
    for (int i = 0; i < 4 * VISITS && !gone_; ++i) {
        if (raw_out_.empty()) {
            const std::size_t n = std::min(out_.size() - sent_, core::wire::SEALED);
            if (n == 0) return;
            lock_.seal(std::string_view(out_).substr(sent_, n), raw_out_);
            sent_ += n;
            if (sent_ == out_.size()) {
                if (out_.capacity() > 4 * CHUNK) out_ = {};
                out_.clear();
                sent_ = 0;
            }
        }
        const int n = send(socket_.get(), raw_out_.data() + raw_sent_, static_cast<int>(raw_out_.size() - raw_sent_), 0);
        if (n < 0) {
            if (WSAGetLastError() != WSAEWOULDBLOCK) gone_ = true;
            return;
        }
        raw_sent_ += static_cast<std::size_t>(n);
        if (raw_sent_ == raw_out_.size()) {
            raw_out_.clear();
            raw_sent_ = 0;
        }
    }
    started = true;
}

}  // namespace wire
