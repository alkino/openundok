#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>

#include "node.hpp"

/* This class translate the verb of the FSAPI protocol to HTTP.
 * Each function return the XML of the answer or a string containing
 * the error.
 */
class HTTP {
  public:
    HTTP(const std::string& ip);
    ~HTTP();

    Result<std::string> create_session();
    Result<std::string> get_notifies(const SessionId& sid);
    Result<std::string> delete_session();

    Result<std::string> get(ScalarId nodeId);
    Result<std::string> set(ScalarId nodeId, const std::string& value);
    Result<std::string> list_get_next(ListId nodeId, size_t length = 30, std::optional<uint32_t> start = {});
    Result<std::string> list_get(ListId nodeId, uint32_t slot);
    Result<std::string> get_multiple(std::span<const ScalarId> ids);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// vim: set ts=2 sw=2 sts=2 et:
