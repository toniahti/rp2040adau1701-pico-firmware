#pragma once

#include "dsp.hpp"

namespace display {

constexpr int WIDTH = 128;
constexpr int HEIGHT = 64;
constexpr int MAX_VISIBLE_ITEMS = 4;

void initialize();
void command(uint8_t command);
void fill(bool on);
void pixel(int x, int y, bool on = true);
void hline(int x, int y, int width);
void vline(int x, int y, int height);
void text(const char* text, int x, int y);
void show();
void plot_frequency_response(const dsp::Preset& preset);

} // namespace display
