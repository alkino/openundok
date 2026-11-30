#include <format>
#include <mutex>
#include <print>
#include <thread>

#include <httplib.h>
#include <CLI/CLI.hpp>

#include <openundok/client.hpp>
#include "enum.hpp"
#include "json.hpp"

template <typename T>
void reply(httplib::Response& res, const Result<T>& r) {
  if (!r) {
    res.status = 502;
    res.set_content(json::to_json(Error{r.error()}), "application/json");
    return;
  }
  if constexpr (std::is_void_v<T>) res.status = 204;
  else res.set_content(json::to_json(*r), "application/json");
}

template <std::unsigned_integral T>
std::optional<T> param(const httplib::Request& req, httplib::Response& res, std::string_view param, std::string_view error)
{
  T v{};
  const auto s = req.get_param_value(param.data());
  auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || ec != std::errc{} || ptr != s.data() + s.size()) {
    res.status = 400;
    res.set_content(json::to_json(Error{std::string(error)}), "application/json");
    return std::nullopt;
  }
  return v;
}

class Hub {
  public:
    void publish(std::string event) {
      {
        std::scoped_lock lock(mutex_);
        last_ = std::move(event);
        ++seq_;
      }
      cv_.notify_all();
    }

    uint64_t seq() {
      std::scoped_lock lock(mutex_);
      return seq_;
    }

    std::optional<std::string> wait(uint64_t& seen, std::chrono::seconds timeout) {
      std::unique_lock lock(mutex_);
      if (!cv_.wait_for(lock, timeout, [&] { return seq_ != seen; })) return std::nullopt;
      seen = seq_;
      return last_;
    }

  private:
    std::mutex mutex_;
    std::condition_variable cv_;
    uint64_t seq_ = 0;
    std::string last_;
};

int main(int argc, char** argv) {
  CLI::App app{"Web interface for Frontier Silicon / UNDOK devices"};
  std::string host;
  int port = 8080;
  app.add_option("--host", host, "Device IP")->required();
  app.add_option("--port", port, "Listening port");
  std::string static_dir = "web/static";
  app.add_option("--static", static_dir, "Directory of the web page");
  CLI11_PARSE(app, argc, argv);

  Client client(host);
  httplib::Server server;
  Hub hub;

  std::mutex mutex;

  server.Get("/api/power", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.power());
  });

  server.Post("/api/power", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.power().and_then([&](bool on) {
      return client.power(!on).transform([on] { return !on; });
    }));
  });

  server.Get("/api/now_playing", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.now_playing());
  });

  server.Get("/api/modes", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.modes());
  });

  server.Get("/api/mode", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.current_mode());
  });

  server.Post("/api/mode", [&](const httplib::Request& req, httplib::Response& res) {
    auto slot = param<uint32_t>(req, res, "slot", "invalid slot");
    if (!slot) return;
    std::scoped_lock lock(mutex);
    reply(res, client.mode(*slot).and_then([&] { return client.current_mode(); }));
  });

  server.Post("/api/control", [&](const httplib::Request& req, httplib::Response& res) {
    auto action = enum_from_string<PlayControl>(req.get_param_value("action"));
    if (!action) {
      res.status = 400;
      res.set_content(json::to_json(Error{"unknown action"}), "application/json");
      return;
    }
    std::scoped_lock lock(mutex);
    reply(res, client.control(*action));
  });

  server.Post("/api/seek", [&](const httplib::Request& req, httplib::Response& res) {
    auto ms = param<uint32_t>(req, res, "ms", "invalid ms");
    if (!ms) return;
    std::scoped_lock lock(mutex);
    reply(res, client.seek(std::chrono::milliseconds(*ms)));
  });

  server.Get("/api/volume", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.volume_state());
  });

  server.Post("/api/volume", [&](const httplib::Request& req, httplib::Response& res) {
    auto level = param<uint8_t>(req, res, "level", "invalid level");
    std::scoped_lock lock(mutex);
    reply(res, client.volume(*level).and_then([&] { return client.volume_state(); }));
  });

  server.Post("/api/mute", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.muted()
      .and_then([&](bool m) { return client.mute(!m); })
      .and_then([&] { return client.volume_state(); }));
  });

  server.Get("/api/presets", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.presets());
  });

  server.Post("/api/preset", [&](const httplib::Request& req, httplib::Response& res) {
    auto slot = param<uint32_t>(req, res, "slot", "invalid slot");
    if (!slot) return;
    std::scoped_lock lock(mutex);
    reply(res, client.play_preset(*slot));
  });

  server.Get("/api/events", [&](const httplib::Request& req, httplib::Response& res) {
    using namespace std::chrono_literals;
    res.set_header("Cache-Control", "no-cache");
    res.set_chunked_content_provider("text/event-stream",
      [&hub, seen = hub.seq()](size_t, httplib::DataSink& sink) mutable {
        auto event = hub.wait(seen, 15s);
        auto msg = event ? std::format("data: {}\n\n", *event): std::string(": ping\n\n");
        return sink.write(msg.data(), msg.size());
    });
  });

  if (!server.set_mount_point("/", static_dir)) {
    std::println(stderr, "error: directory '{}' not found", static_dir);
    return 1;
  }

  Client watcher(host);

  std::jthread watch_thread([&] {
    using namespace std::chrono_literals;
    for (;;) {
      for (auto&& r: watcher.notifications()) {
        if (!r) { std::println(stderr, "watch: {}", r.error()); break; }
        hub.publish(json::to_json(*r));
      }
      std::this_thread::sleep_for(30s);
      }
  });

  std::jthread poll_thread([&] {
    using namespace std::chrono_literals;
    std::optional<Volume> last;
    for (;;) {
      std::this_thread::sleep_for(2s);
      auto v = [&] { std::scoped_lock lock(mutex); return client.volume_state(); }();
      if (!v) continue;
      if (last && *last != *v) hub.publish(R"({"node":"openweb.volume"})");
      last = *v;
    }
  });

  std::println("Listening on http://0.0.0.0:{}", port);
  server.listen("0.0.0.0", port);
}

// vim: set ts=2 sw=2 sts=2 et:
