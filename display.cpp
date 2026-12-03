#include "display.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "hardware/i2c.h"
#include "pico/stdlib.h"

namespace display {
namespace {

constexpr uint8_t OLED_I2C_ADDRESS = 0x3c;
constexpr int LEFT_PAD = 24;
constexpr int RIGHT_PAD = 6;
constexpr int TOP_PAD = 6;
constexpr int BOTTOM_PAD = 12;
constexpr int GRID_WIDTH = WIDTH - LEFT_PAD - RIGHT_PAD;
constexpr int GRID_HEIGHT = HEIGHT - TOP_PAD - BOTTOM_PAD;
constexpr int SAMPLE_RATE = 48000;
constexpr double PI = 3.14159265358979323846;

std::array<uint8_t, WIDTH * HEIGHT / 8> framebuffer{};

void oled_write(const uint8_t* data, size_t length) {
    const int result = i2c_write_blocking(i2c1, OLED_I2C_ADDRESS, data, length, false);
    if (result != static_cast<int>(length)) {
        printf("SSD1306 I2C transfer failed: %d\n", result);
        panic("SSD1306 I2C transfer failed");
    }
}

void commands(const uint8_t* data, size_t length) {
    std::array<uint8_t, 24> packet{};
    if (length + 1 > packet.size()) {
        panic("SSD1306 command sequence is too long");
    }
    packet[0] = 0x00;
    std::memcpy(packet.data() + 1, data, length);
    oled_write(packet.data(), length + 1);
}

const uint8_t* glyph_for(char character) {
    static constexpr char characters[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:.-[]+/>";
    static constexpr uint8_t glyphs[][5] = {
        {0x00,0x00,0x00,0x00,0x00},
        {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
        {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31},
        {0x18,0x14,0x12,0x7f,0x10}, {0x27,0x45,0x45,0x45,0x39},
        {0x3c,0x4a,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
        {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1e},
        {0x7e,0x11,0x11,0x11,0x7e}, {0x7f,0x49,0x49,0x49,0x36},
        {0x3e,0x41,0x41,0x41,0x22}, {0x7f,0x41,0x41,0x22,0x1c},
        {0x7f,0x49,0x49,0x49,0x41}, {0x7f,0x09,0x09,0x09,0x01},
        {0x3e,0x41,0x49,0x49,0x7a}, {0x7f,0x08,0x08,0x08,0x7f},
        {0x00,0x41,0x7f,0x41,0x00}, {0x20,0x40,0x41,0x3f,0x01},
        {0x7f,0x08,0x14,0x22,0x41}, {0x7f,0x40,0x40,0x40,0x40},
        {0x7f,0x02,0x0c,0x02,0x7f}, {0x7f,0x04,0x08,0x10,0x7f},
        {0x3e,0x41,0x41,0x41,0x3e}, {0x7f,0x09,0x09,0x09,0x06},
        {0x3e,0x41,0x51,0x21,0x5e}, {0x7f,0x09,0x19,0x29,0x46},
        {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7f,0x01,0x01},
        {0x3f,0x40,0x40,0x40,0x3f}, {0x1f,0x20,0x40,0x20,0x1f},
        {0x3f,0x40,0x38,0x40,0x3f}, {0x63,0x14,0x08,0x14,0x63},
        {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43},
        {0x00,0x36,0x36,0x00,0x00}, {0x00,0x60,0x60,0x00,0x00},
        {0x08,0x08,0x08,0x08,0x08}, {0x00,0x7f,0x41,0x41,0x00},
        {0x00,0x41,0x41,0x7f,0x00}, {0x08,0x08,0x3e,0x08,0x08},
        {0x20,0x10,0x08,0x04,0x02}, {0x00,0x41,0x22,0x14,0x08}
    };
    if (character >= 'a' && character <= 'z') {
        character = static_cast<char>(character - 'a' + 'A');
    }
    const char* found = std::strchr(characters, character);
    if (found == nullptr) {
        return glyphs[0];
    }
    return glyphs[static_cast<size_t>(found - characters)];
}

double biquad_magnitude(const dsp::Biquad& biquad, double frequency) {
    const double omega = 2.0 * PI * frequency / SAMPLE_RATE;
    const double c1 = std::cos(omega);
    const double s1 = -std::sin(omega);
    const double c2 = std::cos(2.0 * omega);
    const double s2 = std::sin(-2.0 * omega);
    const double numerator_real = biquad.b0 + biquad.b1 * c1 + biquad.b2 * c2;
    const double numerator_imag = biquad.b1 * s1 + biquad.b2 * s2;
    const double denominator_real = 1.0 + biquad.a1 * c1 + biquad.a2 * c2;
    const double denominator_imag = biquad.a1 * s1 + biquad.a2 * s2;
    return std::hypot(numerator_real, numerator_imag) /
           std::hypot(denominator_real, denominator_imag);
}

double frequency_response(const dsp::Preset& preset, double frequency) {
    double response = 1.0;
    response *= biquad_magnitude(
        dsp::butterworth_subsonic_24(preset.subsonic_frequency, 1), frequency);
    response *= biquad_magnitude(
        dsp::butterworth_subsonic_24(preset.subsonic_frequency, 0), frequency);
    for (const dsp::EqSetting& eq : preset.eq) {
        response *= biquad_magnitude(dsp::parametric_eq(eq.frequency, eq.q, eq.boost), frequency);
    }
    const dsp::Biquad lowpass = dsp::linkwitz_riley_lowpass(preset.lowpass_frequency);
    response *= biquad_magnitude(lowpass, frequency);
    response *= biquad_magnitude(lowpass, frequency);
    return response;
}

void draw_grid() {
    const int x0 = LEFT_PAD;
    const int x1 = WIDTH - RIGHT_PAD - 1;
    const int y0 = TOP_PAD;
    const int y1 = HEIGHT - BOTTOM_PAD - 1;
    hline(x0, y0, x1 - x0 + 1);
    hline(x0, y1, x1 - x0 + 1);
    vline(x0, y0, y1 - y0 + 1);
    vline(x1, y0, y1 - y0 + 1);

    char label[8];
    for (int db = -12; db <= 12; db += 6) {
        const int y = y0 + (12 - db) * GRID_HEIGHT / 24;
        hline(x0, y, x1 - x0 + 1);
        std::snprintf(label, sizeof(label), "%3d", db);
        text(label, 0, y - 3);
    }
    constexpr int frequencies[] = {10, 20, 40, 80, 140};
    const double log_min = std::log10(10.0);
    const double log_max = std::log10(200.0);
    for (int frequency : frequencies) {
        const double fraction = (std::log10(static_cast<double>(frequency)) - log_min) /
                                (log_max - log_min);
        const int x = static_cast<int>(x0 + fraction * (GRID_WIDTH - 1));
        vline(x, y0, y1 - y0 + 1);
        std::snprintf(label, sizeof(label), "%d", frequency);
        text(label, x - 8, y1 + 5);
    }
}

} // namespace

void initialize() {
    const uint8_t init_sequence[] = {
        0xae, 0x20, 0x00, 0x40, 0xa1, 0xa8, 0x3f, 0xc8, 0xd3, 0x00,
        0xda, 0x12, 0xd5, 0x80, 0xd9, 0xf1, 0xdb, 0x30, 0x81, 0xff,
        0xa4, 0xa6, 0x8d, 0x14, 0xaf
    };
    commands(init_sequence, sizeof(init_sequence));
    fill(false);
}

void command(uint8_t value) {
    const uint8_t packet[] = {0x00, value};
    oled_write(packet, sizeof(packet));
}

void fill(bool on) {
    framebuffer.fill(on ? 0xff : 0x00);
}

void pixel(int x, int y, bool on) {
    if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT) {
        return;
    }
    const size_t index = static_cast<size_t>(x) + static_cast<size_t>(y / 8) * WIDTH;
    const uint8_t mask = static_cast<uint8_t>(1u << (y & 7));
    if (on) {
        framebuffer[index] |= mask;
    } else {
        framebuffer[index] &= static_cast<uint8_t>(~mask);
    }
}

void hline(int x, int y, int width) {
    for (int i = 0; i < width; ++i) {
        pixel(x + i, y);
    }
}

void vline(int x, int y, int height) {
    for (int i = 0; i < height; ++i) {
        pixel(x, y + i);
    }
}

void text(const char* value, int x, int y) {
    for (size_t index = 0; value[index] != '\0'; ++index) {
        const uint8_t* glyph = glyph_for(value[index]);
        for (int column = 0; column < 5; ++column) {
            for (int row = 0; row < 7; ++row) {
                if ((glyph[column] & (1u << row)) != 0) {
                    pixel(x + static_cast<int>(index) * 6 + column, y + row);
                }
            }
        }
    }
}

void show() {
    const uint8_t range[] = {0x21, 0x00, 0x7f, 0x22, 0x00, 0x07};
    commands(range, sizeof(range));
    std::array<uint8_t, WIDTH * HEIGHT / 8 + 1> packet{};
    packet[0] = 0x40;
    std::copy(framebuffer.begin(), framebuffer.end(), packet.begin() + 1);
    oled_write(packet.data(), packet.size());
}

void plot_frequency_response(const dsp::Preset& preset) {
    fill(false);
    draw_grid();
    const double log_min = std::log10(10.0);
    const double log_max = std::log10(200.0);
    int previous_y = -1;
    for (int xi = 0; xi < GRID_WIDTH; ++xi) {
        const double fraction = static_cast<double>(xi) / (GRID_WIDTH - 1);
        const double frequency = std::pow(10.0, log_min + fraction * (log_max - log_min));
        const double magnitude = frequency_response(preset, frequency);
        const double db = magnitude > 0.0
            ? std::clamp(20.0 * std::log10(magnitude), -12.0, 12.0)
            : -12.0;
        const int y = TOP_PAD + static_cast<int>((12.0 - db) * GRID_HEIGHT / 24.0);
        const int x = LEFT_PAD + xi;
        pixel(x, y);
        if (previous_y >= 0) {
            for (int line_y = std::min(y, previous_y); line_y <= std::max(y, previous_y); ++line_y) {
                pixel(x, line_y);
            }
        }
        previous_y = y;
    }
    show();
}

} // namespace display
