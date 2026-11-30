#pragma once

#include <chrono>
#include <concepts>
#include <format>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace json {
  inline void write(std::string& out, bool b) { out += b ? "true": "false"; }

  template <typename T> requires std::integral<T> && (!std::same_as<T, bool>)
  void write(std::string& out, T v) { std::format_to(std::back_inserter(out), "{}", +v); }

  inline void write(std::string& out, std::string_view s) {
    out += '"';
    for (char c: s) {
      switch(c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        default:
                   if (static_cast<unsigned char>(c) < 0x20) std::format_to(std::back_inserter(out), "\\u{:04x}", c);
                   else out += c;
      }
    }
    out += '"';
  }

  template <typename Rep, typename Period>
  void write(std::string& out, std::chrono::duration<Rep, Period> d) { write(out, d.count()); }

  template <typename E> requires std::is_enum_v<E>
  void write(std::string& out, E value) {
    template for (constexpr auto e: std::define_static_array(std::meta::enumerators_of(^^E))) {
      if (value == [:e:]) { write(out, std::meta::identifier_of(e)); return; }
    }
    write(out, std::to_underlying(value));
  }

  template <typename T> requires std::is_aggregate_v<T>
  void write(std::string& out, const T& obj) {
    out += '{';
    bool first = true;
    template for (constexpr auto m: std::define_static_array(
          std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()))) {
      if (!first) out += ',';
      first = false;
      write(out, std::meta::identifier_of(m));
      out += ": ";
      write(out, obj.[:m:]);
    }
    out += '}';
  }

  template <typename T>
  void write(std::string& out, const std::vector<T>& obj) {
    out += '[';
    bool first = true;
    for (const auto& i: obj) {
      if (!first) out += ',';
      first = false;
      write(out, i);
    }
    out += ']';
  }

  template <typename T>
  std::string to_json(const T& value) {
    std::string out;
    write(out, value);
    return out;
  }
}

// vim: set ts=2 sw=2 sts=2 et:
