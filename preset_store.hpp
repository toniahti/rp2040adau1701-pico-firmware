#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dsp.hpp"

class PresetStore {
public:
    static constexpr size_t PRESET_COUNT = 5;

    std::array<dsp::Preset, PRESET_COUNT> presets{};
    uint8_t current_preset = 0;

    void initialize_defaults();
    bool load();
    void save();

private:
    uint8_t active_slot_ = 0;
    uint32_t sequence_ = 0;
    bool loaded_ = false;
};
