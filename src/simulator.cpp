#include "simulator.h"

#include <algorithm>

namespace heater {

std::optional<std::vector<uint8_t>> Simulator::Handle(const uint8_t* f, size_t size) {
    if (size != 8 || f[0] != 0xAA || f[1] != 0x55) return std::nullopt;
    uint8_t sum = 0;
    for (int i = 2; i < 7; ++i) sum = static_cast<uint8_t>(sum + f[i]);
    if (sum != f[7] || f[2] * 100 + f[3] != passcode) return std::nullopt;

    const int value = f[5];
    switch (f[4]) {
        case 2: mode = value; break;
        case 3:
            if (value == 1 && state == 0) {
                state = 1;
                step = 1;
                secondsInStep_ = 0;
            } else if (value == 0 && state == 1 && step != 4) {
                step = 4;
                secondsInStep_ = 0;
            } else if (value == 0 && state == 2) {
                state = step = fault = 0;
            }
            break;
        case 4: (mode == 1 ? level : tempC) = value; break;
        default: break;
    }
    return StatusPacket(f[4]);
}

std::vector<uint8_t> Simulator::StatusPacket(uint8_t reply) const {
    const bool classic = variantHeader == 0x55;
    std::vector<uint8_t> d(classic ? 18 : 20, 0);
    auto put16 = [&d](int at, int v) {
        d[at] = static_cast<uint8_t>(v & 0xFF);
        d[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    };
    d[0] = 0xAA;
    d[1] = static_cast<uint8_t>(variantHeader);
    d[2] = reply;
    d[3] = static_cast<uint8_t>(state);
    d[4] = static_cast<uint8_t>(fault);
    d[5] = static_cast<uint8_t>(step);
    put16(6, altitudeM);
    d[8] = static_cast<uint8_t>(mode);
    d[9] = static_cast<uint8_t>(mode == 1 ? level : tempC);
    d[10] = static_cast<uint8_t>(level - 1);
    put16(11, decivolts);
    put16(13, shellC);
    put16(15, roomC);
    if (!classic) d[17] = static_cast<uint8_t>(fault);
    uint8_t sum = 0;
    for (size_t i = 3; i + 1 < d.size(); ++i) sum = static_cast<uint8_t>(sum + d[i]);
    d.back() = sum;
    return d;
}

void Simulator::AdvanceOneSecond() {
    ++secondsInStep_;
    if (state == 1) {
        const int length = step == 1 ? 4 : step == 2 ? 6 : step == 4 ? 8 : 0;
        if (length && secondsInStep_ >= length) {
            secondsInStep_ = 0;
            if (step == 4) state = step = 0;
            else ++step;
        }
        if (step == 3) {
            shellC = std::min(shellC + 6, 90 + level * 10);
            if (secondsInStep_ % 10 == 9 && roomC < 35) ++roomC;
        }
    }
    if (state != 1 || step == 4) shellC = std::max(shellC - 4, roomC + 1);
}

}  // namespace heater
