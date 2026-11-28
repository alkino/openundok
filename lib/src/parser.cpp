#include <charconv>
#include <format>
#include <utility>

#include <pugixml.hpp>

#include "parser.hpp"

#include "utils.hpp"

constexpr std::array<std::string_view, 4> xml_tag = {"u8", "u32", "s32", "c8_array"};

// This Pimpl should include all function and variable that link directly to pugixml.
// This way we can keep header and dependency private here.
struct Parser::Impl {
  pugi::xml_document doc;
  
  Result<pugi::xml_node> response(std::string_view node = "fsapiResponse") {
    auto response = doc.child(node);
    if (response.empty()) {
      return fail("the XML node <fsapiResponse> has not been found");
    }
    return response;
  }

  Result<void> parse_status(const pugi::xml_node& node) {
    if (auto status = node.child_value("status"); status != std::string("FS_OK")) {
      if (std::string_view(status) == "FS_NODE_DOES_NOT_EXIST") {
        return fail("this node does not exist");
      }
      return std::unexpected(status);
    }
    return {};
  }

  Result<Scalar> parse_value(NodeType type, const pugi::xml_node& node) {
    auto child = node.child("value").first_child();
    return parse_scalar(type, child);
  }

  Result<Scalar> parse_scalar(NodeType type, const pugi::xml_node& node) {
    const std::string_view name = node.name();

    const std::string_view expected = xml_tag[std::to_underlying(type)];
    if (name != expected) {
        return fail("type is invalid should be '{}' but is '{}'", expected, name);
    }

    auto wrap = [](auto x){ return Scalar{std::move(x)}; };

    auto value = node.child_value();

    switch(type) {
      case NodeType::U8: return parse_number<uint8_t>(value).transform(wrap);
      case NodeType::U32: return parse_number<uint32_t>(value).transform(wrap);
      case NodeType::S32: return parse_number<int32_t>(value).transform(wrap);
      case NodeType::C8_ARRAY: return Scalar{std::string(value)};
    }
    return fail("the type is not supported");
  }

  Result<std::pair<std::string, Scalar>> parse_field(const pugi::xml_node& field, const ListNode& node) {
    std::string name = field.attribute("name").value();

    auto it = std::ranges::find(node.fields, name, &Field::name);
    if (it == node.fields.end()) {
      return fail("the field '{}' has not been found", name); 
    }

    auto value = parse_scalar(it->type, field.first_child());
    if (!value) {
      return fail("error with field '{}': {}", name, std::move(value.error()));
    }

    return std::make_pair(std::move(name), std::move(*value));
  }

  Result<Item> parse_item(const pugi::xml_node& item, const ListNode& node) {
    uint32_t key = item.attribute("key").as_uint();
    std::unordered_map<std::string, Scalar> fields;
    for (pugi::xml_node field = item.child("field"); field; field = field.next_sibling("field")) {
      if (auto res = parse_field(field, node); res) {
        fields.insert(std::move(*res));
      } else {
        return std::unexpected(std::move(res.error()));
      }
    }
    if (fields.size() != node.fields.size()) {
      return fail("item {}: expected {} fields, got {}",
            key, node.fields.size(), fields.size());
    }
    return Item{key, std::move(fields)};
  }

  Result<List> parse_list(ListId id, const pugi::xml_node& xml) {
    const auto& node = list_nodes.at(id);
    std::vector<Item> items{};
    for (pugi::xml_node item = xml.child("item"); item; item = item.next_sibling("item")) {
      if (auto res = parse_item(item, node); res) {
        items.push_back(res.value());
      } else {
        return std::unexpected(std::move(res.error()));
      }
    }
    return items;
  }

  template <typename T>
  Result<T> parse_number(std::string_view text) {
    T v{};
    const char* last = text.data() + text.size();
    auto [ptr, ec] = std::from_chars(text.data(), last, v);
    if (ec == std::errc::result_out_of_range) {
      return fail("Value out of range: {}", text);
    }
    if (ec != std::errc{} || ptr != last) {
      return fail("Invalid value: {}", text);
    }
    return v;
  }
};

Parser::Parser(std::unique_ptr<Impl> impl)
  : impl_(std::move(impl))
{}

Parser::~Parser() = default;
Parser::Parser(Parser&&) = default;

Result<Parser> Parser::load(const std::string& body) {
  auto impl = std::make_unique<Impl>();
  pugi::xml_parse_result result = impl->doc.load_string(body.c_str());
  if (!result) {
    return fail("XML: impossible to load the answer");
  }
  return Parser(std::move(impl));
}

Result<SessionId> Parser::parse_session() {
  return impl_->response()
    .and_then([&](pugi::xml_node r) {
      return impl_->parse_status(r)
        .and_then([&]() -> Result<SessionId> {
          SessionId sid = r.child_value("sessionId");
          if (sid.empty()) return fail("no <sessionId> in the answer");
          return sid;
        });
    });
}

Result<std::vector<Notification>> Parser::parse_notifies() {
  return impl_->response()
    .and_then([&](pugi::xml_node r) -> Result<std::vector<Notification>> {
      if (std::string_view(r.child_value("status")) == "FS_TIMEOUT") {
        return std::vector<Notification>{};
      }
      return impl_->parse_status(r).transform([&] {
        std::vector<Notification> out;
        for (auto n = r.child("notify"); n; n = n.next_sibling("notify")) {
          out.push_back({n.attribute("node").value(),
                         n.child("value").first_child().child_value()});
        }
        return out;
      });
    });
}

Result<void> Parser::parse_set() {
  return impl_->response()
    .and_then([&](pugi::xml_node r) { return impl_->parse_status(r); });
}

Result<Scalar> Parser::parse_get(NodeType type) {
  return impl_->response()
    .and_then([&](pugi::xml_node r) {
      return impl_->parse_status(r)
        .and_then([&]{ return impl_->parse_value(type, r); });
    });
}

Result<List> Parser::parse_list(ListId id) {
  return impl_->response()
    .and_then([&](pugi::xml_node r) {
      return impl_->parse_status(r)
        .and_then([&]{ return impl_->parse_list(id, r); });
    });
}

Result<Page> Parser::parse_page(ListId id) {
  return impl_->response()
    .and_then([&](pugi::xml_node r) ->Result<Page> {
      // TODO: see if we can add this to parse_status directly
      if (std::string_view(r.child_value("status")) == "FS_LIST_END") {
        return Page({}, true);
      }
      return impl_->parse_status(r)
        .and_then([&] { return impl_->parse_list(id, r); })
        .transform([&](List&& items) {
          return Page{std::move(items), !r.child("listend").empty()};
      });
    });
}

Result<std::vector<Result<Scalar>>> Parser::parse_multiple(std::span<const ScalarId> ids) {
  auto r = impl_->response("fsapiGetMultipleResponse");
  if (!r) return std::unexpected(std::move(r.error()));

  std::vector<Result<Scalar>> values;
  values.reserve(ids.size());
  for (ScalarId id: ids) {
    const auto& node = scalar_nodes[id];
    auto res = r->find_child([&](const pugi::xml_node& n) {
      return std::string_view(n.name()) == "fsapiResponse" && n.child_value("node") == node.name;
    });
    if (res.empty()) {
      values.push_back(fail("'{}' missing from the response", node.name));
      continue;
    }
    values.push_back(impl_->parse_status(res)
        .and_then([&] { return impl_->parse_value(node.type, res); })
        .transform_error([&](std::string&& err) { return std::format("Error with '{}': {}", node.name, err); }));
  }
  return values;
}

// vim: set ts=2 sw=2 sts=2 et:
