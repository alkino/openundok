#pragma once

#include <meta>
#include <optional>
#include <string_view>

template <typename E> requires std::is_enum_v<E>
std::optional<E> enum_from_string(std::string_view s) {
  template for (constexpr auto e: std::define_static_array(std::meta::enumerators_of(^^E))) {
    if (s == std::meta::identifier_of(e)) return [:e:];
  }
  return std::nullopt;
}

// vim: set ts=2 sw=2 sts=2 et:
