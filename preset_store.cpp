#include "preset_store.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

namespace {

constexpr uint32_t STORAGE_MAGIC = 0x41444155;
constexpr uint32_t STORAGE_VERSION = 1;
constexpr uint32_t STORAGE_RESERVED_BYTES = 2 * FLASH_SECTOR_SIZE;

struct StorageRecord {
    uint32_t magic;
    uint32_t version;
    uint32_t sequence;
    uint8_t current_preset;
    uint8_t reserved[3];
    dsp::Preset presets[PresetStore::PRESET_COUNT];
    uint32_t crc;
};

static_assert(sizeof(StorageRecord) <= 2 * FLASH_PAGE_SIZE,
    "Preset record exceeds reserved flash pages");
static_assert(PICO_FLASH_SIZE_BYTES >= STORAGE_RESERVED_BYTES,
    "Flash is too small for preset storage");

uint32_t crc32(const uint8_t* data, size_t length) {
    uint32_t crc = 0xffffffff;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

uint32_t storage_offset(uint8_t slot) {
    return PICO_FLASH_SIZE_BYTES - STORAGE_RESERVED_BYTES +
           static_cast<uint32_t>(slot) * FLASH_SECTOR_SIZE;
}

bool read_storage_record(uint8_t slot, StorageRecord& record) {
    const auto* flash = reinterpret_cast<const StorageRecord*>(XIP_BASE + storage_offset(slot));
    std::memcpy(&record, flash, sizeof(record));
    if (record.magic != STORAGE_MAGIC || record.version != STORAGE_VERSION ||
        record.current_preset >= PresetStore::PRESET_COUNT) {
        return false;
    }
    const size_t crc_start = offsetof(StorageRecord, sequence);
    const size_t crc_length = offsetof(StorageRecord, crc) - crc_start;
    return record.crc == crc32(reinterpret_cast<const uint8_t*>(&record) + crc_start, crc_length);
}

} // namespace

void PresetStore::initialize_defaults() {
    for (dsp::Preset& preset : presets) {
        preset.volume_db = -12;
        preset.gain_db = -3;
        preset.phase = 0;
        preset.lowpass_frequency = 80;
        preset.subsonic_frequency = 80;
        for (dsp::EqSetting& eq : preset.eq) {
            eq = {100.0f, 1.0f, 0.0f};
        }
    }
}

bool PresetStore::load() {
    StorageRecord first{};
    StorageRecord second{};
    const bool first_valid = read_storage_record(0, first);
    const bool second_valid = read_storage_record(1, second);
    if (!first_valid && !second_valid) {
        printf("No valid preset record found; using defaults\n");
        return false;
    }

    const StorageRecord& selected =
        second_valid && (!first_valid || static_cast<int32_t>(second.sequence - first.sequence) > 0)
            ? second : first;
    active_slot_ = (&selected == &second) ? 1 : 0;
    sequence_ = selected.sequence;
    loaded_ = true;
    current_preset = selected.current_preset;
    std::copy(std::begin(selected.presets), std::end(selected.presets), presets.begin());
    return true;
}

void PresetStore::save() {
    StorageRecord record{};
    record.magic = STORAGE_MAGIC;
    record.version = STORAGE_VERSION;
    record.sequence = sequence_ + 1;
    record.current_preset = current_preset;
    std::copy(presets.begin(), presets.end(), record.presets);
    const size_t crc_start = offsetof(StorageRecord, sequence);
    const size_t crc_length = offsetof(StorageRecord, crc) - crc_start;
    record.crc = crc32(reinterpret_cast<const uint8_t*>(&record) + crc_start, crc_length);

    const uint8_t slot = loaded_ ? static_cast<uint8_t>(active_slot_ ^ 1u) : 0;
    const uint32_t offset = storage_offset(slot);
    constexpr size_t program_size =
        ((sizeof(StorageRecord) + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE) * FLASH_PAGE_SIZE;
    alignas(FLASH_PAGE_SIZE) std::array<uint8_t, program_size> program{};
    program.fill(0xff);
    std::memcpy(program.data(), &record, sizeof(record));

    const uint32_t interrupt_state = save_and_disable_interrupts();
    flash_range_erase(offset, FLASH_SECTOR_SIZE);
    flash_range_program(offset, program.data(), program.size());
    restore_interrupts(interrupt_state);

    active_slot_ = slot;
    sequence_ = record.sequence;
    loaded_ = true;
    printf("Saved presets to flash (sequence %lu)\n", static_cast<unsigned long>(sequence_));
}
