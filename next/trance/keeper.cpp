// The thread that keeps the show's folder: it hears of changes on disk, changes and saves the settings, and reads patterns. A slow drive
// holds up nobody else.
#include <algorithm>

#include "lang/lang.h"
#include "show/folder.h"
#include "trance/talk.h"
#include "trance/windows.h"

namespace trance {

namespace {

// What keeps a pattern from playing.
std::optional<show::Fault> fault_in(std::string_view source) {
    lang::Error e;
    if (lang::read(source, e)) return {};
    return show::Fault{e.line, e.col, std::move(e.message)};
}

std::unique_ptr<show::Folder> open_folder(std::string_view path, std::string& why) {
    show::Options o{.check = fault_in, .builtin = {}};
    for (const lang::Builtin& b : lang::BUILTINS) o.builtin.push_back({b.name, b.source});
    return show::Folder::open(path, std::move(o), why);
}

class Keeper {
public:
    Keeper(std::unique_ptr<show::Folder> f, Lines& lines) : f_(std::move(f)), lines_(lines) {}

    void run() {
        lines_.stage.post(stage::Folder{f_->root()});
        // The first look tells of an empty show too.
        tell(true, core::GLIDE);
        while (!lines_.keeper.closed()) {
            if (auto m = lines_.keeper.take()) {
                std::visit([&](auto& wanted) { hear(wanted); }, *m);
                continue;
            }
            if (f_->more()) {
                tell(false, core::GLIDE);
                continue;
            }
            const std::uint64_t now = core::now_ns(), due = f_->due();
            wait({lines_.keeper.event(), f_->event()}, due <= now ? 0 : static_cast<std::uint32_t>((due - now) / 1'000'000 + 1));
            tell(false, core::GLIDE);
        }
    }

private:
    // First what came of it, then the answer, so that whoever asks next sees it.
    void said(core::Reply reply, float over = core::GLIDE) {
        tell(true, over);
        lines_.desk.post(desk::Said{std::move(reply)});
    }
    static core::Reply reply_of(std::optional<std::string> why) { return why ? refusal(std::move(*why)) : core::Reply(core::reply::Ok{}); }

    void hear(keeper::Change& c) {
        auto why = f_->change(c.patch);
        said(reply_of(std::move(why)), c.over);
    }
    void hear(keeper::Save&) { said(reply_of(f_->save())); }
    void hear(keeper::Reset&) {
        f_->reset();
        said(core::reply::Ok{});
    }
    void hear(keeper::Read& r) {
        for (const auto& p : f_->patterns()) {
            if (p->name == r.pattern) return said(core::reply::Source{p->source});
        }
        said(refusal("There is no pattern called " + r.pattern + "."));
    }
    void hear(keeper::Open& o) {
        std::string why;
        auto next = open_folder(whole_path(o.folder), why);
        if (!next) {
            lines_.desk.post(desk::Said{refusal(std::move(why))});
            return;
        }
        f_ = std::move(next);
        lines_.stage.post(stage::Folder{f_->root()});
        said(core::reply::Ok{});
    }
    void hear(keeper::Pattern& p) {
        std::string_view source = p.source;
        if (const auto id = p.order->pattern()) {
            const auto& all = f_->patterns();
            const auto at = std::lower_bound(all.begin(), all.end(), *id, [](const auto& x, std::uint32_t i) { return x->id < i; });
            source = at != all.end() && (*at)->id == *id ? std::string_view((*at)->source) : std::string_view();
        }
        p.order->open(source);
        lines_.stage.post(stage::Opened{p.book, std::move(p.order)});
    }
    void hear(keeper::Done&) {}

    // Looks at the folder for some milliseconds and tells both what is new. `always` tells the desk in any case.
    void tell(bool always, float over) {
        auto news = f_->poll();
        if (!news && !always) return;
        Facts facts{f_->root(), f_->file(), f_->show(), {}, {}, f_->changed(), f_->notes()};
        bool bare = true;
        for (const auto& t : f_->themes()) {
            if (!t) continue;
            facts.themes.push_back(t->name);
            bare &= t->pictures.empty() && t->clips.empty() && t->words.empty();
        }
        for (const auto& p : f_->patterns()) facts.patterns.push_back(p->name);
        lines_.desk.post(std::move(facts));
        if (news) {
            bare &= !news->more;
            lines_.stage.post(stage::Found{std::move(*news), over, bare});
        }
    }

    std::unique_ptr<show::Folder> f_;
    Lines& lines_;
};

}  // namespace

void keep(const std::string& path, Lines& lines) {
    std::string why;
    auto f = open_folder(path, why);
    if (!f) {
        lines.stage.post(stage::Refused{std::move(why)});
        return;
    }
    Keeper(std::move(f), lines).run();
}

}  // namespace trance
