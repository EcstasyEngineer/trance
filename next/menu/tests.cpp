#include "json/check.h"
#include "menu/fake.h"

int wmain(int count, wchar_t** words) {
    const std::wstring_view what = count > 1 ? words[1] : L"";
    if (what == L"shots" && count == 3) return menu::fake::shots(words[2]);
    return check::run();
}
