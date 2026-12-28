// `check`: everything wrong with a show, without playing it.
#include "lang/lang.h"
#include "tist/commands.h"
#include "tist/files.h"

namespace tist {

std::vector<core::Note> check(const string& path) {
    if (!lower(path).ends_with(".pattern")) {
        // PUT TOGETHER HERE: a whole folder needs the readers of `show`, and the decoders of `media` and `webm`, which are other
        // packages. blood/tist/check.blood, from `show.open` on, says what to look at and in what words.
        const string whole = whole_path(path);
        if (!exists(whole)) {
            string shown = whole;
            for (char& c : shown) c = c == '\\' ? '/' : c;
            fail(shown + " cannot be opened: it is not there");
        }
        fail("this version can only check single pattern files yet");
    }
    lang::Error why;
    if (lang::read(read_text(path), why)) return {};
    return {{path, why.line, why.col, why.message}};
}

}  // namespace tist
