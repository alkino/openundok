#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <openundok/transport.hpp>

#include "mock_device.hpp"

using Catch::Matchers::ContainsSubstring;

namespace {
  std::vector<mock::Row> eq_rows(uint32_t n) {
    std::vector<mock::Row> rows;
    for (uint32_t i = 0; i < n; ++i) rows.push_back({i, {{"label", std::format("EQ {}", i)}}});
    return rows;
  }
}

TEST_CASE("lists are fetched page by page", "[transport]") {
  mock::Device device;
  Transport transport(device.address());

  auto collect = [&](size_t page_size) {
    std::vector<uint32_t> keys;
    for (auto&& item: transport.list<NETREMOTE_SYS_CAPS_EQPRESETS>(page_size)) {
      REQUIRE(item);
      keys.push_back(item->key);
    }
    return keys;
  };

  SECTION("several pages") {
    device.list(NETREMOTE_SYS_CAPS_EQPRESETS, eq_rows(70));
    device.clear_requests();
    auto keys = collect(30);
    REQUIRE(keys.size() == 70);
    CHECK(keys.front() == 0);
    CHECK(keys.back() == 69);
    CHECK(device.requests() == std::vector<std::string>{
      "LIST_GET_NEXT/netRemote.sys.caps.eqPresets/-1?maxItems=30",
      "LIST_GET_NEXT/netRemote.sys.caps.eqPresets/29?maxItems=30",
      "LIST_GET_NEXT/netRemote.sys.caps.eqPresets/59?maxItems=30",
    });
  }

  SECTION("exact multiple of the page size") {
    device.list(NETREMOTE_SYS_CAPS_EQPRESETS, eq_rows(60));
    device.clear_requests();
    CHECK(collect(30).size() == 60);
    CHECK(device.count("LIST_GET_NEXT") == 2);
  }

  SECTION("keys with holes") {
    device.list(NETREMOTE_SYS_CAPS_EQPRESETS, {{3, {{"label", "a"}}}, {10, {{"label", "b"}}}, {11, {{"label", "c"}}}});
    CHECK(collect(2) == std::vector<uint32_t>{3, 10, 11});
  }

  SECTION("empty list") {
    device.list(NETREMOTE_SYS_CAPS_EQPRESETS, {});
    CHECK(collect(30).empty());
  }

  SECTION("an error stops the iteration") {
    device.list(NETREMOTE_SYS_CAPS_EQPRESETS, eq_rows(70));
    device.raw_response("LIST_GET_NEXT/netRemote.sys.caps.eqPresets/29", "<fsapiResponse><status>FS_FAIL</status></fsapiResponse>");
    std::vector<Result<Item>> items;
    for (auto&& item: transport.list<NETREMOTE_SYS_CAPS_EQPRESETS>(30)) items.push_back(std::move(item));
    REQUIRE(items.size() == 31);
    REQUIRE_FALSE(items.back());
    CHECK_THAT(items.back().error(), ContainsSubstring("FS_FAIL"));
  }
}

TEST_CASE("errors are reported with the node name", "[transport]") {
  mock::Device device;
  Transport transport(device.address());

  SECTION("FSAPI status") {
    device.fail_node("netRemote.sys.power", "FS_NODE_BLOCKED");
    auto r = transport.get<NETREMOTE_SYS_POWER>();
    REQUIRE_FALSE(r);
    CHECK(r.error() == "Error with 'netRemote.sys.power': FS_NODE_BLOCKED");
  }

  SECTION("node not supported by this device") {
    device.fail_node("netRemote.play.info.album", "FS_NODE_DOES_NOT_EXIST");
    auto r = transport.get<NETREMOTE_PLAY_INFO_ALBUM>();
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("this node does not exist"));
  }

  SECTION("HTTP error") {
    device.http_status(500);
    auto r = transport.get<NETREMOTE_SYS_POWER>();
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("bad status (500)"));
  }

  SECTION("wrong PIN is an HTTP 403") {
    device.http_status(403);
    auto r = transport.set<NETREMOTE_SYS_POWER>(1);
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("403"));
  }

  SECTION("malformed XML") {
    device.raw_response("GET/netRemote.sys.power", "<fsapiResponse><status>FS_OK");
    auto r = transport.get<NETREMOTE_SYS_POWER>();
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("XML"));
  }

  SECTION("unexpected type") {
    device.raw_response("GET/netRemote.sys.power",
        "<fsapiResponse><status>FS_OK</status><value><u32>1</u32></value></fsapiResponse>");
    auto r = transport.get<NETREMOTE_SYS_POWER>();
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("should be 'u8' but is 'u32'"));
  }

  SECTION("value out of range") {
    device.set_raw(NETREMOTE_SYS_AUDIO_VOLUME, "300");
    auto r = transport.get<NETREMOTE_SYS_AUDIO_VOLUME>();
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("out of range"));
  }

  SECTION("list item with a missing field") {
    device.raw_response("LIST_GET_NEXT/netRemote.sys.caps.validModes",
        "<fsapiResponse><status>FS_OK</status>"
        "<item key=\"0\"><field name=\"id\"><c8_array>IR</c8_array></field></item>"
        "<listend/></fsapiResponse>");
    auto gen = transport.list<NETREMOTE_SYS_CAPS_VALIDMODES>();
    auto it = gen.begin();
    Result<Item> first = *it;
    REQUIRE_FALSE(first);
    CHECK_THAT(first.error(), ContainsSubstring("expected 5 fields, got 1"));
  }

  SECTION("device unreachable") {
    device.stop();
    auto r = transport.get<NETREMOTE_SYS_POWER>();
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("connection error"));
  }
}

TEST_CASE("get_multiple keeps per-node results", "[transport]") {
  mock::Device device;
  Transport transport(device.address());

  device.fail_node("netRemote.sys.audio.mute", "FS_NODE_DOES_NOT_EXIST");
  auto r = transport.get_multiple<NETREMOTE_SYS_POWER, NETREMOTE_SYS_AUDIO_MUTE, NETREMOTE_PLAY_INFO_NAME>();
  REQUIRE(r);
  auto& [power, mute, name] = *r;
  CHECK(power == 1);
  REQUIRE_FALSE(mute);
  CHECK_THAT(mute.error(), ContainsSubstring("netRemote.sys.audio.mute"));
  CHECK(name == "Radio Swiss Jazz");
  CHECK(device.requests() == std::vector<std::string>{
    "GET_MULTIPLE?node=netRemote.sys.power&node=netRemote.sys.audio.mute&node=netRemote.play.info.name",
  });
}

// vim: set ts=2 sw=2 sts=2 et:
