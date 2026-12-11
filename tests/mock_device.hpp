#pragma once

#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <openundok/node.hpp>

namespace httplib { class Server; struct Request; struct Response; }

namespace mock {

// One row of a list, fields given by name as their textual value. The XML
// type of each field is taken from `list_nodes`, like a real device would.
struct Row {
  uint32_t key;
  std::vector<std::pair<std::string, std::string>> fields;
};

/* A fake Frontier Silicon device speaking FSAPI over HTTP.
 *
 * It listens on 127.0.0.1 on a random port and keeps a state (scalars and
 * lists) that tests can read and change. It also records every request and
 * can inject failures (FSAPI status, HTTP status, raw bodies).
 */
class Device {
  public:
    static constexpr std::string_view pin = "1234";

    Device();
    ~Device();
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    // Address to give to `Client` or `Transport`, like "127.0.0.1:41234".
    std::string address() const;
    // Stops the server: the device becomes unreachable.
    void stop();

    // ---- state ----
    template <ScalarId id>
    void set(const node_t<id>& v) { set_raw(id, std::format("{}", v)); }

    template <ScalarId id>
    node_t<id> get() const {
      auto text = get_raw(id);
      if constexpr (std::is_same_v<node_t<id>, std::string>) {
        return text;
      } else {
        node_t<id> v{};
        std::from_chars(text.data(), text.data() + text.size(), v);
        return v;
      }
    }

    void set_raw(ScalarId id, std::string value);
    std::string get_raw(ScalarId id) const;

    void list(ListId id, std::vector<Row> rows);

    // Queues a notification, as if the value changed on the device.
    // `node` is lowercased like real devices do.
    void notify(ScalarId id, std::string value);

    // Simulates another application (e.g. UNDOK on a phone) opening a
    // session: the current session id becomes invalid.
    void steal_session();

    // How long GET_NOTIFIES waits before answering FS_TIMEOUT.
    void notify_timeout(std::chrono::milliseconds t);

    // ---- failure injection ----
    // Every request touching `node` answers with this FSAPI status
    // (e.g. "FS_FAIL", "FS_NODE_DOES_NOT_EXIST", "FS_NODE_BLOCKED").
    void fail_node(std::string_view node, std::string status);
    // Every request answers with this HTTP status and an empty body.
    void http_status(std::optional<int> status);
    // Requests whose path (after /fsapi/) starts with `prefix` answer `body`.
    void raw_response(std::string prefix, std::string body);
    void reset_failures();

    // ---- inspection ----
    // Each request as "VERB/node/args?param=value&..." (pin excluded),
    // e.g. "SET/netRemote.sys.audio.volume?value=12".
    std::vector<std::string> requests() const;
    size_t count(std::string_view prefix) const;
    void clear_requests();

  private:
    struct Session { std::string id; bool valid = false; };

    void handle(const httplib::Request& req, httplib::Response& res);
    std::string dispatch(std::string_view verb, std::string_view rest, const httplib::Request& req, int& status);

    std::string do_get(std::string_view node);
    std::string do_set(std::string_view node, const std::string& value);
    std::string do_list_get_next(std::string_view node, std::string_view start, size_t max_items);
    std::string do_list_get(std::string_view node, std::string_view slot);
    std::string do_get_multiple(const httplib::Request& req);
    std::string do_notifies(const std::string& sid, int& status, std::unique_lock<std::mutex>& lock);

    std::optional<std::string> forced_status(std::string_view node) const;
    bool nav_enabled() const;

    std::unique_ptr<httplib::Server> server_;
    std::thread thread_;
    int port_ = 0;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;

    std::map<ScalarId, std::string> scalars_;
    std::map<ListId, std::vector<Row>> lists_;

    Session session_;
    uint32_t next_sid_ = 1000;
    std::deque<std::pair<std::string, std::string>> notifications_;
    std::chrono::milliseconds notify_timeout_{50};

    std::map<std::string, std::string, std::less<>> failed_nodes_;
    std::optional<int> http_status_;
    std::vector<std::pair<std::string, std::string>> raw_responses_;

    std::vector<std::string> requests_;
};

} // namespace mock

// vim: set ts=2 sw=2 sts=2 et:
