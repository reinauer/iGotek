#include <cstdio>
#include <cstdlib>

#include "igotek/host_name.h"

using igotek::host_name;

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

int main() {
    CHECK(host_name("A4000") == "a4000");
    CHECK(host_name("Amiga 4000 (left)") == "amiga-4000-left");
    CHECK(host_name("  --My_Amiga.. ") == "my-amiga");
    CHECK(host_name("K\xc3\xbc" "che") == "k-che");
    CHECK(host_name("").empty() && host_name(" \xe2\x98\x85 -").empty());
    CHECK(host_name(std::string(100, 'x')).size() == 63);
    CHECK(host_name(std::string(62, 'x') + " yz") == std::string(62, 'x'));
}
