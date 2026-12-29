#include "checks/golden.h"
#include "show/schema.h"

namespace golden {

namespace {



const Part part("schema", [](const string& folder) { 
    // What came after Blood is taken out whole.
    string here = show::schema() + "\n";
    if (const std::size_t at = here.find(",\"link\":{"); at != string::npos) here.erase(at, here.find('}', at) + 1 - at);
    compare("the schema", here, all_of(folder + "/schema.json"));
 });

}  // namespace

}  // namespace golden
