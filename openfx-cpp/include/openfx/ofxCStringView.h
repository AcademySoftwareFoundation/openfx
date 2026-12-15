// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <cstring>
#include <ostream>
#include <string>
#include <string_view>
#if __has_include(<version>)
#  include <version>
#endif
#ifdef __cpp_lib_format
#  include <format>
#endif

#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx {

// A null-terminated C string that compares by content. The string and enum getters
// return CStringView. A const char* from the property suite compares by address, so
// `pixelDepth() == kOfxBitDepthFloat` would be false for the same text stored in two
// places. With CStringView, that comparison is true.
//
// CStringView converts implicitly to const char* and to std::string_view, so it can
// be passed unchanged to a C function or a string_view parameter, and std::string(s)
// makes a copy. c_str() returns the plain pointer, for printf and other varargs
// functions, which don't accept class types. A CStringView never holds null; a null
// pointer from the host reads as "".
//
// A CStringView owns nothing: the characters belong to whoever supplied the pointer.
// The host may reuse a string's characters at the plugin's next suite call or when
// the action ends, so copy the value into a std::string to keep it longer.
class CStringView {
 public:
  constexpr CStringView() noexcept = default;
  constexpr CStringView(const char* str) noexcept : str_(str ? str : "") {}

  constexpr operator const char*() const noexcept { return str_; }
  constexpr operator std::string_view() const noexcept { return str_; }

  constexpr const char* c_str() const noexcept { return str_; }
  constexpr const char* data() const noexcept { return str_; }
  constexpr bool empty() const noexcept { return *str_ == '\0'; }

  // == and != compare the characters. A null const char* compares as "".
  friend bool operator==(CStringView a, CStringView b) noexcept {
    return std::strcmp(a.str_, b.str_) == 0;
  }
  friend bool operator==(CStringView a, const char* b) noexcept {
    return a == CStringView(b);
  }
  friend bool operator==(const char* a, CStringView b) noexcept {
    return CStringView(a) == b;
  }
  friend bool operator==(CStringView a, std::string_view b) noexcept {
    return std::string_view(a.str_) == b;
  }
  friend bool operator==(std::string_view a, CStringView b) noexcept {
    return a == std::string_view(b.str_);
  }
  friend bool operator==(CStringView a, const std::string& b) noexcept {
    return std::string_view(a.str_) == b;
  }
  friend bool operator==(const std::string& a, CStringView b) noexcept {
    return a == std::string_view(b.str_);
  }
  friend bool operator!=(CStringView a, CStringView b) noexcept { return !(a == b); }
  friend bool operator!=(CStringView a, const char* b) noexcept { return !(a == b); }
  friend bool operator!=(const char* a, CStringView b) noexcept { return !(a == b); }
  friend bool operator!=(CStringView a, std::string_view b) noexcept { return !(a == b); }
  friend bool operator!=(std::string_view a, CStringView b) noexcept { return !(a == b); }
  friend bool operator!=(CStringView a, const std::string& b) noexcept {
    return !(a == b);
  }
  friend bool operator!=(const std::string& a, CStringView b) noexcept {
    return !(a == b);
  }

  // Ordering compares content too, so sorting CStringViews or storing them in a
  // std::set uses their characters. Without these operators, the implicit conversion
  // to const char* would order them by address.
  friend bool operator<(CStringView a, CStringView b) noexcept {
    return std::strcmp(a.str_, b.str_) < 0;
  }
  friend bool operator>(CStringView a, CStringView b) noexcept { return b < a; }
  friend bool operator<=(CStringView a, CStringView b) noexcept { return !(b < a); }
  friend bool operator>=(CStringView a, CStringView b) noexcept { return !(a < b); }

  // Writes the characters, as for a const char*. openfx::format and the Logger use
  // this operator, so both accept a CStringView as an argument.
  friend std::ostream& operator<<(std::ostream& os, CStringView s) {
    return os << s.str_;
  }
  // fmt formats a CStringView as this string_view: fmt 10 and later don't use
  // the implicit conversion. std::format has the formatter at the end of this
  // file.
  friend constexpr std::string_view format_as(CStringView s) noexcept { return s.str_; }

 private:
  const char* str_ = "";
};

// A string passed to a generated setter: a const char*, a CStringView, a
// std::string or a std::string_view. The C API needs a null-terminated string,
// so a std::string_view is copied. A StringArg lasts only for the call it is
// passed to, and can't be copied.
class StringArg {
 public:
  StringArg(const char* str) noexcept : str_(str) {}
  StringArg(CStringView str) noexcept : str_(str.c_str()) {}
  StringArg(const std::string& str) noexcept : str_(str.c_str()) {}
  StringArg(std::string_view str) : copy_(str), str_(copy_.c_str()) {}

  StringArg(const StringArg&) = delete;
  StringArg& operator=(const StringArg&) = delete;

  const char* c_str() const noexcept { return str_; }

 private:
  std::string copy_;
  const char* str_;
};

}  // namespace openfx

#ifdef __cpp_lib_format

// std::format formats a CStringView as a std::string_view, with the same
// format specifications.
namespace std {
template <>
struct formatter<openfx::CStringView, char> : formatter<string_view, char> {
  auto format(openfx::CStringView s, format_context& ctx) const {
    return formatter<string_view, char>::format(s, ctx);
  }
};
}  // namespace std
#endif

OPENFX_HIDDEN_END
