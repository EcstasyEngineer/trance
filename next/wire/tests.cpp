#include "json/check.h"

int main(int count, char** words) { return check::run(count > 1 ? words[1] : ""); }
