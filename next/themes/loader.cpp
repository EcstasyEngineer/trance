#include <windows.h>

#include <avrt.h>

#include <atomic>
#include <cassert>
#include <new>

#include "media/media.h"
#include "themes/themes.h"
#include "webm/webm.h"

namespace themes {

namespace {

struct CloseIt {
    void operator()(void* h) const { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
using Handle = std::unique_ptr<void, CloseIt>;

// Messages from one thread to one other. What does not fit waits with the sender.
template <class T, size_t SIZE>
class Ring {
public:
    // False, and `v` as it was, while there is no room.
    bool post(T& v) {
        const size_t at = written_.load(std::memory_order_relaxed);
        if (at - read_.load(std::memory_order_acquire) == SIZE) return false;
        slots_[at % SIZE] = std::move(v);
        written_.store(at + 1, std::memory_order_release);
        return true;
    }
    std::optional<T> collect() {
        const size_t at = read_.load(std::memory_order_relaxed);
        if (at == written_.load(std::memory_order_acquire)) return std::nullopt;
        std::optional<T> v(std::move(slots_[at % SIZE]));
        read_.store(at + 1, std::memory_order_release);
        return v;
    }
    bool empty() const { return read_.load(std::memory_order_acquire) == written_.load(std::memory_order_acquire); }

private:
    std::array<T, SIZE> slots_{};
    std::atomic<size_t> written_{0};
    // So that the two threads do not take each other's line of memory.
    char between_[64] = {};
    std::atomic<size_t> read_{0};
};

// Why a file cannot be used, and whether that may pass.
struct Trouble { std::string why; bool later = false; };

class File {
public:
    bool open(const std::string& path, Trouble& why) {
        std::wstring wide(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), wide.data(), static_cast<int>(wide.size()));
        for (wchar_t& c : wide) if (c == L'/') c = L'\\';
        // Only so can a path be longer than 260 characters.
        if (wide.size() >= MAX_PATH - 12 && wide.size() > 2 && wide[1] == L':') wide.insert(0, L"\\\\?\\");
        else if (wide.size() >= MAX_PATH - 12 && wide.starts_with(L"\\\\") && !wide.starts_with(L"\\\\?\\")) wide.replace(0, 2, L"\\\\?\\UNC\\");
        // Sharing everything: others may write to it, rename it and delete it meanwhile.
        at_.reset(CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (at_.get() == INVALID_HANDLE_VALUE) {
            why = {"cannot be opened (Windows error " + std::to_string(GetLastError()) + ")", true};
            return false;
        }
        LARGE_INTEGER size;
        if (!GetFileSizeEx(at_.get(), &size) || size.QuadPart <= 0) {
            why = {"is empty", false};
            return false;
        }
        size_ = static_cast<uint64_t>(size.QuadPart);
        return true;
    }
    uint64_t size() const { return size_; }
    // Exactly `len` bytes from `from`.
    bool read(uint64_t from, size_t len, uint8_t* to) const {
        if (from > size_ || len > size_ - from) return false;
        while (len > 0) {
            OVERLAPPED place = {};
            place.Offset = static_cast<DWORD>(from);
            place.OffsetHigh = static_cast<DWORD>(from >> 32);
            DWORD done = 0;
            if (!ReadFile(at_.get(), to, static_cast<DWORD>(std::min<size_t>(len, 1 << 26)), &done, &place) || done == 0) return false;
            from += done;
            to += done;
            len -= done;
        }
        return true;
    }

private:
    Handle at_;
    uint64_t size_ = 0;
};

// One of the two decoders is there.
struct Show {
    uint32_t track, epoch;
    Fit fit;
    File file;
    std::optional<media::Gif> gif;
    std::unique_ptr<webm::Film> film;
    // How many frames a GIF has at least.
    uint32_t count = 0;
    // Frames still wanted.
    uint32_t wanted = 0;
    bool first = false;
    // Its end has been reported, and nobody has asked for more yet.
    bool ended = false;
    bool any = false;
};

}  // namespace

// What a thread and the frame loop share. The last one to leave it clears it away.
struct Loader::Desk {
    // Hundreds of messages.
    Ring<Job, 256> jobs;
    Ring<Done, 256> answers;
    Handle wake{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    // Tells the loader of an answer.
    std::shared_ptr<void> news;
    std::atomic<bool> stop{false};
    // This is the picture thread.
    bool stills = false;
    size_t memory = 0;

    static DWORD WINAPI enter(void* desk);
};

namespace {

template <class Desk>
class Worker {
public:
    explicit Worker(Desk& desk) : desk_(desk) {}

    void work() {
        // Pictures can wait; the next frame of a film cannot. The frame loop itself should be above both. The first pictures are waited for,
        // though.
        int eager = desk_.stills ? 2 : 0;
        while (!desk_.stop) {
            while (auto job = desk_.jobs.collect()) {
                // A picture can take long.
                if (desk_.stop) return;
                std::visit([&](auto& j) { obey(j); }, *job);
                // Two steps, because `hurry` raises the whole program by about as much: no higher than other programs.
                if (std::holds_alternative<job::Still>(*job) && eager > 0 && --eager == 0) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
            }
            // Looked at last of all: a message posted after this rings.
            if (!step() && desk_.jobs.empty() && !desk_.stop) WaitForSingleObject(desk_.wake.get(), INFINITE);
        }
    }

private:
    void answer(Done done) {
        // The frame loop may be held up for a while, but not for good.
        while (!desk_.answers.post(done) && !desk_.stop) WaitForSingleObject(desk_.wake.get(), 5);
        SetEvent(desk_.news.get());
    }

    const uint8_t* lend(media::Buffer b) {
        lent_.push_back(std::move(b));
        return lent_.back().data();
    }

    void obey(job::Still& j) {
        Trouble why;
        media::Still s;
        if (!decode(j, s, why)) return answer(done::Bad{j.file, j.rev, std::move(why.why), why.later});
        const uint32_t w = s.width, h = s.height;
        answer(done::Still{j.file, j.rev, {lend(std::move(s.rgba)), w, h}});
    }

    bool decode(const job::Still& j, media::Still& out, Trouble& why) try {
        File file;
        if (!file.open(j.path, why)) return false;
        why = {"is too large to be read", false};
        if (file.size() > desk_.memory) return false;
        media::Buffer bytes(static_cast<size_t>(file.size()));
        why = {"cannot be read", true};
        if (!file.read(0, bytes.size(), bytes.data())) return false;
        media::Error e;
        auto s = media::load({bytes.data(), bytes.size()}, {[&](uint32_t w, uint32_t h) { return j.fit.side(w, h); }, true, desk_.memory}, e);
        if (s) return out = std::move(*s), true;
        why = {e.text(), false};
        return false;
    } catch (const std::bad_alloc&) {
        why = {"does not fit in memory now", true};
        return false;
    }

    void obey(job::Open& j) {
        stop(j.track);
        auto s = std::make_unique<Show>();
        s->track = j.track;
        s->epoch = j.epoch;
        s->fit = j.fit;
        Trouble why;
        if (open(*s, j.path, why)) shows_.push_back(std::move(s));
        else answer(done::Broken{j.track, j.epoch, std::move(why.why), why.later});
    }

    bool open(Show& s, const std::string& path, Trouble& why) try {
        if (!s.file.open(path, why)) return false;
        const auto fetch = [&](uint64_t at, size_t len, uint8_t* to) { return s.file.read(at, len, to); };
        char start[4] = {};
        if (s.file.read(0, 4, reinterpret_cast<uint8_t*>(start)) && std::string_view(start, 4) == "GIF8") {
            media::Error e;
            s.gif = media::Gif::open(s.file.size(), {[&](uint32_t w, uint32_t h) { return s.fit.side(w, h); }, false, desk_.memory}, fetch, e);
            why = {e.text(), false};
            if (s.gif) s.count = s.gif->at_least();
            return s.gif.has_value();
        }
        webm::Fault fault;
        s.film = webm::Film::open(s.file.size(), 1, desk_.memory, fetch, fault);
        why = {webm::text(fault), fault == webm::Fault::Unread};
        // A byte and a half a pixel, as planes.
        if (s.film) s.film->limit(s.fit.side(s.film->width(), s.film->height(), 1.5f));
        return s.film != nullptr;
    } catch (const std::bad_alloc&) {
        why = {"does not fit in memory now", true};
        return false;
    }

    template <class Use>
    void of(uint32_t track, uint32_t epoch, Use use) {
        for (auto& s : shows_) if (s->track == track && s->epoch == epoch) use(*s);
    }
    void obey(job::More& j) { of(j.track, j.epoch, [&](Show& s) { s.wanted += j.count, s.first = j.first; }); }
    void obey(job::Again& j) { of(j.track, j.epoch, [](Show& s) { s.ended = false; }); }
    void obey(job::Stop& j) { stop(j.track); }
    void obey(job::Forget& j) { j.theme.reset(); }
    void obey(job::Free& j) {
        const auto l = std::find_if(lent_.begin(), lent_.end(), [&](const media::Buffer& b) { return b.data() == j.at; });
        if (l == lent_.end()) return;
        // The next frame of a film has the same size.
        if (!shows_.empty() && spare_.size() < 2) spare_.push_back(std::move(*l));
        lent_.erase(l);
    }

    void stop(uint32_t track) {
        std::erase_if(shows_, [&](const auto& s) { return s->track == track; });
        if (shows_.empty()) spare_.clear();
    }

    // Decodes one frame, of the clip that needs it most. False if none does.
    bool step() {
        Show* best = nullptr;
        for (auto& s : shows_) if (s->wanted > 0 && !s->ended && (!best || s->first)) best = s.get();
        if (!best) return false;
        Show& s = *best;
        media::Buffer b;
        if (!spare_.empty()) {
            b = std::move(spare_.back());
            spare_.pop_back();
        }
        Pixels p;
        float delay = 0;
        std::string why;
        if (next_frame(s, b, p, delay, why)) {
            --s.wanted;
            s.any = true;
            p.at = lend(std::move(b));
            answer(done::Frame{s.track, s.epoch, p, delay, s.film ? static_cast<uint32_t>(s.film->at_least() / delay) : s.count});
            return true;
        }
        if (s.any && why.empty()) {
            // Back to the start.
            if (s.film) {
                if (s.film->fault() != webm::Fault::None) why = std::string("plays, but not all of it: it ") + webm::text(s.film->fault());
                s.film->reset();
            } else {
                s.gif->reset();
            }
            s.ended = true;
            answer(done::End{s.track, s.epoch, std::move(why)});
            return true;
        }
        answer(done::Broken{s.track, s.epoch, why.empty() ? "has nothing in it that can be shown" : std::move(why), false});
        stop(s.track);
        return true;
    }

    // False at the end; and if the film cannot go on, `why` is something.
    static bool next_frame(Show& s, media::Buffer& b, Pixels& p, float& delay, std::string& why) try {
        const auto fetch = [&](uint64_t at, size_t len, uint8_t* to) { return s.file.read(at, len, to); };
        if (s.gif) {
            if (!s.gif->next(fetch)) return false;
            p.width = s.gif->width();
            p.height = s.gif->height();
            b.hold(p.bytes());
            std::copy_n(s.gif->rgba(), b.size(), b.data());
            delay = s.gif->delay();
            return true;
        }
        webm::Frame f;
        webm::Fault fault;
        if (!s.film->next(b, f, fetch, fault)) {
            why = webm::text(fault);
            return false;
        }
        p = {nullptr, f.picture.width, f.picture.height, f.layout, f.colours};
        delay = f.delay;
        return true;
    } catch (const std::bad_alloc&) {
        why = "does not fit in memory";
        return false;
    }

    Desk& desk_;
    std::vector<std::unique_ptr<Show>> shows_;
    // Pixels passed on, by address.
    std::vector<media::Buffer> lent_, spare_;
};

}  // namespace

DWORD WINAPI Loader::Desk::enter(void* p) {
    const std::unique_ptr<std::shared_ptr<Desk>> desk(static_cast<std::shared_ptr<Desk>*>(p));
    Worker<Desk>(**desk).work();
    return 0;
}

std::unique_ptr<Loader> Loader::start(const Memory& memory) {
    std::unique_ptr<Loader> l(new Loader);
    l->news_ = std::shared_ptr<void>(CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseIt());
    if (!l->news_) return nullptr;
    // The picture thread and one for each reel.
    for (size_t i = 0; i < 1 + Bank::REELS; ++i) {
        auto desk = std::make_shared<Desk>();
        desk->news = l->news_;
        desk->stills = i == 0;
        desk->memory = memory.work;
        if (!desk->wake) return nullptr;
        auto own = std::make_unique<std::shared_ptr<Desk>>(desk);
        // The size is what may be used, not what is used from the start.
        void* const thread = CreateThread(nullptr, 4 << 20, Desk::enter, own.get(), STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (!thread) return nullptr;
        own.release();
        l->desks_.push_back(std::move(desk));
        l->threads_.push_back(thread);
    }
    return l;
}

void Loader::turn(Bank& bank) {
    for (const auto& desk : desks_) while (auto done = desk->answers.collect()) bank.deliver(std::move(*done));
    auto& jobs = bank.out_.jobs;
    if (jobs.empty()) return;
    std::array<bool, 1 + Bank::REELS> told{};
    size_t sent = 0;
    // What there is no room for goes in the next frame, and what comes after it too, for the order matters.
    for (; sent < jobs.size() && desks_[jobs[sent].first]->jobs.post(jobs[sent].second); ++sent) told[jobs[sent].first] = true;
    jobs.erase(jobs.begin(), jobs.begin() + static_cast<std::ptrdiff_t>(sent));
    for (size_t i = 0; i < told.size(); ++i) if (told[i]) SetEvent(desks_[i]->wake.get());
}

void Loader::wait(uint32_t ms) { WaitForSingleObject(news_.get(), ms); }

void Loader::close(Bank& bank, uint32_t grace_ms) {
    assert(bank.out_.lent == 0);
    (void)bank;
    stop(grace_ms);
}

Loader::~Loader() { stop(300); }

void Loader::stop(uint32_t grace_ms) {
    for (const auto& desk : desks_) {
        desk->stop = true;
        SetEvent(desk->wake.get());
    }
    for (void* thread : threads_) {
        // It may be waiting its turn behind other programs.
        SetThreadPriority(thread, THREAD_PRIORITY_ABOVE_NORMAL);
        if (WaitForSingleObject(thread, grace_ms) != WAIT_OBJECT_0) grace_ms = 0;
        CloseHandle(thread);
    }
    threads_.clear();
    desks_.clear();
}

void hurry() {
    // The graphics driver has a thread of its own in here, and showing a picture waits for it. Under a full load that one was kept waiting for a fifth
    // of a second at a time, however urgent this thread was.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    DWORD index = 0;
    const HANDLE entry = AvSetMmThreadCharacteristicsW(L"Games", &index);
    // Without that service the thread is at least above the ordinary ones.
    if (!entry || !AvSetMmThreadPriority(entry, AVRT_PRIORITY_HIGH)) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
}

uint64_t ram() {
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof status;
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : uint64_t{2} << 30;
}

std::string system_font() {
    for (const char* name : {"arial.ttf", "segoeui.ttf", "calibri.ttf"}) {
        std::string path = std::string("C:/Windows/Fonts/") + name;
        const DWORD kind = GetFileAttributesA(path.c_str());
        if (kind != INVALID_FILE_ATTRIBUTES && !(kind & FILE_ATTRIBUTE_DIRECTORY)) return path;
    }
    return {};
}

}  // namespace themes
