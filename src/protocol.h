// Wire format spoken by the heater's Bluetooth controller. No Windows code in
// here, so it can be tested anywhere. See docs/PROTOCOL.md for the byte map.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace heater {

enum class Command : uint8_t { Poll = 1, SetMode = 2, SetPower = 3, SetValue = 4 };

enum class RunState : uint8_t { Off = 0, On = 1, Fault = 2 };

enum class RunMode : uint8_t { Level = 1, Temperature = 2 };

constexpr int kLevelMin = 1, kLevelMax = 10;
constexpr int kTempMinC = 8, kTempMaxC = 36;
constexpr int kPasscodeMax = 9999;
constexpr int kStepShutdown = 4;

using CommandFrame = std::array<uint8_t, 8>;

CommandFrame BuildCommand(int passcode, Command command, uint8_t value);

struct Status {
    uint8_t reply = 0;        // which command this answers
    RunState state = RunState::Off;
    int faultIndex = 0;       // selects the description
    int faultDisplay = 0;     // number shown to the user
    int step = 0;             // 1 self check, 2 ignition, 3 heating, 4 shutdown
    int altitudeM = 0;
    RunMode mode = RunMode::Level;
    int setValue = 0;         // level or degrees C, depending on mode
    int activeLevel = 0;      // level bar to show
    double supplyVolts = 0;
    int shellTempC = 0;
    int roomTempC = 0;
};

// Returns nothing if the packet is short, fails its checksum, or reports a run
// state that does not exist.
std::optional<Status> ParseStatus(const uint8_t* data, size_t size);

// The heater itself only works in whole degrees C.
int ToFahrenheit(int celsius);

std::wstring StepText(int step);
std::wstring FaultText(int faultIndex);

}  // namespace heater
