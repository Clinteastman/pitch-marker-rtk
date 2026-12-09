// A tiny test runner, so the PC tests need nothing but a C++17 compiler.
#pragma once

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace t {

struct Case {
  const char* name;
  std::function<void()> fn;
};

inline std::vector<Case>& cases() {
  static std::vector<Case> c;
  return c;
}

inline int& failures() {
  static int f = 0;
  return f;
}

struct Register {
  Register(const char* name, std::function<void()> fn) { cases().push_back({name, std::move(fn)}); }
};

inline void fail(const char* file, int line, const std::string& what) {
  failures()++;
  std::printf("  FAIL %s:%d: %s\n", file, line, what.c_str());
}

}  // namespace t

#define TEST_CAT2(a, b) a##b
#define TEST_CAT(a, b) TEST_CAT2(a, b)
#define TEST(name)                                                         \
  static void name();                                                      \
  static t::Register TEST_CAT(reg_, name)(#name, name);                    \
  static void name()

#define CHECK(cond)                                  \
  do {                                               \
    if (!(cond)) t::fail(__FILE__, __LINE__, #cond); \
  } while (0)

#define CHECK_EQ(a, b)                                                                      \
  do {                                                                                      \
    auto va_ = (a);                                                                         \
    auto vb_ = (b);                                                                         \
    if (!(va_ == vb_))                                                                      \
      t::fail(__FILE__, __LINE__, std::string(#a " == " #b " (got ") + std::to_string(va_) + \
                                      " vs " + std::to_string(vb_) + ")");                  \
  } while (0)

#define CHECK_STR(a, b)                                                                     \
  do {                                                                                      \
    std::string va_ = (a);                                                                  \
    std::string vb_ = (b);                                                                  \
    if (va_ != vb_) t::fail(__FILE__, __LINE__, std::string(#a " == \"") + vb_ + "\" (got \"" + va_ + "\")"); \
  } while (0)
