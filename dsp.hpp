#pragma once

#include <array>
#include <cstdint>

namespace dsp {

struct Biquad {
    double b0;
    double b1;
    double b2;
    double a1;
    double a2;
};

struct EqSetting {
    float frequency;
    float q;
    float boost;
};

struct Preset {
    int16_t volume_db;
    int16_t gain_db;
    int16_t phase;
    uint16_t lowpass_frequency;
    uint16_t subsonic_frequency;
    EqSetting eq[5];
};

constexpr uint16_t VOLUME_ADDRESS = 0x007;
constexpr uint16_t GAIN_ADDRESS = 0x006;
constexpr uint16_t PHASE_ADDRESS = 0x008;
constexpr uint16_t SUBSONIC_ADDRESS_1 = 0x009;
constexpr uint16_t SUBSONIC_ADDRESS_2 = 0x00e;
constexpr std::array<uint16_t, 5> EQ_ADDRESSES = {0x013, 0x018, 0x01d, 0x022, 0x027};
constexpr uint16_t LOWPASS_ADDRESS_1 = 0x02c;
constexpr uint16_t LOWPASS_ADDRESS_2 = 0x031;

Biquad parametric_eq(double frequency, double q, double boost);
Biquad linkwitz_riley_lowpass(double frequency);
Biquad butterworth_subsonic_24(double frequency, int stage);
void write_biquad(uint16_t address, const Biquad& biquad);
void write_gain_or_volume(uint16_t address, int db);
void write_phase(int phase);
void apply_preset(const Preset& preset);

} // namespace dsp
