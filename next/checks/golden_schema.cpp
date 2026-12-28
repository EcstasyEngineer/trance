#include "checks/golden.h"
#include "show/schema.h"

namespace golden {

namespace {



const Part part("schema", [](const string& folder) { compare("the schema", show::schema() + "\n", all_of(folder + "/schema.json")); });

}  // namespace

}  // namespace golden
