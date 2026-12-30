#pragma once
#include "GarlandControls.hpp"
#include <cstring>

namespace Garland {
// 24LC32A, two separate 32-byte pages. Wire format independent of CPU alignment.
struct Slot {
    uint8_t bytes[16]{};
    uint16_t checksum() const {
        uint16_t crc = 0xffff;
        for (unsigned i = 0; i < 14; ++i) {
            crc ^= uint16_t(bytes[i]) << 8;
            for (int bit = 0; bit < 8; ++bit)
                crc = uint16_t((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
        }
        return crc;
    }
    bool owned() const { return !std::memcmp(bytes, "GLND01", 6); }
    bool empty() const {
        for (auto x : bytes) if (x != 0xff) return false;
        return true;
    }
    uint32_t seq() const {
        uint32_t n = 0;
        for (unsigned i = 6; i < 10; ++i) n = (n << 8) | bytes[i];
        return n;
    }
    Settings settings() const { return {bytes[10], bytes[11], bytes[12]}; }
    bool valid() const {
        const auto s = settings();
        return owned() && checksum() == (unsigned(bytes[14]) << 8 | bytes[15]) &&
            s.mode >= 1 && s.mode <= 9 && s.brightness <= 100 &&
            s.last >= 1 && s.last <= 8 && (s.mode == 9 || s.mode == s.last);
    }
    void encode(Settings s, uint32_t n) {
        std::memcpy(bytes, "GLND01", 6);
        for (int i = 9; i >= 6; --i) { bytes[i] = uint8_t(n); n >>= 8; }
        bytes[10] = uint8_t(s.mode);
        bytes[11] = uint8_t(s.brightness);
        bytes[12] = uint8_t(s.last);
        bytes[13] = 0;
        const auto c = checksum();
        bytes[14] = uint8_t(c >> 8);
        bytes[15] = uint8_t(c);
    }
};
struct Store {
    Slot slots[2];
    int active = -1;
    bool ready = false, blocked = false;
    const char* state = "unavailable";
    Settings saved{};
    static constexpr uint16_t offset(unsigned i) { return i ? 0xfe0 : 0xfc0; }
    template<class Bus> Settings load(Bus& bus) {
        uint8_t id[12]{};
        const uint8_t bbb[] = {0xaa,0x55,0x33,0xee,'A','3','3','5','B','N','L','T'};
        if (!bus.read(0,id,sizeof id)) return saved;
        if (std::memcmp(id,bbb,sizeof id)) { state = "unknown board"; return saved; }
        for (unsigned i = 0; i < 2; ++i)
            if (!bus.read(offset(i),slots[i].bytes,16)) return saved;
        if (slots[0].valid()) active = 0;
        if (slots[1].valid() && (active < 0 ||
            uint32_t(slots[1].seq() - slots[0].seq()) < 0x80000000u)) active = 1;
        if (active >= 0) saved = slots[active].settings();
        state = active < 0 ? "defaults" : "verified";
        for (auto& slot : slots) {
            if (!slot.empty() && !slot.owned()) { state = "occupied"; return saved; }
            if (slot.owned() && !slot.valid()) state = "CRC error (fallback)";
        }
        ready = true;
        return saved;
    }
    template<class Bus> void flush(Bus& bus, Settings s, bool force) {
        if (!ready || (blocked && !force)) return;
        if (active >= 0 && saved == s && !blocked) return;
        const unsigned i = active == 0 ? 1 : 0;
        Slot next, check;
        next.encode(s, active < 0 ? 1u : slots[active].seq() + 1u);
        blocked = true; // after an error only an explicit save retries
        state = "I2C error";
        if (!bus.read(offset(i),check.bytes,16)) return;
        if (!check.empty() && !check.owned()) { state = "occupied"; ready = false; return; }
        if (!bus.write(offset(i),next.bytes) || !bus.read(offset(i),check.bytes,16)) return;
        if (std::memcmp(check.bytes,next.bytes,16) || !check.valid()) {
            state = "verify failed (check WP/TP4)";
            return;
        }
        slots[i] = check;
        active = int(i);
        saved = s;
        blocked = false;
        state = "verified";
    }
};
} // namespace Garland
