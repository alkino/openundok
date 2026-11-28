#include "transport.hpp"

Transport::Transport(const std::string& ip)
: http(ip)
{}

Result<std::vector<Result<Scalar>>> Transport::get_multiple(std::span<const ScalarId> ids) {
  return http.get_multiple(ids)
    .and_then(Parser::load)
    .and_then([&](Parser&& p) { return p.parse_multiple(ids); });
}

std::generator<Result<Notification>> Transport::notifications() {
  auto sid = http.create_session()
    .and_then(Parser::load)
    .and_then([](Parser&& p) { return p.parse_session(); });
  if (!sid) {
    co_yield std::unexpected(std::move(sid.error()));
    co_return;
  }

  struct SessionGuard {
    HTTP& http;
    ~SessionGuard() { (void)http.delete_session(); }
  } guard{http};

  for (;;) {
    auto batch = http.get_notifies(*sid)
      .and_then(Parser::load)
      .and_then([](Parser&& p) { return p.parse_notifies(); });
    if (!batch) {
      co_yield std::unexpected(std::move(batch.error()));
      co_return;
    }
    for (Notification& n: *batch) co_yield std::move(n);
  }
}

// vim: set ts=2 sw=2 sts=2 et:
