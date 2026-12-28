// `import`: a session of the old version as a show. `convert` does the work; this reads and writes.
#include <algorithm>

#include "lang/lang.h"
#include "tist/commands.h"
#include "tist/convert.h"
#include "tist/files.h"

namespace tist {

string import(const Strings& words) {
    if (words.empty() || words.size() > 2) {
        fail("import needs the old session, and a folder if the show should not be beside it: import \"C:\\old shows\\my.session.json\" [FOLDER]; put quotes around a path with spaces");
    }
    const string old = whole_path(words[0]), home = folder_of_path(old), folder = words.size() == 2 ? whole_path(words[1]) : home;
    const string session = read_text(old);
    Strings builtins;
    for (const lang::Builtin& b : lang::BUILTINS) builtins.emplace_back(b.name);
    const Converted made = convert(session, builtins);
    if (made.files.empty()) fail("nothing in " + old + " could be carried over: " + join(made.lost, " "));
    Strings paths, there, written;
    for (const auto& f : made.files) {
        string path = folder + (folder.ends_with('\\') ? "" : "\\") + f.path;
        std::replace(path.begin(), path.end(), '/', '\\');
        if (may_exist(path)) there.push_back(path);
        paths.push_back(std::move(path));
    }
    if (!there.empty()) fail("nothing was written, because this would replace:\n  " + join(there, "\n  ") + "\nMove what is there, or name another folder.");
    for (std::size_t i = 0; i < paths.size(); ++i) {
        string why;
        // The look above is for the message. This is what keeps a file that appeared since.
        if (write_new(paths[i], made.files[i].text, why)) {
            written.push_back(paths[i]);
            continue;
        }
        string left;
        for (const string& w : written) {
            remove_file(w);
            if (exists(w)) left += "\nThis could not be taken back: " + w;
        }
        fail((left.empty() ? "nothing was written, because " : "it was given up, because ") + paths[i] + " could not be: " + why + left);
    }
    string out;
    for (const string& w : written) out += "wrote " + w + "\n";
    if (!made.lost.empty()) out += "\nWhat is different now:\n";
    for (const string& l : made.lost) out += "- " + l + "\n";
    if (lower(folder) != lower(home)) {
        out += "\nThe pictures and the rest are still in " + home + ". A show plays what is in its own folder, so put them together.\n";
    }
    return out + "\ncheck \"" + folder + "\" says whether anything is wrong with it; open \"" + folder + "\" plays it.\n";
}

}  // namespace tist
