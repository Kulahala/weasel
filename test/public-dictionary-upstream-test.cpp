#include "WeaselPublicDictionaryUpstream.h"
#include <iostream>
int main(int argc, char** argv) {
  using namespace weasel::public_dictionary;
  try {
    Require(argc == 2, "usage: network fixture staging");
    auto r = OfficialSnapshot();
    std::cout << r.commit << std::endl;
    Stage(argv[1], r, OfficialTable, [](const auto&) { return true; });
    std::cout << "PASS commit-pinned WinHTTP raw download and checked staging: "
                 "five public tables\n";
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
