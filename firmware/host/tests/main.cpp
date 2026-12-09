#include <cstdio>

#include "test.h"

int main() {
  int failedCases = 0;
  for (auto& c : t::cases()) {
    int before = t::failures();
    c.fn();
    bool ok = t::failures() == before;
    if (!ok) failedCases++;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", c.name);
  }
  std::printf("\n%zu tests, %d failed\n", t::cases().size(), failedCases);
  return failedCases ? 1 : 0;
}
