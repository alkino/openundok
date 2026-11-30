#include <format>
#include <mutex>
#include <print>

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
    uint32_t slot{};
    const auto s = req.get_param_value("slot");
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), slot);
    if (s.empty() || ec != std::errc{} || ptr != s.data() + s.size()) {
      res.status = 400;
      res.set_content(json::to_json(Error{"invalid slot"}), "application/json");
      return;
    }
    std::scoped_lock lock(mutex);
    reply(res, client.mode(slot).and_then([&] { return client.current_mode(); }));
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
    uint32_t ms{};
    const auto s = req.get_param_value("ms");
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), ms);
    if (s.empty() || ec != std::errc{} || ptr != s.data() + s.size()) {
      res.status = 400;
      res.set_content(json::to_json(Error{"invalid ms"}), "application/json");
      return;
    }
    std::scoped_lock lock(mutex);
    reply(res, client.seek(std::chrono::milliseconds(ms)));
  });

  server.Get("/api/volume", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.volume_state());
  });

  server.Post("/api/volume", [&](const httplib::Request& req, httplib::Response& res) {
    uint8_t level{};
    const auto s = req.get_param_value("level");
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), level);
    if (s.empty() || ec != std::errc{} || ptr != s.data() + s.size()) {
      res.status = 400;
      res.set_content(json::to_json(Error{"invalid level"}), "application/json");
      return;
    }
    std::scoped_lock lock(mutex);
    reply(res, client.volume(level).and_then([&] { return client.volume_state(); }));
  });

  server.Post("/api/mute", [&](const httplib::Request&, httplib::Response& res) {
    std::scoped_lock lock(mutex);
    reply(res, client.muted()
      .and_then([&](bool m) { return client.mute(!m); })
      .and_then([&] { return client.volume_state(); }));
  });

  if (!server.set_mount_point("/", static_dir)) {
    std::println(stderr, "error: directory '{}' not found", static_dir);
    return 1;
  }

  std::println("Listening on http://0.0.0.0:{}", port);
  server.listen("0.0.0.0", port);
}

// vim: set ts=2 sw=2 sts=2 et:
