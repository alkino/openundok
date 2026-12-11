#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <openundok/client.hpp>

#include "mock_device.hpp"

using Catch::Matchers::ContainsSubstring;
using namespace std::chrono_literals;

TEST_CASE("power", "[client]") {
  mock::Device device;
  Client client(device.address());

  auto on = client.power();
  REQUIRE(on);
  CHECK(*on);

  REQUIRE(client.power(false));
  CHECK(device.get<NETREMOTE_SYS_POWER>() == 0);
  CHECK(device.count("SET/netRemote.sys.power?value=0") == 1);

  auto off = client.power();
  REQUIRE(off);
  CHECK_FALSE(*off);
}

TEST_CASE("volume", "[client]") {
  mock::Device device;
  Client client(device.address());

  SECTION("read") {
    device.set<NETREMOTE_SYS_AUDIO_VOLUME>(12);
    auto v = client.volume();
    REQUIRE(v);
    CHECK(*v == 12);
  }

  SECTION("write is sent as a number, not as a char") {
    REQUIRE(client.volume(20));
    CHECK(device.count("SET/netRemote.sys.audio.volume?value=20") == 1);
    CHECK(device.get<NETREMOTE_SYS_AUDIO_VOLUME>() == 20);
  }

  SECTION("max is volumeSteps - 1") {
    device.set<NETREMOTE_SYS_CAPS_VOLUMESTEPS>(33);
    CHECK(client.volume_max() == 32);
    device.set<NETREMOTE_SYS_CAPS_VOLUMESTEPS>(0);
    CHECK(client.volume_max() == 0);
  }

  SECTION("out of range is refused by the device") {
    auto r = client.volume(33);
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("netRemote.sys.audio.volume"));
    CHECK_THAT(r.error(), ContainsSubstring("FS_FAIL"));
  }

  SECTION("mute") {
    REQUIRE(client.mute(true));
    CHECK(device.get<NETREMOTE_SYS_AUDIO_MUTE>() == 1);
    CHECK(client.muted() == true);
  }

  SECTION("state in one GET_MULTIPLE request") {
    device.set<NETREMOTE_SYS_AUDIO_VOLUME>(5);
    device.set<NETREMOTE_SYS_AUDIO_MUTE>(1);
    device.set<NETREMOTE_SYS_CAPS_VOLUMESTEPS>(21);
    device.clear_requests();

    auto s = client.volume_state();
    REQUIRE(s);
    CHECK(*s == Volume{.level = 5, .max = 20, .muted = true});
    CHECK(device.requests().size() == 1);
    CHECK(device.count("GET_MULTIPLE") == 1);
  }

  SECTION("state fails if one node fails") {
    device.fail_node("netRemote.sys.audio.mute", "FS_NODE_BLOCKED");
    auto s = client.volume_state();
    REQUIRE_FALSE(s);
    CHECK_THAT(s.error(), ContainsSubstring("netRemote.sys.audio.mute"));
    CHECK_THAT(s.error(), ContainsSubstring("FS_NODE_BLOCKED"));
  }
}

TEST_CASE("modes", "[client]") {
  mock::Device device;
  Client client(device.address());

  auto modes = client.modes();
  REQUIRE(modes);
  REQUIRE(modes->size() == 4);
  CHECK(modes->at(0).id == "IR");
  CHECK(modes->at(0).label == "Internet radio");
  CHECK(modes->at(0).streamable);
  CHECK(modes->at(3).id == "AUXIN");
  CHECK_FALSE(modes->at(3).selectable);
  CHECK(modes->at(3).modetype == 1);

  REQUIRE(client.mode(2));
  CHECK(device.get<NETREMOTE_SYS_MODE>() == 2);

  auto current = client.current_mode();
  REQUIRE(current);
  CHECK(current->slot == 2);
  CHECK(current->label == "DAB");
  CHECK(device.count("LIST_GET/netRemote.sys.caps.validModes/2") == 1);

  auto bad = client.mode(42);
  REQUIRE_FALSE(bad);
  CHECK_THAT(bad.error(), ContainsSubstring("netRemote.sys.mode"));
}

TEST_CASE("equalizer and languages", "[client]") {
  mock::Device device;
  Client client(device.address());

  auto eqs = client.eq_presets();
  REQUIRE(eqs);
  REQUIRE(eqs->size() == 5);
  CHECK(eqs->at(3).label == "Jazz");

  REQUIRE(client.eq_preset(3));
  CHECK(client.eq_preset() == 3);
  auto eq = client.current_eq_preset();
  REQUIRE(eq);
  CHECK(eq->label == "Jazz");

  auto langs = client.langs();
  REQUIRE(langs);
  REQUIRE(langs->size() == 3);
  REQUIRE(client.lang(1));
  auto lang = client.current_lang();
  REQUIRE(lang);
  CHECK(lang->label == "french");
}

TEST_CASE("special characters survive the XML round trip", "[client]") {
  mock::Device device;
  Client client(device.address());

  device.list(NETREMOTE_SYS_CAPS_EQPRESETS, {
    {0, {{"label", "Rock & Roll <live>"}}},
    {1, {{"label", "Café \"Jazz\""}}},
  });
  auto eqs = client.eq_presets();
  REQUIRE(eqs);
  CHECK(eqs->at(0).label == "Rock & Roll <live>");
  CHECK(eqs->at(1).label == "Café \"Jazz\"");
}

TEST_CASE("presets use a nav session", "[client]") {
  mock::Device device;
  Client client(device.address());

  auto presets = client.presets();
  REQUIRE(presets);

  SECTION("empty slots are skipped") {
    REQUIRE(presets->size() == 2);
    CHECK(presets->at(0).slot == 0);
    CHECK(presets->at(0).name == "Radio Swiss Jazz");
    CHECK(presets->at(1).slot == 2);
    CHECK(presets->at(1).name == "Couleur 3");
  }

  SECTION("the nav session is opened then closed") {
    auto reqs = device.requests();
    REQUIRE_FALSE(reqs.empty());
    CHECK(reqs.front() == "SET/netRemote.nav.state?value=1");
    CHECK(reqs.back() == "SET/netRemote.nav.state?value=0");
    CHECK(device.get<NETREMOTE_NAV_STATE>() == 0);
  }
}

TEST_CASE("play a preset", "[client]") {
  mock::Device device;
  Client client(device.address());

  REQUIRE(client.play_preset(2));
  CHECK(device.get<NETREMOTE_NAV_ACTION_SELECTPRESET>() == 2);
  CHECK(device.get<NETREMOTE_NAV_STATE>() == 0);

  SECTION("nav session refused") {
    device.fail_node("netRemote.nav.state", "FS_NODE_BLOCKED");
    auto r = client.play_preset(0);
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error(), ContainsSubstring("Impossible to lock a nav session"));
  }
}

TEST_CASE("now playing", "[client]") {
  mock::Device device;
  Client client(device.address());

  device.set<NETREMOTE_PLAY_INFO_ARTIST>("Miles Davis");
  device.set<NETREMOTE_PLAY_INFO_ALBUM>("Kind of Blue");
  device.set<NETREMOTE_PLAY_INFO_DURATION>(562000);
  device.set<NETREMOTE_PLAY_POSITION>(12000);
  device.set<NETREMOTE_PLAY_STATUS>(3);
  device.set<NETREMOTE_PLAY_CAPS>((1u << 0) | (1u << 6) | (1u << 8) | (1u << 11));

  auto np = client.now_playing();
  REQUIRE(np);
  CHECK(np->name == "Radio Swiss Jazz");
  CHECK(np->artist == "Miles Davis");
  CHECK(np->album == "Kind of Blue");
  CHECK(np->duration == 562000ms);
  CHECK(np->position == 12000ms);
  CHECK(np->status == PlayStatus::paused);
  CHECK(np->caps.pause);
  CHECK_FALSE(np->caps.stop);
  CHECK(np->caps.shuffle);
  CHECK(np->caps.seek);
  CHECK(np->caps.add_preset);

  SECTION("missing nodes fall back to defaults") {
    device.fail_node("netRemote.play.info.album", "FS_NODE_DOES_NOT_EXIST");
    device.fail_node("netRemote.play.position", "FS_NODE_BLOCKED");
    auto partial = client.now_playing();
    REQUIRE(partial);
    CHECK(partial->album.empty());
    CHECK(partial->position == 0ms);
    CHECK(partial->artist == "Miles Davis");
  }
}

TEST_CASE("playback control", "[client]") {
  mock::Device device;
  Client client(device.address());

  REQUIRE(client.control(PlayControl::next));
  CHECK(device.count("SET/netRemote.play.control?value=3") == 1);

  REQUIRE(client.seek(90s));
  CHECK(device.get<NETREMOTE_PLAY_POSITION>() == 90000);
}

TEST_CASE("notifications", "[client]") {
  mock::Device device;
  Client client(device.address());

  SECTION("changes are received then the session is deleted") {
    device.notify(NETREMOTE_SYS_AUDIO_VOLUME, "14");
    device.notify(NETREMOTE_PLAY_INFO_TEXT, "Chet Baker");

    std::vector<Notification> received;
    {
      auto gen = client.notifications();
      for (auto&& n: gen) {
        REQUIRE(n);
        received.push_back(*n);
        if (received.size() == 2) break;
      }
    }
    REQUIRE(received.size() == 2);
    CHECK(received[0].node == "netremote.sys.audio.volume");
    CHECK(received[0].value == "14");
    CHECK(received[1].value == "Chet Baker");
    CHECK(device.count("CREATE_SESSION") == 1);
    CHECK(device.count("DELETE_SESSION") == 1);
  }

  SECTION("timeouts are invisible to the caller") {
    device.notify_timeout(5ms);
    std::jthread later([&] {
      std::this_thread::sleep_for(50ms);
      device.notify(NETREMOTE_SYS_POWER, "0");
    });
    for (auto&& n: client.notifications()) {
      REQUIRE(n);
      CHECK(n->node == "netremote.sys.power");
      break;
    }
    CHECK(device.count("GET_NOTIFIES") > 1);
  }

  SECTION("another client steals the session") {
    device.notify(NETREMOTE_SYS_POWER, "0");
    int i = 0;
    std::optional<std::string> error;
    for (auto&& n: client.notifications()) {
      if (i++ == 0) {
        REQUIRE(n);
        device.steal_session();
        continue;
      }
      REQUIRE_FALSE(n);
      error = n.error();
      break;
    }
    REQUIRE(error);
    CHECK_THAT(*error, ContainsSubstring("session lost"));
  }
}

// vim: set ts=2 sw=2 sts=2 et:
