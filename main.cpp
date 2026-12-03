#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

#include "display.hpp"
#include "dsp.hpp"
#include "preset_store.hpp"

namespace {

PresetStore preset_store;

constexpr uint8_t PIN_ADAU_SDA = 4;
constexpr uint8_t PIN_ADAU_SCL = 5;
constexpr uint8_t PIN_OLED_SDA = 2;
constexpr uint8_t PIN_OLED_SCL = 3;
constexpr uint8_t PIN_BUTTON = 6;
constexpr uint8_t PIN_ENCODER_DT = 7;
constexpr uint8_t PIN_ENCODER_CLK = 8;

constexpr uint32_t SAVE_DELAY_MS = 2000;
constexpr uint32_t DIM_AFTER_MS = 10000;
constexpr uint32_t OFF_AFTER_MS = 20000;

bool needs_save = false;
uint32_t last_save_time = 0;

volatile int32_t encoder_steps = 0;
volatile uint8_t encoder_state = 0;
volatile bool button_event = false;
uint32_t last_activity = 0;
uint32_t last_button_time = 0;
bool oled_on = true;
bool editing_parameter = false;

enum class Menu : uint8_t {
    Main,
    Parameters,
    Volume,
    Subsonic,
    ParametricEq,
    EqBand,
    Cutoff,
    Phase,
    PreGain,
    Presets,
    PresetSelection
};

struct MenuFrame {
    Menu menu;
    uint8_t cursor;
    uint8_t scroll;
    uint8_t eq_index;
};

std::array<MenuFrame, 4> menu_stack{};
uint8_t menu_depth = 1;

void save_presets() {
    preset_store.save();
    needs_save = false;
    last_save_time = to_ms_since_boot(get_absolute_time());
}

void apply_selected_preset(uint8_t index) {
    if (index >= preset_store.presets.size()) panic("Invalid preset index");
    preset_store.current_preset = index;
    dsp::apply_preset(preset_store.presets[index]);
    printf("Loaded preset PR%u\n", static_cast<unsigned>(index + 1));
}

constexpr uint8_t transition_table[8][4] = {
    {0x00, 0x04, 0x01, 0x00},
    {0x02, 0x00, 0x01, 0x00},
    {0x02, 0x03, 0x01, 0x00},
    {0x02, 0x03, 0x00, 0x10},
    {0x05, 0x04, 0x00, 0x00},
    {0x05, 0x04, 0x06, 0x00},
    {0x05, 0x00, 0x06, 0x20},
    {0x00, 0x00, 0x00, 0x00}
};

uint8_t menu_item_count(Menu menu) {
    switch (menu) {
        case Menu::Main: return 3;
        case Menu::Parameters: return 7;
        case Menu::Volume:
        case Menu::Subsonic:
        case Menu::Cutoff:
        case Menu::Phase:
        case Menu::PreGain: return 2;
        case Menu::ParametricEq: return 6;
        case Menu::EqBand: return 4;
        case Menu::Presets: return 3;
        case Menu::PresetSelection: return 6;
    }
    return 0;
}

const char* menu_item_name(const MenuFrame& frame, uint8_t index) {
    static constexpr const char* parameter_items[] = {
        "Volume", "Subsonic", "Param EQ", "Cutoff", "Phase", "Pre Gain", "Back"
    };
    static constexpr const char* eq_items[] = {"EQ1", "EQ2", "EQ3", "EQ4", "EQ5", "Back"};
    static constexpr const char* preset_items[] = {
        "Load preset", "Rename preset", "Back"
    };
    static constexpr const char* preset_select_items[] = {
        "PR1", "PR2", "PR3", "PR4", "PR5", "Back"
    };
    switch (frame.menu) {
        case Menu::Main:
            return index == 0 ? "Parameters" : index == 1 ? "Presets" : "Show graph";
        case Menu::Parameters: return parameter_items[index];
        case Menu::ParametricEq: return eq_items[index];
        case Menu::Presets: return preset_items[index];
        case Menu::PresetSelection: return preset_select_items[index];
        case Menu::Volume:
        case Menu::Phase:
        case Menu::PreGain: return index == 0 ? "Value" : "Back";
        case Menu::Subsonic:
        case Menu::Cutoff: return index == 0 ? "Freq" : "Back";
        case Menu::EqBand:
            return index == 0 ? "Freq" : index == 1 ? "Q" : index == 2 ? "Boost" : "Back";
    }
    return "";
}

const char* menu_header() {
    if (menu_depth == 1) {
        return "Main menu";
    }
    switch (menu_stack[menu_depth - 1].menu) {
        case Menu::Parameters: return "Parameters";
        case Menu::Volume: return "Volume";
        case Menu::Subsonic: return "Subsonic";
        case Menu::ParametricEq: return "Param EQ";
        case Menu::EqBand: {
            static char label[8];
            std::snprintf(label, sizeof(label), "EQ%u",
                static_cast<unsigned>(menu_stack[menu_depth - 1].eq_index + 1));
            return label;
        }
        case Menu::Cutoff: return "Cutoff";
        case Menu::Phase: return "Phase";
        case Menu::PreGain: return "Pre Gain";
        case Menu::Presets: return "Presets";
        case Menu::PresetSelection: {
            static char label[16];
            std::snprintf(label, sizeof(label), "Preset: PR%u",
                static_cast<unsigned>(preset_store.current_preset + 1));
            return label;
        }
        case Menu::Main: return "Main menu";
    }
    return "";
}

void format_tenth(int value, char* output, size_t output_size) {
    const int magnitude = std::abs(value);
    std::snprintf(output, output_size, "%s%d.%d", value < 0 ? "-" : "", magnitude / 10, magnitude % 10);
}

void menu_value_text(const MenuFrame& frame, uint8_t item, char* output, size_t output_size) {
    const dsp::Preset& preset = preset_store.presets[preset_store.current_preset];
    const char* name = menu_item_name(frame, item);
    if (std::strcmp(name, "Back") == 0 || frame.menu == Menu::Main ||
        frame.menu == Menu::Parameters || frame.menu == Menu::ParametricEq ||
        frame.menu == Menu::Presets || frame.menu == Menu::PresetSelection) {
        std::snprintf(output, output_size, "%s", name);
        return;
    }
    if (frame.menu == Menu::Volume && item == 0) {
        std::snprintf(output, output_size, "Value: %ddB", preset.volume_db);
    } else if (frame.menu == Menu::PreGain && item == 0) {
        std::snprintf(output, output_size, "Value: %ddB", preset.gain_db);
    } else if (frame.menu == Menu::Phase && item == 0) {
        std::snprintf(output, output_size, "Value: %s", preset.phase == 0 ? "0 deg" : "180 deg");
    } else if (frame.menu == Menu::Subsonic && item == 0) {
        std::snprintf(output, output_size, "Freq: %uHz",
            static_cast<unsigned>(preset.subsonic_frequency));
    } else if (frame.menu == Menu::Cutoff && item == 0) {
        std::snprintf(output, output_size, "Freq: %uHz",
            static_cast<unsigned>(preset.lowpass_frequency));
    } else if (frame.menu == Menu::EqBand) {
        const dsp::EqSetting& eq = preset.eq[frame.eq_index];
        if (item == 0) {
            std::snprintf(output, output_size, "Freq: %dHz", static_cast<int>(eq.frequency));
        } else if (item == 1) {
            char value[8];
            format_tenth(static_cast<int>(std::lround(eq.q * 10.0f)), value, sizeof(value));
            std::snprintf(output, output_size, "Q: %s", value);
        } else if (item == 2) {
            char value[8];
            format_tenth(static_cast<int>(std::lround(eq.boost * 10.0f)), value, sizeof(value));
            std::snprintf(output, output_size, "Boost: %sdB", value);
        } else {
            std::snprintf(output, output_size, "%s", name);
        }
    } else {
        std::snprintf(output, output_size, "%s", name);
    }
}

void display_menu() {
    display::fill(false);
    MenuFrame& frame = menu_stack[menu_depth - 1];
    const char* header = menu_header();
    display::text(header, std::max(0, (display::WIDTH - static_cast<int>(std::strlen(header)) * 6) / 2), 5);
    const uint8_t end = std::min<uint8_t>(menu_item_count(frame.menu), frame.scroll + display::MAX_VISIBLE_ITEMS);
    for (uint8_t item = frame.scroll; item < end; ++item) {
        char text[32];
        char value[24];
        menu_value_text(frame, item, value, sizeof(value));
        std::snprintf(text, sizeof(text), "%c %s", item == frame.cursor ? '>' : ' ', value);
        display::text(text, 0, 20 + (item - frame.scroll) * 10);
    }
    if (menu_depth == 1) {
        char preset_label[20];
        std::snprintf(preset_label, sizeof(preset_label), "Preset: PR%u",
            static_cast<unsigned>(preset_store.current_preset + 1));
        display::text(preset_label, std::max(0, (display::WIDTH - static_cast<int>(std::strlen(preset_label)) * 6) / 2), 56);
    }
    if (editing_parameter) {
        const char* edit_label = "[Edit]";
        display::text(edit_label, display::WIDTH - static_cast<int>(std::strlen(edit_label)) * 6, 5);
    }
    display::show();
}

void wake_oled() {
    last_activity = to_ms_since_boot(get_absolute_time());
    if (!oled_on) {
        display::command(0x81);
        display::command(0xff);
        oled_on = true;
    } else {
        display::command(0x81);
        display::command(0xff);
    }
    display_menu();
}

void handle_oled_timeout() {
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    const uint32_t idle = now - last_activity;
    if (idle > OFF_AFTER_MS && oled_on) {
        display::fill(false);
        display::show();
        display::command(0x81);
        display::command(0x00);
        oled_on = false;
    } else if (idle > DIM_AFTER_MS && oled_on) {
        display::command(0x81);
        display::command(0x0a);
    }
}

void mark_settings_changed() {
    needs_save = true;
    last_save_time = to_ms_since_boot(get_absolute_time());
}

void update_active_filter(uint16_t address, const dsp::Biquad& biquad) {
    dsp::write_biquad(address, biquad);
    mark_settings_changed();
}

void adjust_parameter(int delta) {
    dsp::Preset& preset = preset_store.presets[preset_store.current_preset];
    const MenuFrame& frame = menu_stack[menu_depth - 1];
    const uint8_t selected = frame.cursor;
    switch (frame.menu) {
        case Menu::Volume:
            if (selected == 0) {
                preset.volume_db = static_cast<int16_t>(std::clamp<int>(preset.volume_db + delta, -80, 0));
                dsp::write_gain_or_volume(dsp::VOLUME_ADDRESS, preset.volume_db);
                mark_settings_changed();
            }
            break;
        case Menu::PreGain:
            if (selected == 0) {
                preset.gain_db = static_cast<int16_t>(std::clamp<int>(preset.gain_db + delta, -80, 0));
                dsp::write_gain_or_volume(dsp::GAIN_ADDRESS, preset.gain_db);
                mark_settings_changed();
            }
            break;
        case Menu::Phase:
            if (selected == 0) {
                preset.phase = preset.phase == 0 ? 1 : 0;
                dsp::write_phase(preset.phase);
                mark_settings_changed();
            }
            break;
        case Menu::Cutoff:
            if (selected == 0) {
                preset.lowpass_frequency = static_cast<uint16_t>(
                    std::clamp<int>(preset.lowpass_frequency + delta, 40, 150));
                const dsp::Biquad filter = dsp::linkwitz_riley_lowpass(preset.lowpass_frequency);
                update_active_filter(dsp::LOWPASS_ADDRESS_1, filter);
                update_active_filter(dsp::LOWPASS_ADDRESS_2, filter);
            }
            break;
        case Menu::Subsonic:
            if (selected == 0) {
                preset.subsonic_frequency = static_cast<uint16_t>(
                    std::clamp<int>(preset.subsonic_frequency + delta, 10, 40));
                update_active_filter(dsp::SUBSONIC_ADDRESS_1,
                    dsp::butterworth_subsonic_24(preset.subsonic_frequency, 1));
                update_active_filter(dsp::SUBSONIC_ADDRESS_2,
                    dsp::butterworth_subsonic_24(preset.subsonic_frequency, 0));
            }
            break;
        case Menu::EqBand: {
            dsp::EqSetting& eq = preset.eq[frame.eq_index];
            const uint16_t address = dsp::EQ_ADDRESSES[frame.eq_index];
            if (selected == 0) {
                eq.frequency = static_cast<float>(std::clamp<int>(
                    static_cast<int>(eq.frequency) + delta, 10, 150));
            } else if (selected == 1) {
                eq.q = std::clamp(eq.q + delta * 0.1f, 0.1f, 10.0f);
            } else if (selected == 2) {
                eq.boost = std::clamp(eq.boost + delta * 0.1f, -12.0f, 12.0f);
            } else {
                break;
            }
            update_active_filter(address, dsp::parametric_eq(eq.frequency, eq.q, eq.boost));
            break;
        }
        default:
            break;
    }
    display_menu();
}

void push_menu(Menu menu, uint8_t eq_index = 0) {
    if (menu_depth >= menu_stack.size()) {
        panic("Menu nesting limit exceeded");
    }
    menu_stack[menu_depth++] = {menu, 0, 0, eq_index};
}

void handle_button() {
    if (!button_event) {
        return;
    }
    button_event = false;
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    if (now - last_button_time < 700) {
        return;
    }
    last_button_time = now;
    wake_oled();

    MenuFrame& frame = menu_stack[menu_depth - 1];
    const uint8_t selected = frame.cursor;
    if (editing_parameter) {
        editing_parameter = false;
        save_presets();
    } else {
        switch (frame.menu) {
            case Menu::Main:
                if (selected == 0) push_menu(Menu::Parameters);
                else if (selected == 1) push_menu(Menu::Presets);
                else {
                    display::plot_frequency_response(preset_store.presets[preset_store.current_preset]);
                    sleep_ms(5000);
                    wake_oled();
                }
                break;
            case Menu::Parameters:
                if (selected == 0) push_menu(Menu::Volume);
                else if (selected == 1) push_menu(Menu::Subsonic);
                else if (selected == 2) push_menu(Menu::ParametricEq);
                else if (selected == 3) push_menu(Menu::Cutoff);
                else if (selected == 4) push_menu(Menu::Phase);
                else if (selected == 5) push_menu(Menu::PreGain);
                else if (menu_depth > 1) --menu_depth;
                break;
            case Menu::ParametricEq:
                if (selected < 5) push_menu(Menu::EqBand, selected);
                else --menu_depth;
                break;
            case Menu::Presets:
                if (selected == 0) push_menu(Menu::PresetSelection);
                else if (selected == 1) printf("Rename preset is not implemented\n");
                else --menu_depth;
                break;
            case Menu::PresetSelection:
                if (selected < 5) {
                    apply_selected_preset(selected);
                    save_presets();
                    --menu_depth;
                } else {
                    --menu_depth;
                }
                break;
            case Menu::Volume:
            case Menu::Subsonic:
            case Menu::Cutoff:
            case Menu::Phase:
            case Menu::PreGain:
                if (selected == 0) editing_parameter = true;
                else --menu_depth;
                break;
            case Menu::EqBand:
                if (selected < 3) editing_parameter = true;
                else --menu_depth;
                break;
        }
    }
    display_menu();
}

void handle_gpio_irq(uint gpio, uint32_t events) {
    (void)events;
    if (gpio == PIN_BUTTON) {
        button_event = true;
        return;
    }
    if (gpio != PIN_ENCODER_CLK && gpio != PIN_ENCODER_DT) return;
    const uint8_t pins = static_cast<uint8_t>(
        (gpio_get(PIN_ENCODER_CLK) << 1) | gpio_get(PIN_ENCODER_DT));
    encoder_state = transition_table[encoder_state & 0x07][pins];
    const uint8_t direction = encoder_state & 0x30;
    if (direction == 0x10) {
        --encoder_steps;
    } else if (direction == 0x20) {
        ++encoder_steps;
    }
}

int take_encoder_steps() {
    const uint32_t interrupt_state = save_and_disable_interrupts();
    const int32_t steps = encoder_steps;
    encoder_steps = 0;
    restore_interrupts(interrupt_state);
    return steps;
}

void handle_rotary() {
    const int delta = take_encoder_steps();
    if (delta == 0) {
        return;
    }
    wake_oled();
    MenuFrame& frame = menu_stack[menu_depth - 1];
    if (editing_parameter) {
        adjust_parameter(delta);
        return;
    }
    const int count = menu_item_count(frame.menu);
    int cursor = (static_cast<int>(frame.cursor) + delta) % count;
    if (cursor < 0) {
        cursor += count;
    }
    frame.cursor = static_cast<uint8_t>(cursor);
    if (frame.cursor < frame.scroll) {
        frame.scroll = frame.cursor;
    } else if (frame.cursor >= frame.scroll + display::MAX_VISIBLE_ITEMS) {
        frame.scroll = static_cast<uint8_t>(frame.cursor - display::MAX_VISIBLE_ITEMS + 1);
    }
    display_menu();
}

void initialize_hardware() {
    stdio_init_all();
    i2c_init(i2c0, 400000);
    gpio_set_function(PIN_ADAU_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_ADAU_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PIN_ADAU_SDA);
    gpio_pull_up(PIN_ADAU_SCL);

    i2c_init(i2c1, 100000);
    gpio_set_function(PIN_OLED_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_OLED_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PIN_OLED_SDA);
    gpio_pull_up(PIN_OLED_SCL);

    gpio_init(PIN_BUTTON);
    gpio_set_dir(PIN_BUTTON, GPIO_IN);
    gpio_pull_up(PIN_BUTTON);
    gpio_init(PIN_ENCODER_CLK);
    gpio_set_dir(PIN_ENCODER_CLK, GPIO_IN);
    gpio_init(PIN_ENCODER_DT);
    gpio_set_dir(PIN_ENCODER_DT, GPIO_IN);
    gpio_set_irq_enabled_with_callback(PIN_ENCODER_CLK,
        GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true, handle_gpio_irq);
    gpio_set_irq_enabled(PIN_ENCODER_DT,
        GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);
    gpio_set_irq_enabled(PIN_BUTTON, GPIO_IRQ_EDGE_RISE, true);

    display::initialize();
    last_activity = to_ms_since_boot(get_absolute_time());
}

} // namespace

int main() {
    initialize_hardware();
    preset_store.initialize_defaults();
    if (preset_store.load()) {
        apply_selected_preset(preset_store.current_preset);
    } else {
        apply_selected_preset(0);
        save_presets();
    }
    display::plot_frequency_response(preset_store.presets[preset_store.current_preset]);
    sleep_ms(5000);
    display_menu();
    last_activity = to_ms_since_boot(get_absolute_time());

    while (true) {
        handle_button();
        handle_rotary();
        const uint32_t now = to_ms_since_boot(get_absolute_time());
        if (needs_save && now - last_save_time > SAVE_DELAY_MS) {
            save_presets();
        }
        handle_oled_timeout();
        sleep_ms(20);
    }
}
