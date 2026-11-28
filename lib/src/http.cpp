#include <httplib.h>

#include "http.hpp"

#include "utils.hpp"

struct HTTP::Impl {
  httplib::Client cli;
  const std::string pin{"1234"};

  Impl(const std::string& host)
    : cli(host)
  {}

  Result<httplib::Response> send(const std::string& action, const std::vector<std::pair<std::string, std::string>>& values = {}) {
    httplib::Params final_params({{"pin", pin}});
    for (const auto& [k, v]: values) { final_params.emplace(k, v); }

    if (auto res = cli.Get(action, final_params)) return *res;
    else return fail("connection error: {}", httplib::to_string(res.error()));
  }

  Result<std::string> get(const std::string& action, const std::vector<std::pair<std::string, std::string>>& values = {}) {
    return send(action, values)
      .and_then([](httplib::Response&& res) -> Result<std::string> {
        if (res.status != 200) {
          return fail("bad status ({}): {}", res.status, httplib::status_message(res.status));
        }
        return std::move(res.body);
      });
  }
};

HTTP::HTTP(const std::string& ip)
  : impl_(std::make_unique<Impl>(ip))
{}

HTTP::~HTTP() = default;

Result<std::string> HTTP::create_session() {
  return impl_->get("/fsapi/CREATE_SESSION");
}

Result<std::string> HTTP::get_notifies(const SessionId& sid) {
  return impl_->send("/fsapi/GET_NOTIFIES", {{"sid", sid}})
    .and_then([](httplib::Response&& res) -> Result<std::string> {
      if (res.status == 404) return fail("session lost: another client opened a session");
      if (res.status != 200) return fail("bad status ({})", res.status);
      return std::move(res.body);
    });
}

Result<std::string> HTTP::delete_session() {
  return impl_->get("/fsapi/DELETE_SESSION");
}

Result<std::string> HTTP::get(ScalarId nodeId) {
  const auto& node = scalar_nodes[nodeId];
  return impl_->get(std::format("/fsapi/GET/{}", node.name));
}

Result<std::string> HTTP::set(ScalarId nodeId, const std::string& value) {
  const auto& node = scalar_nodes[nodeId];
  return impl_->get(std::format("/fsapi/SET/{}", node.name), {{"value", value}});
}

Result<std::string> HTTP::list_get_next(ListId nodeId, size_t length, std::optional<uint32_t> start) {
  const auto& node = list_nodes[nodeId];
  return impl_->get(std::format("/fsapi/LIST_GET_NEXT/{}/{}", node.name, start ? std::format("{}", *start) : std::string("-1")), {{"maxItems", std::format("{}", length)}});
}

Result<std::string> HTTP::list_get(ListId nodeId, uint32_t slot) {
  const auto& node = list_nodes[nodeId];
  return impl_->get(std::format("/fsapi/LIST_GET/{}/{}", node.name, slot));
}

Result<std::string> HTTP::get_multiple(std::span<const ScalarId> ids) {
  std::vector<std::pair<std::string, std::string>> params{};
  for (auto id: ids) {
    const auto& node = scalar_nodes[id];
    params.emplace_back(std::make_pair("node", node.name));
  }
  return impl_->get("/fsapi/GET_MULTIPLE", params);
  
}

// vim: set ts=2 sw=2 sts=2 et:
