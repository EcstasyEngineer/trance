// A show's folder, kept in step with the disk: themes, media, words, patterns and `show.json`, and the changes that lie over it until
// they are saved. blood/show is the reference.
//
// `open` returns after a look at the folder itself, and `poll` does the rest in short turns, so the first pictures are known long
// before the whole folder is. `poll` waits for nothing, but listing a slow drive can take long, so all of this belongs on a thread of
// its own. While a folder is open its drive cannot be ejected with "Safely remove": Windows needs it open to report changes.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/catalog.h"
#include "core/clock.h"
#include "core/codec.h"
#include "show/ahead.h"
#include "show/disk.h"
#include "show/kinds.h"

namespace show {

// Larger settings, patterns and word lists are refused, both to read and to write: they are mistakes, and reading them would hold up
// the rest.
inline constexpr std::size_t LONGEST_TEXT = 1 << 20;

// What is wrong with a pattern or the settings, and where. Lines and columns count from 1; line 0 is no place.
struct Fault {
    std::size_t line = 0, col = 0;
    std::string why;
    bool operator==(const Fault&) const = default;
};

struct Builtin {
    std::string_view name, source;
};

struct Options {
    // Reads a pattern and says what is wrong with it, if anything.
    std::optional<Fault> (*check)(std::string_view source);
    // A `.pattern` file of the same name in the show's own folder takes a built-in's place.
    std::vector<Builtin> builtin;
    Disk* disk = &windows();
    std::uint64_t (*clock)() = core::now_ns;
    // That help with the first look, and are gone after it.
    int helpers = 3;
};

class Folder {
public:
    // A folder, or a settings file such as `night.json` in one. Nothing if it cannot be opened, and then `why` says so.
    static std::unique_ptr<Folder> open(std::string_view path, Options options, std::string& why);

    // Hears what changed on disk, looks where needed for a few milliseconds, and says what is different, if anything.
    std::optional<core::catalog::Update> poll();
    // Whether more is being found already, so that `poll` should be called again without waiting.
    bool more() const { return next_ < queue_.size(); }
    // The first look at everything is not finished.
    bool opening() const { return opening_; }
    // When `poll` wants to be called at the latest, by the clock. Earlier when `event` is set, if there is one.
    std::uint64_t due() const;
    void* event() const { return watch_ ? watch_->event() : nullptr; }

    // Everything as of the last `poll`, in order of `id`. One that has gone is null.
    const std::vector<std::shared_ptr<const core::catalog::Theme>>& themes() const { return themes_; }
    const std::vector<std::shared_ptr<const core::catalog::Pattern>>& patterns() const { return patterns_; }
    // The settings now: the file with the changes over it.
    const core::Show& show() const { return show_; }
    const std::vector<core::Note>& notes() const { return notes_; }
    const std::string& root() const { return root_; }
    // The name of the settings file in it.
    const std::string& file() const { return file_; }
    // Whether there is anything for `save` to write or `reset` to drop.
    bool changed() const;

    // These say why something was not done, in plain words, and then nothing has changed.
    //
    // Lays a partial show over the settings. The next `poll` reports what that changed.
    std::optional<std::string> change(const core::Json& patch);
    // Drops every change since the file.
    void reset();
    // Writes the changes into the settings file, leaving the rest of it as it was. Refuses once when somebody else has written
    // something new where the changes are.
    std::optional<std::string> save();

private:
    struct Entry {
        std::string name;
        Kind kind = Kind::Junk;
        std::uint64_t size = 0, time = 0;
        std::uint32_t id = 0, rev = 1;
        // Only for word lists and patterns: most files are neither, and there may be very many.
        struct Text {
            // The phrases, or the last good source.
            std::vector<std::string> lines;
            Fault fault;
        };
        std::unique_ptr<Text> text;
    };
    struct Dir {
        std::string name;
        std::uint32_t up = 0;
        // Folders that have gone keep their place, so one that returns is the same theme.
        bool here = false;
        bool dirty = false;
        bool deep = false;
        // Whether there are pattern files in it.
        bool patterns = false;
        std::vector<Entry> entries;
        // Links to folders, and the endings of files that cannot be read.
        std::vector<std::string> links, strange;
        std::string fault;
        // The last listing of the parent that named this folder.
        std::uint64_t seen = 0;
        // When it was first and last touched since it was listed, or 0.
        std::uint64_t first = 0, last = 0;
    };
    // What a listing says about a file, enough to tell that it changed.
    struct Stamp {
        std::uint64_t size = 0, time = 0;
        bool operator==(const Stamp&) const = default;
    };
    struct Job {
        std::uint32_t dir;
        bool deep;
        // While the first look lasts.
        std::shared_ptr<Listing> ahead = {};
    };

    explicit Folder(Options options) : options_(std::move(options)) {}

    void listen(std::uint64_t now);
    void touch(std::uint32_t id, bool deep, std::uint64_t when);
    std::optional<std::uint32_t> id_of(std::string_view name) const;

    void look(const Job& job, std::uint64_t now);
    void enter(const Job& parent, std::string name);
    void leave(std::uint32_t id);
    void unlisted(std::uint32_t id, Error why, std::uint64_t now);
    bool keep_text(Entry::Text& x, bool words, const std::string& path);
    std::string path_of(std::string_view name) const;

    std::optional<core::catalog::Update> settle();
    void settle_themes(core::catalog::Update& u);
    void settle_patterns(core::catalog::Update& u);
    std::optional<core::catalog::Theme> theme_of(std::uint32_t id, bool any_only) const;
    void gather(std::uint32_t id, const core::Theme& own, const core::Theme* from, core::catalog::Theme& t) const;
    std::vector<core::Note> all_notes() const;

    bool read_settings(std::optional<Stamp> found);
    void take_text(const std::string& text);
    void blame(Fault fault);
    void weigh(std::string_view text);
    void adopt(core::Show show);

    Options options_;
    std::string root_, file_ = "show.json";
    std::unique_ptr<Watch> watch_;

    // By theme id. The first is the show's own folder.
    std::vector<Dir> dirs_;
    std::unordered_map<std::string, std::uint32_t> ids_;
    std::unique_ptr<Ahead> ahead_;
    std::vector<Job> queue_;
    std::size_t next_ = 0;
    std::vector<std::uint32_t> touched_;
    std::uint64_t beat_ = 0, pass_ = 0;
    std::uint32_t last_file_ = 0;
    bool opening_ = true, missing_ = false;
    // Something can be shown already.
    bool started_ = false;

    // The settings file: its size and time, its last good text, and what is wrong with it now.
    Stamp stamp_;
    std::string text_;
    Fault fault_;
    // Settings for which the file has new values where the changes have others. `save` asks once, and then replaces them.
    std::vector<std::string> clashes_;
    core::Json changes_;
    core::Show show_;

    std::vector<std::shared_ptr<const core::catalog::Theme>> themes_;
    std::vector<std::shared_ptr<const core::catalog::Pattern>> patterns_;
    std::vector<core::Note> notes_;
    // The next `poll` has something to work out: anything; what the settings say of themes and patterns; the settings.
    bool news_ = false, restyled_ = false, reset_show_ = true;
    // The last update said that more is being found.
    bool told_more_ = false;
};

}  // namespace show
