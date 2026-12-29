#include "tist/window.h"

#include "menu/menu.h"
#include "tist/files.h"
#include "tist/link.h"
#include "trance/moving.h"
#include "trance/still.h"

namespace tist {

namespace {

// The folder of the show that was steered last on this computer.
constexpr string_view LAST_SHOW = "last-show";

Question question_of(menu::Question& q) {
    if (auto* r = std::get_if<core::Request>(&q)) return question::Do{std::move(*r)};
    if (auto* c = std::get_if<menu::ask::Call>(&q)) return question::Call{std::move(c->place), std::move(c->code)};
    if (auto* s = std::get_if<menu::ask::Start>(&q)) {
        // What played here last, if that is still there.
        if (s->folder.empty()) s->folder = wire::read_own(wire::own_file(LAST_SHOW));
        if (!exists(s->folder)) s->folder.clear();
        return question::Start{std::move(s->folder)};
    }
    if (std::holds_alternative<menu::ask::Find>(q)) return question::Find{};
    // The other two are decided at the player alone, and the menus do not ask here.
    return question::Leave{};
}

menu::Answer answer_of(Answer& a, bool left) {
    if (auto* f = std::get_if<answer::Found>(&a)) {
        menu::Found all;
        for (Seat& s : f->seats) all.seats.push_back({std::move(s.name), std::move(s.place), std::move(s.about), std::move(s.code), s.remote});
        return all;
    }
    if (auto* j = std::get_if<answer::Joined>(&a)) return menu::Joined{std::move(j->name), j->remote, std::move(j->trouble)};
    if (auto* r = std::get_if<answer::Reply>(&a)) return left ? menu::Answer(menu::Found{}) : std::move(r->reply);
    if (auto* g = std::get_if<answer::Gone>(&a)) return menu::Gone{std::move(g->why)};
    return menu::Changed{};
}

}  // namespace

int show_menus() {
    menu::Booth menus({.remote = true, .read = trance::still, .plays = trance::Moving::open});
    Link link(book());
    if (!menus.show(true)) return 1;
    std::uint64_t asked = 0;
    bool left = false, here = false;
    string last;
    for (;;) {
        while (auto note = menus.next()) {
            if (!note->question) return 0;
            asked = note->id;
            left = std::holds_alternative<menu::ask::Leave>(*note->question);
            link.ask(question_of(*note->question));
        }
        while (auto a = link.hear()) {
            if (const auto* j = std::get_if<answer::Joined>(&*a)) here = !j->remote;
            const auto* reply = std::get_if<answer::Reply>(&*a);
            if (const auto* look = reply ? std::get_if<core::reply::Look>(&reply->reply) : nullptr; look && here && look->now.folder != last) {
                last = look->now.folder;
                wire::Error why;
                // Without it, trance starts as it does by itself.
                wire::write_own(wire::own_file(LAST_SHOW), last, why);
            }
            if (std::holds_alternative<answer::Changed>(*a)) menus.changed();
            else menus.answer(asked, answer_of(*a, left));
        }
        std::vector<HANDLE> all = link.ready();
        all.push_back(menus.asked());
        WaitForMultipleObjects(static_cast<DWORD>(all.size()), all.data(), FALSE, link.rest());
    }
}

}  // namespace tist
