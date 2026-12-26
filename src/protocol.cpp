#include "protocol.h"

#include <cmath>

namespace heater {

CommandFrame BuildCommand(int passcode, Command command, uint8_t value) {
    CommandFrame f{0xAA, 0x55,
                   static_cast<uint8_t>(passcode / 100),
                   static_cast<uint8_t>(passcode % 100),
                   static_cast<uint8_t>(command), value, 0, 0};
    uint8_t sum = 0;
    for (int i = 2; i < 7; ++i) sum = static_cast<uint8_t>(sum + f[i]);
    f[7] = sum;
    return f;
}

std::optional<Status> ParseStatus(const uint8_t* d, size_t size) {
    // Bytes 0-16 are always read, and the last byte is the checksum.
    if (size < 18) return std::nullopt;
    const bool classic = d[0] == 0xAA && d[1] == 0x55;
    // Every other header carries its fault number in byte 17.
    if (!classic && size < 19) return std::nullopt;

    uint8_t sum = 0;
    for (size_t i = 3; i + 1 < size; ++i) sum = static_cast<uint8_t>(sum + d[i]);
    if (sum != d[size - 1]) return std::nullopt;
    if (d[3] > 2) return std::nullopt;

    auto u16 = [d](int lo) { return d[lo] | (d[lo + 1] << 8); };
    auto s16 = [&u16](int lo) { return static_cast<int>(static_cast<int16_t>(u16(lo))); };

    Status s;
    s.reply = d[2];
    s.state = static_cast<RunState>(d[3]);
    s.faultIndex = d[4];
    s.faultDisplay = classic ? d[4] : d[17];
    s.step = d[5];
    s.altitudeM = u16(6);
    // The phone app treats every mode other than 1 as temperature mode.
    s.mode = d[8] == 1 ? RunMode::Level : RunMode::Temperature;
    s.setValue = d[9];
    s.activeLevel = s.mode == RunMode::Level ? d[9] : d[10] + 1;
    s.supplyVolts = u16(11) / 10.0;
    s.shellTempC = s16(13);
    s.roomTempC = s16(15);
    return s;
}

int ToFahrenheit(int celsius) {
    return static_cast<int>(std::lround(celsius * 9 / 5.0 + 32));
}

std::wstring StepText(int step) {
    switch (step) {
        // The phone app calls this "Heating" too, but a real heater reports it
        // right after the start command, before it has lit.
        case 0: return L"Running";
        case 1: return L"Self check";
        case 2: return L"Igniting";
        case 3: return L"Heating";
        case 4: return L"Shutting down";
        default: return L"Running (step " + std::to_wstring(step) + L")";
    }
}

std::wstring FaultText(int faultIndex) {
    switch (faultIndex) {
        case 1: return L"Failed to start";
        case 2: return L"Check the fuel level";
        case 3: return L"Supply voltage out of range";
        case 4: return L"Check the overheat sensor";
        case 5: return L"Check the inlet temperature sensor";
        case 6: return L"Fuel pump disconnected";
        case 7: return L"Check the fan or motor";
        case 8: return L"Check the ignition";
        case 9: return L"Overheat protection tripped";
        case 10: return L"Check the overheat sensor";
        default: return L"Unknown fault";
    }
}

}  // namespace heater
