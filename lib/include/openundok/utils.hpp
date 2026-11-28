#pragma once

#include <expected>
#include <format>
#include <string>
#include <string_view>

template <typename ...Args>
std::unexpected<std::string> fail(std::format_string<Args...> str, Args ...args) {
  return std::unexpected(std::format(str, std::forward<Args>(args)...));
}
