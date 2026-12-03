#include "dsp.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstddef>
#include <cstdint>

#include "hardware/i2c.h"
#include "pico/stdlib.h"

namespace dsp {
namespace {

constexpr uint8_t ADAU_I2C_ADDRESS = 0x34;
constexpr uint16_t DATA_REGISTER = 0x0810;
constexpr uint16_t ADDRESS_REGISTER = 0x0815;
constexpr int SAMPLE_RATE = 48000;
constexpr double PI = 3.14159265358979323846;

void adau_write(const uint8_t* data, size_t length) {
    const int result = i2c_write_blocking(i2c0, ADAU_I2C_ADDRESS, data, length, false);
    if (result != static_cast<int>(length)) {
        printf("ADAU1701 I2C transfer failed: %d\n", result);
        panic("ADAU1701 I2C transfer failed");
    }
}

std::array<uint8_t, 4> fixed_point_bytes(double value) {
    constexpr int64_t scale = 1LL << 23;
    constexpr uint32_t mask = 0x0fffffff;
    const int64_t scaled = static_cast<int64_t>(std::llround(value * scale));
    const uint32_t encoded = static_cast<uint32_t>(scaled) & mask;
    return {
        static_cast<uint8_t>(encoded >> 24),
        static_cast<uint8_t>(encoded >> 16),
        static_cast<uint8_t>(encoded >> 8),
        static_cast<uint8_t>(encoded)
    };
}

std::array<std::array<uint8_t, 4>, 5> coefficient_bytes(const Biquad& biquad) {
    return {
        fixed_point_bytes(biquad.b0),
        fixed_point_bytes(biquad.b1),
        fixed_point_bytes(biquad.b2),
        fixed_point_bytes(-biquad.a1),
        fixed_point_bytes(-biquad.a2)
    };
}

std::array<uint8_t, 4> volume_bytes(int attenuation_db) {
    const double magnitude = std::pow(10.0, attenuation_db / 20.0);
    const uint32_t encoded = static_cast<uint32_t>(std::pow(2.0, 23.0) * magnitude);
    return {
        static_cast<uint8_t>(encoded >> 24),
        static_cast<uint8_t>(encoded >> 16),
        static_cast<uint8_t>(encoded >> 8),
        static_cast<uint8_t>(encoded)
    };
}

void write_safeload(uint16_t target_address, const std::array<uint8_t, 4>& data, uint8_t index) {
    const uint16_t data_register = static_cast<uint16_t>(DATA_REGISTER + index);
    const uint8_t data_packet[] = {
        static_cast<uint8_t>(data_register >> 8),
        static_cast<uint8_t>(data_register),
        0x00, data[0], data[1], data[2], data[3]
    };
    const uint16_t address_register = static_cast<uint16_t>(ADDRESS_REGISTER + index);
    const uint16_t indexed_target = static_cast<uint16_t>(target_address + index);
    const uint8_t address_packet[] = {
        static_cast<uint8_t>(address_register >> 8),
        static_cast<uint8_t>(address_register),
        static_cast<uint8_t>(indexed_target >> 8),
        static_cast<uint8_t>(indexed_target)
    };
    adau_write(data_packet, sizeof(data_packet));
    adau_write(address_packet, sizeof(address_packet));
}

void trigger_safeload() {
    const uint8_t packet[] = {0x08, 0x1c, 0x00, 0x3c};
    adau_write(packet, sizeof(packet));
}

} // namespace

Biquad parametric_eq(double frequency, double q, double boost) {
    const double omega = 2.0 * PI * frequency / SAMPLE_RATE;
    const double sine = std::sin(omega);
    const double cosine = std::cos(omega);
    const double alpha = sine / (2.0 * q);
    const double amplitude = std::pow(10.0, boost / 40.0);
    const double a0 = 1.0 + alpha / amplitude;
    const double scale = 1.0 / a0;
    return {
        (1.0 + alpha * amplitude) * scale,
        -2.0 * cosine * scale,
        (1.0 - alpha * amplitude) * scale,
        -2.0 * cosine * scale,
        (1.0 - alpha / amplitude) * scale
    };
}

Biquad linkwitz_riley_lowpass(double frequency) {
    const double omega = 2.0 * PI * frequency / SAMPLE_RATE;
    const double sine = std::sin(omega);
    const double cosine = std::cos(omega);
    const double alpha = sine / (2.0 * std::sqrt(0.5));
    const double a0 = 1.0 + alpha;
    const double b1 = (1.0 - cosine) / a0;
    return {b1 / 2.0, b1, b1 / 2.0, -2.0 * cosine / a0, (1.0 - alpha) / a0};
}

Biquad butterworth_subsonic_24(double frequency, int stage) {
    const double omega = 2.0 * PI * frequency / SAMPLE_RATE;
    const double sine = std::sin(omega);
    const double cosine = std::cos(omega);
    const double angle = (PI / 4.0) * (stage + 0.5);
    const double alpha = sine * std::sin(angle);
    const double a0 = 1.0 + alpha;
    const double b1 = -(1.0 + cosine) / a0;
    return {-b1 / 2.0, b1, -b1 / 2.0, -2.0 * cosine / a0, (1.0 - alpha) / a0};
}

void write_biquad(uint16_t address, const Biquad& biquad) {
    const auto coefficients = coefficient_bytes(biquad);
    for (uint8_t index = 0; index < coefficients.size(); ++index) {
        write_safeload(address, coefficients[index], index);
    }
    trigger_safeload();
}

void write_gain_or_volume(uint16_t address, int db) {
    write_safeload(address, volume_bytes(db), 0);
    trigger_safeload();
}

void write_phase(int phase) {
    const std::array<uint8_t, 4> bytes = phase == 0
        ? std::array<uint8_t, 4>{0x00, 0x80, 0x00, 0x00}
        : std::array<uint8_t, 4>{0xff, 0x80, 0x00, 0x00};
    write_safeload(PHASE_ADDRESS, bytes, 0);
    trigger_safeload();
}

void apply_preset(const Preset& preset) {
    const Biquad lowpass = linkwitz_riley_lowpass(preset.lowpass_frequency);
    const Biquad subsonic_first = butterworth_subsonic_24(preset.subsonic_frequency, 1);
    const Biquad subsonic_second = butterworth_subsonic_24(preset.subsonic_frequency, 0);
    write_biquad(LOWPASS_ADDRESS_1, lowpass);
    write_biquad(LOWPASS_ADDRESS_2, lowpass);
    write_biquad(SUBSONIC_ADDRESS_1, subsonic_first);
    write_biquad(SUBSONIC_ADDRESS_2, subsonic_second);
    for (size_t band = 0; band < 5; ++band) {
        const EqSetting& setting = preset.eq[band];
        write_biquad(EQ_ADDRESSES[band], parametric_eq(setting.frequency, setting.q, setting.boost));
    }
    write_gain_or_volume(VOLUME_ADDRESS, preset.volume_db);
    write_phase(preset.phase);
    write_gain_or_volume(GAIN_ADDRESS, preset.gain_db);
}

} // namespace dsp
