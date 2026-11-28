#pragma once

#include <chrono>
#include <string>
#include <thread>
#include <utility>

#include "transport.hpp"
#include "node.hpp"

struct EqPreset { uint32_t slot; std::string label; };
struct Preset { uint32_t slot; std::string name, type, url; };
struct Mode { uint32_t slot; std::string id, label; uint8_t modetype; bool streamable, selectable; };
struct Lang { uint32_t slot; std::string label; };
struct NowPlaying {
  std::string name, artist, album, text;
  std::chrono::milliseconds duration, position;
};

class Client {
  public:
    explicit Client(const std::string& ip)
      : transport(ip)
    {}

    Result<bool> power();
    Result<void> power(bool on);

    Result<uint8_t> volume();
    Result<void> volume(uint8_t value);
    Result<uint8_t> volume_max();
    Result<bool> muted();
    Result<void> mute(bool value);

    Result<std::vector<Preset>> presets();
    Result<void> play_preset(uint32_t value);

    Result<std::vector<EqPreset>> eq_presets();
    Result<uint8_t> eq_preset();
    Result<void> eq_preset(uint32_t slot);
    Result<EqPreset> current_eq_preset();

    Result<std::vector<Mode>> modes();
    Result<uint32_t> mode();
    Result<void> mode(uint32_t);
    Result<Mode> current_mode();

    Result<std::vector<Lang>> langs();
    Result<uint32_t> lang();
    Result<void> lang(uint32_t);
    Result<Lang> current_lang();

    Result<NowPlaying> now_playing();

    std::generator<Result<Notification>> notifications();

  private:
    Transport transport;

    template <typename T>
    Result<std::vector<T>> all();

    template <typename T>
    Result<T> current();

    // TODO: change this uint32_t to something more dynamic because some slots are u8
    template <typename T>
    Result<void> select(uint32_t slot);
};

// vim: set ts=2 sw=2 sts=2 et:
