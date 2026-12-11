#include "mock_device.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <stdexcept>

#include <httplib.h>

namespace mock {

namespace {

constexpr std::array<std::string_view, 4> xml_tag = {"u8", "u32", "s32", "c8_array"};

std::string escape(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char c: s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default: out += c;
    }
  }
  return out;
}

std::string typed(NodeType type, std::string_view value) {
  auto tag = xml_tag[std::to_underlying(type)];
  return std::format("<{0}>{1}</{0}>", tag, escape(value));
}

std::string status_only(std::string_view status) {
  return std::format("<fsapiResponse><status>{}</status></fsapiResponse>", status);
}

std::string with_value(NodeType type, std::string_view value) {
  return std::format("<fsapiResponse><status>FS_OK</status><value>{}</value></fsapiResponse>", typed(type, value));
}

std::string lower(std::string_view s) {
  std::string out(s);
  std::ranges::transform(out, out.begin(), [](unsigned char c) { return std::tolower(c); });
  return out;
}

template <typename T>
bool fits(std::string_view text) {
  T v{};
  auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
  return ec == std::errc{} && ptr == text.data() + text.size();
}

bool valid_value(NodeType type, std::string_view text) {
  switch (type) {
    case NodeType::U8: return fits<uint8_t>(text);
    case NodeType::U32: return fits<uint32_t>(text);
    case NodeType::S32: return fits<int32_t>(text);
    case NodeType::C8_ARRAY: return true;
  }
  return false;
}

std::optional<ScalarId> find_scalar(std::string_view name) {
  auto it = std::ranges::find(scalar_nodes, name, &ScalarNode::name);
  if (it == scalar_nodes.end()) return std::nullopt;
  return static_cast<ScalarId>(it - scalar_nodes.begin());
}

std::optional<ListId> find_list(std::string_view name) {
  auto it = std::ranges::find(list_nodes, name, &ListNode::name);
  if (it == list_nodes.end()) return std::nullopt;
  return static_cast<ListId>(it - list_nodes.begin());
}

std::string item_xml(ListId id, const Row& row) {
  const auto& fields = list_nodes[id].fields;
  std::string out = std::format("<item key=\"{}\">", row.key);
  for (const auto& [name, value]: row.fields) {
    auto it = std::ranges::find(fields, name, &::Field::name);
    if (it == fields.end()) {
      throw std::logic_error(std::format("mock: unknown field '{}' for list '{}'", name, list_nodes[id].name));
    }
    out += std::format("<field name=\"{}\">{}</field>", name, typed(it->type, value));
  }
  out += "</item>";
  return out;
}

} // namespace

Device::Device()
  : server_(std::make_unique<httplib::Server>())
{
  using enum ScalarId;
  scalars_ = {
    {NETREMOTE_NAV_ACTION_SELECTPRESET, "0"},
    {NETREMOTE_NAV_STATE, "0"},
    {NETREMOTE_NAV_STATUS, "0"},
    {NETREMOTE_PLAY_CAPS, "271"}, // pause, stop, next, previous, seek
    {NETREMOTE_PLAY_CONTROL, "0"},
    {NETREMOTE_PLAY_INFO_ALBUM, ""},
    {NETREMOTE_PLAY_INFO_ARTIST, ""},
    {NETREMOTE_PLAY_INFO_DURATION, "0"},
    {NETREMOTE_PLAY_INFO_GRAPHICURI, "http://example.invalid/logo.png"},
    {NETREMOTE_PLAY_INFO_NAME, "Radio Swiss Jazz"},
    {NETREMOTE_PLAY_INFO_TEXT, "Miles Davis - So What"},
    {NETREMOTE_PLAY_POSITION, "0"},
    {NETREMOTE_PLAY_SHUFFLESTATUS, "0"},
    {NETREMOTE_PLAY_STATUS, "2"},
    {NETREMOTE_SYS_AUDIO_EQPRESET, "1"},
    {NETREMOTE_SYS_AUDIO_MUTE, "0"},
    {NETREMOTE_SYS_AUDIO_VOLUME, "8"},
    {NETREMOTE_SYS_CAPS_VOLUMESTEPS, "33"},
    {NETREMOTE_SYS_LANG, "0"},
    {NETREMOTE_SYS_MODE, "0"},
    {NETREMOTE_SYS_POWER, "1"},
  };

  lists_[NETREMOTE_SYS_CAPS_VALIDMODES] = {
    {0, {{"id", "IR"}, {"selectable", "1"}, {"label", "Internet radio"}, {"streamable", "1"}, {"modetype", "0"}}},
    {1, {{"id", "Spotify"}, {"selectable", "1"}, {"label", "Spotify"}, {"streamable", "1"}, {"modetype", "0"}}},
    {2, {{"id", "DAB"}, {"selectable", "1"}, {"label", "DAB"}, {"streamable", "0"}, {"modetype", "0"}}},
    {3, {{"id", "AUXIN"}, {"selectable", "0"}, {"label", "Aux in"}, {"streamable", "0"}, {"modetype", "1"}}},
  };
  lists_[NETREMOTE_SYS_CAPS_EQPRESETS] = {
    {0, {{"label", "My EQ"}}},
    {1, {{"label", "Normal"}}},
    {2, {{"label", "Flat"}}},
    {3, {{"label", "Jazz"}}},
    {4, {{"label", "Rock"}}},
  };
  lists_[NETREMOTE_SYS_CAPS_VALIDLANG] = {
    {0, {{"langlabel", "english"}}},
    {1, {{"langlabel", "french"}}},
    {2, {{"langlabel", "german"}}},
  };
  lists_[NETREMOTE_NAV_PRESETS] = {
    {0, {{"name", "Radio Swiss Jazz"}, {"type", "IR"}, {"url", ""}}},
    {1, {{"name", ""}, {"type", ""}, {"url", ""}}},
    {2, {{"name", "Couleur 3"}, {"type", "IR"}, {"url", ""}}},
  };
  lists_[NETREMOTE_NAV_LIST] = {};

  server_->Get(R"(/fsapi/(.*))", [this](const httplib::Request& req, httplib::Response& res) { handle(req, res); });

  port_ = server_->bind_to_any_port("127.0.0.1");
  if (port_ <= 0) throw std::runtime_error("mock: impossible to bind a port");
  thread_ = std::thread([this] { server_->listen_after_bind(); });
  server_->wait_until_ready();
}

Device::~Device() { stop(); }

void Device::stop() {
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  cv_.notify_all();
  server_->stop();
  if (thread_.joinable()) thread_.join();
}

std::string Device::address() const { return std::format("127.0.0.1:{}", port_); }

void Device::set_raw(ScalarId id, std::string value) {
  std::lock_guard lock(mutex_);
  scalars_[id] = std::move(value);
}

std::string Device::get_raw(ScalarId id) const {
  std::lock_guard lock(mutex_);
  return scalars_.at(id);
}

void Device::list(ListId id, std::vector<Row> rows) {
  std::ranges::sort(rows, {}, &Row::key);
  std::lock_guard lock(mutex_);
  lists_[id] = std::move(rows);
}

void Device::notify(ScalarId id, std::string value) {
  {
    std::lock_guard lock(mutex_);
    notifications_.emplace_back(lower(scalar_nodes[id].name), typed(scalar_nodes[id].type, value));
  }
  cv_.notify_all();
}

void Device::steal_session() {
  {
    std::lock_guard lock(mutex_);
    session_ = {std::to_string(next_sid_++), true};
  }
  cv_.notify_all();
}

void Device::notify_timeout(std::chrono::milliseconds t) {
  std::lock_guard lock(mutex_);
  notify_timeout_ = t;
}

void Device::fail_node(std::string_view node, std::string status) {
  std::lock_guard lock(mutex_);
  failed_nodes_.insert_or_assign(std::string(node), std::move(status));
}

void Device::http_status(std::optional<int> status) {
  std::lock_guard lock(mutex_);
  http_status_ = status;
}

void Device::raw_response(std::string prefix, std::string body) {
  std::lock_guard lock(mutex_);
  raw_responses_.emplace_back(std::move(prefix), std::move(body));
}

void Device::reset_failures() {
  std::lock_guard lock(mutex_);
  failed_nodes_.clear();
  http_status_.reset();
  raw_responses_.clear();
}

std::vector<std::string> Device::requests() const {
  std::lock_guard lock(mutex_);
  return requests_;
}

size_t Device::count(std::string_view prefix) const {
  std::lock_guard lock(mutex_);
  return std::ranges::count_if(requests_, [&](const std::string& r) { return r.starts_with(prefix); });
}

void Device::clear_requests() {
  std::lock_guard lock(mutex_);
  requests_.clear();
}

void Device::handle(const httplib::Request& req, httplib::Response& res) {
  const std::string path = req.matches[1];

  std::string log = path;
  char sep = '?';
  for (const auto& [k, v]: req.params) {
    if (k == "pin") continue;
    log += std::format("{}{}={}", sep, k, v);
    sep = '&';
  }

  std::unique_lock lock(mutex_);
  requests_.push_back(std::move(log));

  if (http_status_) {
    res.status = *http_status_;
    return;
  }

  if (req.get_param_value("pin") != pin) {
    res.status = 403;
    return;
  }

  for (const auto& [prefix, body]: raw_responses_) {
    if (path.starts_with(prefix)) {
      res.set_content(body, "text/xml");
      return;
    }
  }

  std::string_view p = path;
  auto slash = p.find('/');
  std::string_view verb = p.substr(0, slash);
  std::string_view rest = slash == std::string_view::npos ? std::string_view{} : p.substr(slash + 1);

  int status = 200;
  std::string body;
  if (verb == "GET_NOTIFIES") {
    body = do_notifies(req.get_param_value("sid"), status, lock);
  } else {
    body = dispatch(verb, rest, req, status);
  }
  res.status = status;
  if (!body.empty()) res.set_content(body, "text/xml");
}

std::string Device::dispatch(std::string_view verb, std::string_view rest, const httplib::Request& req, int& status) {
  // "<node>/<arg>" for list verbs
  auto slash = rest.rfind('/');
  std::string_view node = slash == std::string_view::npos ? rest : rest.substr(0, slash);
  std::string_view arg = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);

  if (verb == "CREATE_SESSION") {
    session_ = {std::to_string(next_sid_++), true};
    cv_.notify_all();
    return std::format("<fsapiResponse><status>FS_OK</status><sessionId>{}</sessionId></fsapiResponse>", session_.id);
  }
  if (verb == "DELETE_SESSION") {
    session_.valid = false;
    cv_.notify_all();
    return status_only("FS_OK");
  }
  if (verb == "GET") return do_get(rest);
  if (verb == "SET") return do_set(rest, req.get_param_value("value"));
  if (verb == "LIST_GET_NEXT") {
    size_t max_items = 30;
    if (req.has_param("maxItems")) max_items = std::stoul(req.get_param_value("maxItems"));
    return do_list_get_next(node, arg, max_items);
  }
  if (verb == "LIST_GET") return do_list_get(node, arg);
  if (verb == "GET_MULTIPLE") return do_get_multiple(req);

  status = 404;
  return {};
}

std::optional<std::string> Device::forced_status(std::string_view node) const {
  if (auto it = failed_nodes_.find(node); it != failed_nodes_.end()) return it->second;
  return std::nullopt;
}

bool Device::nav_enabled() const {
  return scalars_.at(NETREMOTE_NAV_STATE) == "1";
}

std::string Device::do_get(std::string_view name) {
  if (auto s = forced_status(name)) return status_only(*s);
  auto id = find_scalar(name);
  if (!id) return status_only("FS_NODE_DOES_NOT_EXIST");
  return with_value(scalar_nodes[*id].type, scalars_.at(*id));
}

std::string Device::do_set(std::string_view name, const std::string& value) {
  if (auto s = forced_status(name)) return status_only(*s);
  auto id = find_scalar(name);
  if (!id) return status_only("FS_NODE_DOES_NOT_EXIST");
  const auto& node = scalar_nodes[*id];
  if (!valid_value(node.type, value)) return status_only("FS_FAIL");

  switch (*id) {
    case NETREMOTE_NAV_STATE:
      if (value != "0" && value != "1") return status_only("FS_FAIL");
      // A real device takes some time; here the nav session is ready at once.
      scalars_[NETREMOTE_NAV_STATUS] = value;
      break;
    case NETREMOTE_NAV_ACTION_SELECTPRESET:
      if (!nav_enabled()) return status_only("FS_NODE_BLOCKED");
      break;
    case NETREMOTE_SYS_AUDIO_VOLUME: {
      auto steps = std::stoul(scalars_.at(NETREMOTE_SYS_CAPS_VOLUMESTEPS));
      if (std::stoul(value) >= steps) return status_only("FS_FAIL");
      break;
    }
    case NETREMOTE_SYS_MODE:
    case NETREMOTE_SYS_LANG:
    case NETREMOTE_SYS_AUDIO_EQPRESET: {
      ListId list = *id == NETREMOTE_SYS_MODE ? NETREMOTE_SYS_CAPS_VALIDMODES
                  : *id == NETREMOTE_SYS_LANG ? NETREMOTE_SYS_CAPS_VALIDLANG
                  : NETREMOTE_SYS_CAPS_EQPRESETS;
      auto key = std::stoul(value);
      if (std::ranges::find(lists_[list], key, &Row::key) == lists_[list].end()) return status_only("FS_FAIL");
      break;
    }
    default: break;
  }

  if (scalars_[*id] != value) {
    notifications_.emplace_back(lower(node.name), typed(node.type, value));
    cv_.notify_all();
  }
  scalars_[*id] = value;
  return status_only("FS_OK");
}

std::string Device::do_list_get_next(std::string_view name, std::string_view start, size_t max_items) {
  if (auto s = forced_status(name)) return status_only(*s);
  auto id = find_list(name);
  if (!id) return status_only("FS_NODE_DOES_NOT_EXIST");
  if ((*id == NETREMOTE_NAV_PRESETS || *id == NETREMOTE_NAV_LIST) && !nav_enabled()) {
    return status_only("FS_NODE_BLOCKED");
  }

  int64_t after = std::stoll(std::string(start));
  const auto& rows = lists_[*id];
  auto first = std::ranges::find_if(rows, [&](const Row& r) { return static_cast<int64_t>(r.key) > after; });
  if (first == rows.end()) return status_only("FS_LIST_END");

  std::string out = "<fsapiResponse><status>FS_OK</status>";
  auto it = first;
  for (size_t n = 0; it != rows.end() && n < max_items; ++it, ++n) out += item_xml(*id, *it);
  if (it == rows.end()) out += "<listend/>";
  out += "</fsapiResponse>";
  return out;
}

std::string Device::do_list_get(std::string_view name, std::string_view slot) {
  if (auto s = forced_status(name)) return status_only(*s);
  auto id = find_list(name);
  if (!id) return status_only("FS_NODE_DOES_NOT_EXIST");
  const auto& rows = lists_[*id];
  auto key = std::stoul(std::string(slot));
  auto it = std::ranges::find(rows, key, &Row::key);
  if (it == rows.end()) return status_only("FS_FAIL");
  return std::format("<fsapiResponse><status>FS_OK</status>{}</fsapiResponse>", item_xml(*id, *it));
}

std::string Device::do_get_multiple(const httplib::Request& req) {
  std::string out = "<fsapiGetMultipleResponse>";
  auto [begin, end] = req.params.equal_range("node");
  for (auto it = begin; it != end; ++it) {
    const std::string& name = it->second;
    std::optional<std::string> status = forced_status(name);
    auto id = find_scalar(name);
    if (!status && !id) status = "FS_NODE_DOES_NOT_EXIST";
    if (status) {
      out += std::format("<fsapiResponse><node>{}</node><status>{}</status></fsapiResponse>", name, *status);
    } else {
      out += std::format("<fsapiResponse><node>{}</node><value>{}</value><status>FS_OK</status></fsapiResponse>",
                         name, typed(scalar_nodes[*id].type, scalars_.at(*id)));
    }
  }
  out += "</fsapiGetMultipleResponse>";
  return out;
}

std::string Device::do_notifies(const std::string& sid, int& status, std::unique_lock<std::mutex>& lock) {
  auto lost = [&] { return !session_.valid || session_.id != sid; };
  if (lost()) { status = 404; return {}; }

  cv_.wait_for(lock, notify_timeout_, [&] { return stopping_ || lost() || !notifications_.empty(); });

  if (lost()) { status = 404; return {}; }
  if (notifications_.empty()) return status_only("FS_TIMEOUT");

  std::string out = "<fsapiResponse><status>FS_OK</status>";
  while (!notifications_.empty()) {
    auto& [node, value] = notifications_.front();
    out += std::format("<notify node=\"{}\"><value>{}</value></notify>", node, value);
    notifications_.pop_front();
  }
  out += "</fsapiResponse>";
  return out;
}

} // namespace mock

// vim: set ts=2 sw=2 sts=2 et:
