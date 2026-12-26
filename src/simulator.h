// A pretend heater, used by demo mode and by the tests. It follows the packet
// format taken from the phone app; its timing and temperatures are invented.
#pragma once
#include <cstdint>
#include <optional>
#include <vector>

namespace heater {

class Simulator {
public:
    int passcode = 1234;
    int variantHeader = 0x55;  // second header byte; 0x66 for the other variant
    int state = 0, step = 0, fault = 0;
    int mode = 1, level = 3, tempC = 22;
    int shellC = 18, roomC = 17, decivolts = 128, altitudeM = 210;

    // Answers a command, or stays silent if it is malformed or the passcode is wrong.
    std::optional<std::vector<uint8_t>> Handle(const uint8_t* frame, size_t size);
    std::vector<uint8_t> StatusPacket(uint8_t reply) const;
    void AdvanceOneSecond();

private:
    int secondsInStep_ = 0;
};

}  // namespace heater
